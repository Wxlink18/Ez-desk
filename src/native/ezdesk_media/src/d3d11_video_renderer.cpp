#include "ezdesk/media/d3d11_video_renderer.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <utility>

namespace ezdesk::media
{
namespace
{

using Microsoft::WRL::ComPtr;

MediaStatus status_from_hresult(const HRESULT result) noexcept
{
    if (result == DXGI_ERROR_WAS_STILL_DRAWING)
    {
        return MediaStatus::would_block;
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
        result == DXGI_ERROR_DEVICE_HUNG)
    {
        return MediaStatus::gpu_failure;
    }
    if (result == DXGI_ERROR_UNSUPPORTED || result == E_NOINTERFACE)
    {
        return MediaStatus::not_supported;
    }
    if (result == E_INVALIDARG || result == DXGI_ERROR_INVALID_CALL)
    {
        return MediaStatus::invalid_argument;
    }
    return MediaStatus::gpu_failure;
}

} // namespace

struct D3D11VideoRenderer::Impl final
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VideoDevice> video_device;
    ComPtr<ID3D11VideoContext> video_context;
    ComPtr<ID3D11VideoProcessorEnumerator> enumerator;
    ComPtr<ID3D11VideoProcessor> processor;
    ComPtr<IDXGISwapChain1> swap_chain;
    HWND window{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t input_width{};
    std::uint32_t input_height{};
    std::uint64_t rendered_frames{};
    DWORD owner_thread_id{};

    [[nodiscard]] MediaStatus rebuild_video_processor(
        const std::uint32_t source_width,
        const std::uint32_t source_height) noexcept
    {
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
        content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        content.InputFrameRate = {60, 1};
        content.InputWidth = source_width;
        content.InputHeight = source_height;
        content.OutputFrameRate = {60, 1};
        content.OutputWidth = width;
        content.OutputHeight = height;
        content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

        auto result = video_device->CreateVideoProcessorEnumerator(
            &content,
            enumerator.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        UINT input_support = 0;
        UINT output_support = 0;
        result = enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &input_support);
        if (SUCCEEDED(result))
        {
            result = enumerator->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &output_support);
        }
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        if ((input_support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) == 0 ||
            (output_support & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT) == 0)
        {
            return MediaStatus::format_not_supported;
        }

        result = video_device->CreateVideoProcessor(enumerator.Get(), 0, processor.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        input_width = source_width;
        input_height = source_height;
        return MediaStatus::ok;
    }
};

D3D11VideoRenderer::D3D11VideoRenderer(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

D3D11VideoRenderer::~D3D11VideoRenderer() = default;
D3D11VideoRenderer::D3D11VideoRenderer(D3D11VideoRenderer&& other) noexcept = default;
D3D11VideoRenderer& D3D11VideoRenderer::operator=(D3D11VideoRenderer&& other) noexcept = default;

MediaStatus D3D11VideoRenderer::create(
    ID3D11Device* const device,
    void* const window_handle,
    const std::uint32_t width,
    const std::uint32_t height,
    std::unique_ptr<D3D11VideoRenderer>& renderer) noexcept
{
    renderer.reset();
    if (device == nullptr || window_handle == nullptr || width == 0 || height == 0)
    {
        return MediaStatus::invalid_argument;
    }

    try
    {
        auto impl = std::make_unique<Impl>();
        impl->device = device;
        impl->window = static_cast<HWND>(window_handle);
        impl->width = width;
        impl->height = height;
        impl->owner_thread_id = GetCurrentThreadId();
        device->GetImmediateContext(impl->context.ReleaseAndGetAddressOf());

        auto result = device->QueryInterface(IID_PPV_ARGS(impl->video_device.ReleaseAndGetAddressOf()));
        if (SUCCEEDED(result))
        {
            result = impl->context->QueryInterface(IID_PPV_ARGS(impl->video_context.ReleaseAndGetAddressOf()));
        }
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        ComPtr<IDXGIDevice> dxgi_device;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        result = device->QueryInterface(IID_PPV_ARGS(dxgi_device.ReleaseAndGetAddressOf()));
        if (SUCCEEDED(result))
        {
            result = dxgi_device->GetAdapter(adapter.ReleaseAndGetAddressOf());
        }
        if (SUCCEEDED(result))
        {
            result = adapter->GetParent(IID_PPV_ARGS(factory.ReleaseAndGetAddressOf()));
        }
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        DXGI_SWAP_CHAIN_DESC1 description{};
        description.Width = width;
        description.Height = height;
        description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.BufferCount = 2;
        description.Scaling = DXGI_SCALING_STRETCH;
        description.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        description.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        result = factory->CreateSwapChainForHwnd(
            device,
            impl->window,
            &description,
            nullptr,
            nullptr,
            impl->swap_chain.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        factory->MakeWindowAssociation(impl->window, DXGI_MWA_NO_ALT_ENTER);

        renderer = std::unique_ptr<D3D11VideoRenderer>(new D3D11VideoRenderer(std::move(impl)));
        return MediaStatus::ok;
    }
    catch (...)
    {
        renderer.reset();
        return MediaStatus::internal_error;
    }
}

MediaStatus D3D11VideoRenderer::render(const DecodedFrame& frame) noexcept
{
    if (!impl_ || impl_->owner_thread_id != GetCurrentThreadId() || !frame || frame.texture() == nullptr)
    {
        return MediaStatus::invalid_state;
    }

    D3D11_TEXTURE2D_DESC source_description{};
    frame.texture()->GetDesc(&source_description);
    if (source_description.Format != DXGI_FORMAT_NV12 || frame.width() == 0 || frame.height() == 0)
    {
        return MediaStatus::format_not_supported;
    }

    ComPtr<ID3D11Device> source_device;
    frame.texture()->GetDevice(source_device.ReleaseAndGetAddressOf());
    if (source_device.Get() != impl_->device.Get())
    {
        return MediaStatus::invalid_argument;
    }

    try
    {
        if (!impl_->enumerator || !impl_->processor || impl_->input_width != frame.width() ||
            impl_->input_height != frame.height())
        {
            const auto rebuild_status = impl_->rebuild_video_processor(frame.width(), frame.height());
            if (!succeeded(rebuild_status))
            {
                return rebuild_status;
            }
        }

        ComPtr<ID3D11Texture2D> back_buffer;
        auto result = impl_->swap_chain->GetBuffer(0, IID_PPV_ARGS(back_buffer.ReleaseAndGetAddressOf()));
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC input_description{};
        input_description.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        input_description.Texture2D.MipSlice =
            source_description.MipLevels == 0 ? 0 : frame.subresource_index() % source_description.MipLevels;
        input_description.Texture2D.ArraySlice =
            source_description.MipLevels == 0 ? 0 : frame.subresource_index() / source_description.MipLevels;

        ComPtr<ID3D11VideoProcessorInputView> input_view;
        result = impl_->video_device->CreateVideoProcessorInputView(
            frame.texture(),
            impl_->enumerator.Get(),
            &input_description,
            input_view.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC output_description{};
        output_description.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        output_description.Texture2D.MipSlice = 0;
        ComPtr<ID3D11VideoProcessorOutputView> output_view;
        result = impl_->video_device->CreateVideoProcessorOutputView(
            back_buffer.Get(),
            impl_->enumerator.Get(),
            &output_description,
            output_view.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        const RECT source_rectangle{0, 0, static_cast<LONG>(frame.width()), static_cast<LONG>(frame.height())};
        const RECT target_rectangle{0, 0, static_cast<LONG>(impl_->width), static_cast<LONG>(impl_->height)};
        impl_->video_context->VideoProcessorSetStreamFrameFormat(
            impl_->processor.Get(),
            0,
            D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        impl_->video_context->VideoProcessorSetStreamSourceRect(
            impl_->processor.Get(),
            0,
            TRUE,
            &source_rectangle);
        impl_->video_context->VideoProcessorSetStreamDestRect(
            impl_->processor.Get(),
            0,
            TRUE,
            &target_rectangle);
        impl_->video_context->VideoProcessorSetOutputTargetRect(
            impl_->processor.Get(),
            TRUE,
            &target_rectangle);

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE input_color_space{};
        input_color_space.YCbCr_Matrix = 1;
        input_color_space.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        impl_->video_context->VideoProcessorSetStreamColorSpace(
            impl_->processor.Get(),
            0,
            &input_color_space);

        D3D11_VIDEO_PROCESSOR_COLOR_SPACE output_color_space{};
        output_color_space.RGB_Range = 0;
        output_color_space.YCbCr_Matrix = 1;
        output_color_space.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        impl_->video_context->VideoProcessorSetOutputColorSpace(
            impl_->processor.Get(),
            &output_color_space);

        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = input_view.Get();
        result = impl_->video_context->VideoProcessorBlt(
            impl_->processor.Get(),
            output_view.Get(),
            0,
            1,
            &stream);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        result = impl_->swap_chain->Present(0, 0);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        ++impl_->rendered_frames;
        return MediaStatus::ok;
    }
    catch (...)
    {
        return MediaStatus::internal_error;
    }
}

MediaStatus D3D11VideoRenderer::resize(const std::uint32_t width, const std::uint32_t height) noexcept
{
    if (!impl_ || impl_->owner_thread_id != GetCurrentThreadId() || width == 0 || height == 0)
    {
        return MediaStatus::invalid_argument;
    }

    impl_->context->ClearState();
    const auto result = impl_->swap_chain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    if (FAILED(result))
    {
        return status_from_hresult(result);
    }
    impl_->width = width;
    impl_->height = height;
    impl_->enumerator.Reset();
    impl_->processor.Reset();
    return MediaStatus::ok;
}

std::uint32_t D3D11VideoRenderer::width() const noexcept
{
    return impl_ ? impl_->width : 0;
}

std::uint32_t D3D11VideoRenderer::height() const noexcept
{
    return impl_ ? impl_->height : 0;
}

std::uint64_t D3D11VideoRenderer::rendered_frame_count() const noexcept
{
    return impl_ ? impl_->rendered_frames : 0;
}

} // namespace ezdesk::media
