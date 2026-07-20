#include "ezdesk/media/d3d11_color_converter.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace ezdesk::media
{
namespace
{

using Microsoft::WRL::ComPtr;

struct TextureSlot final
{
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11VideoProcessorOutputView> output_view;
    bool in_use{};
};

struct TexturePoolState final
{
    std::mutex mutex;
    std::vector<TextureSlot> slots;
    std::uint32_t width{};
    std::uint32_t height{};
};

void release_slot(const std::shared_ptr<TexturePoolState>& pool, const std::size_t slot_index) noexcept
{
    if (!pool)
    {
        return;
    }

    std::lock_guard lock(pool->mutex);
    if (slot_index < pool->slots.size())
    {
        pool->slots[slot_index].in_use = false;
    }
}

MediaStatus status_from_hresult(const HRESULT result) noexcept
{
    if (result == E_INVALIDARG || result == DXGI_ERROR_INVALID_CALL)
    {
        return MediaStatus::invalid_argument;
    }
    if (result == E_NOINTERFACE || result == DXGI_ERROR_UNSUPPORTED)
    {
        return MediaStatus::not_supported;
    }

    return MediaStatus::gpu_failure;
}

bool is_source_description_supported(const D3D11_TEXTURE2D_DESC& description) noexcept
{
    return description.Width > 0 && description.Height > 0 && description.Width % 2 == 0 &&
           description.Height % 2 == 0 && description.MipLevels == 1 && description.ArraySize == 1 &&
           description.SampleDesc.Count == 1 && description.Format == DXGI_FORMAT_B8G8R8A8_UNORM;
}

} // namespace

struct Nv12Frame::Impl final
{
    std::shared_ptr<TexturePoolState> pool;
    std::size_t slot_index{};
    VideoFrameTiming timing;

    ~Impl()
    {
        release_slot(pool, slot_index);
    }
};

struct D3D11ColorConverter::Impl final
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VideoDevice> video_device;
    ComPtr<ID3D11VideoContext> video_context;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor> processor;
    std::shared_ptr<TexturePoolState> pool;
    DWORD owner_thread_id{};
};

Nv12Frame::Nv12Frame() noexcept = default;
Nv12Frame::~Nv12Frame() = default;
Nv12Frame::Nv12Frame(Nv12Frame&& other) noexcept = default;
Nv12Frame& Nv12Frame::operator=(Nv12Frame&& other) noexcept = default;

Nv12Frame::Nv12Frame(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

Nv12Frame::operator bool() const noexcept
{
    return impl_ && impl_->pool && impl_->slot_index < impl_->pool->slots.size();
}

ID3D11Texture2D* Nv12Frame::texture() const noexcept
{
    if (!*this)
    {
        return nullptr;
    }

    return impl_->pool->slots[impl_->slot_index].texture.Get();
}

std::uint32_t Nv12Frame::width() const noexcept
{
    return impl_ && impl_->pool ? impl_->pool->width : 0;
}

std::uint32_t Nv12Frame::height() const noexcept
{
    return impl_ && impl_->pool ? impl_->pool->height : 0;
}

const VideoFrameTiming& Nv12Frame::timing() const noexcept
{
    static constexpr VideoFrameTiming empty{};
    return impl_ ? impl_->timing : empty;
}

D3D11ColorConverter::D3D11ColorConverter(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

D3D11ColorConverter::~D3D11ColorConverter() = default;
D3D11ColorConverter::D3D11ColorConverter(D3D11ColorConverter&& other) noexcept = default;
D3D11ColorConverter& D3D11ColorConverter::operator=(D3D11ColorConverter&& other) noexcept = default;

MediaStatus D3D11ColorConverter::create(
    ID3D11Texture2D* const source_texture,
    std::unique_ptr<D3D11ColorConverter>& converter,
    const std::size_t texture_pool_size) noexcept
{
    converter.reset();
    if (source_texture == nullptr || texture_pool_size == 0)
    {
        return MediaStatus::invalid_argument;
    }

    try
    {
        D3D11_TEXTURE2D_DESC source_description{};
        source_texture->GetDesc(&source_description);
        if (!is_source_description_supported(source_description))
        {
            return MediaStatus::format_not_supported;
        }

        auto impl = std::make_unique<Impl>();
        source_texture->GetDevice(impl->device.ReleaseAndGetAddressOf());
        if (!impl->device)
        {
            return MediaStatus::invalid_argument;
        }

        impl->device->GetImmediateContext(impl->context.ReleaseAndGetAddressOf());
        if (!impl->context)
        {
            return MediaStatus::gpu_failure;
        }

        auto result = impl->device.As(&impl->video_device);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        result = impl->context.As(&impl->video_context);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content_description{};
        content_description.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content_description.InputFrameRate = {60, 1};
        content_description.InputWidth = source_description.Width;
        content_description.InputHeight = source_description.Height;
        content_description.OutputFrameRate = {60, 1};
        content_description.OutputWidth = source_description.Width;
        content_description.OutputHeight = source_description.Height;
        content_description.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

        result = impl->video_device->CreateVideoProcessorEnumerator(
            &content_description,
            impl->enumerator.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        UINT input_support = 0;
        UINT output_support = 0;
        result = impl->enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &input_support);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        result = impl->enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &output_support);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        if ((input_support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) == 0 ||
            (output_support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT) == 0)
        {
            return MediaStatus::format_not_supported;
        }

        D3D11_VIDEO_PROCESSOR_CAPS capabilities{};
        result = impl->enumerator->GetVideoProcessorCaps(&capabilities);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        if (capabilities.RateConversionCapsCount == 0)
        {
            return MediaStatus::not_supported;
        }

        result = impl->video_device->CreateVideoProcessor(
            impl->enumerator.Get(),
            0,
            impl->processor.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        auto pool = std::make_shared<TexturePoolState>();
        pool->width = source_description.Width;
        pool->height = source_description.Height;
        pool->slots.resize(texture_pool_size);

        D3D11_TEXTURE2D_DESC output_description{};
        output_description.Width = source_description.Width;
        output_description.Height = source_description.Height;
        output_description.MipLevels = 1;
        output_description.ArraySize = 1;
        output_description.Format = DXGI_FORMAT_NV12;
        output_description.SampleDesc.Count = 1;
        output_description.Usage = D3D11_USAGE_DEFAULT;
        output_description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC output_view_description{};
        output_view_description.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        output_view_description.Texture2D.MipSlice = 0;

        for (auto& slot : pool->slots)
        {
            result = impl->device->CreateTexture2D(
                &output_description,
                nullptr,
                slot.texture.ReleaseAndGetAddressOf());
            if (FAILED(result))
            {
                return status_from_hresult(result);
            }

            result = impl->video_device->CreateVideoProcessorOutputView(
                slot.texture.Get(),
                impl->enumerator.Get(),
                &output_view_description,
                slot.output_view.ReleaseAndGetAddressOf());
            if (FAILED(result))
            {
                return status_from_hresult(result);
            }
        }

        impl->pool = std::move(pool);
        impl->owner_thread_id = GetCurrentThreadId();
        converter = std::unique_ptr<D3D11ColorConverter>(new D3D11ColorConverter(std::move(impl)));
        return MediaStatus::ok;
    }
    catch (...)
    {
        converter.reset();
        return MediaStatus::internal_error;
    }
}

MediaStatus D3D11ColorConverter::convert(
    ID3D11Texture2D* const source_texture,
    const VideoFrameTiming& timing,
    Nv12Frame& destination) noexcept
{
    // 先归还调用方传入的旧槽位，避免池满时产生假性背压。
    destination = Nv12Frame{};

    if (!impl_ || !impl_->pool || !impl_->processor || source_texture == nullptr)
    {
        return MediaStatus::invalid_state;
    }
    if (impl_->owner_thread_id != GetCurrentThreadId())
    {
        return MediaStatus::invalid_state;
    }

    D3D11_TEXTURE2D_DESC source_description{};
    source_texture->GetDesc(&source_description);
    if (!is_source_description_supported(source_description) || source_description.Width != impl_->pool->width ||
        source_description.Height != impl_->pool->height)
    {
        return MediaStatus::format_not_supported;
    }

    ComPtr<ID3D11Device> source_device;
    source_texture->GetDevice(source_device.ReleaseAndGetAddressOf());
    if (source_device.Get() != impl_->device.Get())
    {
        return MediaStatus::invalid_argument;
    }

    std::size_t slot_index = impl_->pool->slots.size();
    {
        std::lock_guard lock(impl_->pool->mutex);
        const auto slot = std::find_if(
            impl_->pool->slots.begin(),
            impl_->pool->slots.end(),
            [](const TextureSlot& candidate) { return !candidate.in_use; });
        if (slot == impl_->pool->slots.end())
        {
            return MediaStatus::would_block;
        }

        slot->in_use = true;
        slot_index = static_cast<std::size_t>(std::distance(impl_->pool->slots.begin(), slot));
    }

    try
    {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC input_view_description{};
        input_view_description.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        input_view_description.Texture2D.MipSlice = 0;
        input_view_description.Texture2D.ArraySlice = 0;

        ComPtr<ID3D11VideoProcessorInputView> input_view;
        auto result = impl_->video_device->CreateVideoProcessorInputView(
            source_texture,
            impl_->enumerator.Get(),
            &input_view_description,
            input_view.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            release_slot(impl_->pool, slot_index);
            return status_from_hresult(result);
        }

        const RECT frame_rectangle{
            0,
            0,
            static_cast<LONG>(source_description.Width),
            static_cast<LONG>(source_description.Height),
        };
        impl_->video_context->VideoProcessorSetStreamFrameFormat(
            impl_->processor.Get(),
            0,
            D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        impl_->video_context->VideoProcessorSetStreamSourceRect(
            impl_->processor.Get(),
            0,
            TRUE,
            &frame_rectangle);
        impl_->video_context->VideoProcessorSetStreamDestRect(
            impl_->processor.Get(),
            0,
            TRUE,
            &frame_rectangle);
        impl_->video_context->VideoProcessorSetOutputTargetRect(
            impl_->processor.Get(),
            TRUE,
            &frame_rectangle);

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE input_color_space{};
        input_color_space.RGB_Range = 0;
        input_color_space.YCbCr_Matrix = 1;
        input_color_space.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        impl_->video_context->VideoProcessorSetStreamColorSpace(
            impl_->processor.Get(),
            0,
            &input_color_space);

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE output_color_space{};
        output_color_space.RGB_Range = 0;
        output_color_space.YCbCr_Matrix = 1;
        output_color_space.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        impl_->video_context->VideoProcessorSetOutputColorSpace(
            impl_->processor.Get(),
            &output_color_space);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = input_view.Get();

        result = impl_->video_context->VideoProcessorBlt(
            impl_->processor.Get(),
            impl_->pool->slots[slot_index].output_view.Get(),
            0,
            1,
            &stream);
        if (FAILED(result))
        {
            release_slot(impl_->pool, slot_index);
            return status_from_hresult(result);
        }

        auto frame_impl = std::make_unique<Nv12Frame::Impl>();
        frame_impl->pool = impl_->pool;
        frame_impl->slot_index = slot_index;
        frame_impl->timing = timing;
        destination = Nv12Frame(std::move(frame_impl));
        return MediaStatus::ok;
    }
    catch (...)
    {
        release_slot(impl_->pool, slot_index);
        return MediaStatus::internal_error;
    }
}

std::uint32_t D3D11ColorConverter::width() const noexcept
{
    return impl_ && impl_->pool ? impl_->pool->width : 0;
}

std::uint32_t D3D11ColorConverter::height() const noexcept
{
    return impl_ && impl_->pool ? impl_->pool->height : 0;
}

std::size_t D3D11ColorConverter::pool_size() const noexcept
{
    return impl_ && impl_->pool ? impl_->pool->slots.size() : 0;
}

std::size_t D3D11ColorConverter::available_texture_count() const noexcept
{
    if (!impl_ || !impl_->pool)
    {
        return 0;
    }

    std::lock_guard lock(impl_->pool->mutex);
    return static_cast<std::size_t>(std::count_if(
        impl_->pool->slots.begin(),
        impl_->pool->slots.end(),
        [](const TextureSlot& slot) { return !slot.in_use; }));
}

} // namespace ezdesk::media
