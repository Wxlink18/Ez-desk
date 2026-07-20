#include "ezdesk/capture/desktop_duplication_capture.hpp"

#include "dxgi_display.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace ezdesk::capture
{
namespace
{

using Microsoft::WRL::ComPtr;

class DuplicationState final
{
public:
    DisplayInfo display;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> duplication;
    bool frame_acquired{};
    std::uint64_t sequence{};
    std::int64_t qpc_frequency{};
    DWORD owner_thread_id{};

    ~DuplicationState()
    {
        release_frame();
    }

    void release_frame() noexcept
    {
        if (!frame_acquired || !duplication)
        {
            return;
        }

        // ReleaseFrame 必须与每次成功 AcquireNextFrame 成对，即使后续纹理查询失败。
        duplication->ReleaseFrame();
        frame_acquired = false;
    }
};

std::uint32_t query_dirty_rect_count(IDXGIOutputDuplication* const duplication) noexcept
{
    UINT required_bytes = 0;
    const auto result = duplication->GetFrameDirtyRects(0, nullptr, &required_bytes);
    if (result != DXGI_ERROR_MORE_DATA && FAILED(result))
    {
        return 0;
    }

    return required_bytes / static_cast<std::uint32_t>(sizeof(RECT));
}

std::uint32_t query_move_rect_count(IDXGIOutputDuplication* const duplication) noexcept
{
    UINT required_bytes = 0;
    const auto result = duplication->GetFrameMoveRects(0, nullptr, &required_bytes);
    if (result != DXGI_ERROR_MORE_DATA && FAILED(result))
    {
        return 0;
    }

    return required_bytes / static_cast<std::uint32_t>(sizeof(DXGI_OUTDUPL_MOVE_RECT));
}

CaptureStatus create_d3d_device(
    IDXGIAdapter1* const adapter,
    ComPtr<ID3D11Device>& device,
    ComPtr<ID3D11DeviceContext>& context) noexcept
{
    constexpr D3D_FEATURE_LEVEL feature_levels[]{
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };

    D3D_FEATURE_LEVEL created_level{};
    const auto result = D3D11CreateDevice(
        adapter,
        D3D_DRIVER_TYPE_UNKNOWN,
        nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        feature_levels,
        static_cast<UINT>(std::size(feature_levels)),
        D3D11_SDK_VERSION,
        device.ReleaseAndGetAddressOf(),
        &created_level,
        context.ReleaseAndGetAddressOf());

    if (FAILED(result))
    {
        return detail::status_from_dxgi_error(result);
    }

    return CaptureStatus::ok;
}

} // namespace

struct CapturedFrame::Impl final
{
    std::shared_ptr<DuplicationState> state;
    ComPtr<ID3D11Texture2D> texture;
    FrameMetadata metadata;

    ~Impl()
    {
        if (state)
        {
            state->release_frame();
        }
    }
};

struct DesktopDuplicationCapture::Impl final
{
    std::shared_ptr<DuplicationState> state;
};

CapturedFrame::CapturedFrame() noexcept = default;
CapturedFrame::~CapturedFrame() = default;
CapturedFrame::CapturedFrame(CapturedFrame&& other) noexcept = default;
CapturedFrame& CapturedFrame::operator=(CapturedFrame&& other) noexcept = default;

CapturedFrame::CapturedFrame(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

CapturedFrame::operator bool() const noexcept
{
    return impl_ != nullptr;
}

ID3D11Texture2D* CapturedFrame::texture() const noexcept
{
    return impl_ ? impl_->texture.Get() : nullptr;
}

const FrameMetadata& CapturedFrame::metadata() const noexcept
{
    static constexpr FrameMetadata empty{};
    return impl_ ? impl_->metadata : empty;
}

DesktopDuplicationCapture::DesktopDuplicationCapture(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

DesktopDuplicationCapture::~DesktopDuplicationCapture() = default;
DesktopDuplicationCapture::DesktopDuplicationCapture(DesktopDuplicationCapture&& other) noexcept = default;
DesktopDuplicationCapture& DesktopDuplicationCapture::operator=(DesktopDuplicationCapture&& other) noexcept = default;

CaptureStatus DesktopDuplicationCapture::create(
    const std::uint32_t display_index,
    std::unique_ptr<DesktopDuplicationCapture>& capture) noexcept
{
    capture.reset();

    try
    {
        std::vector<detail::NativeDisplay> displays;
        const auto enumerate_status = detail::enumerate_native_displays(displays);
        if (!succeeded(enumerate_status))
        {
            return enumerate_status;
        }
        if (display_index >= displays.size())
        {
            return CaptureStatus::not_found;
        }

        auto& selected_display = displays[display_index];
        auto state = std::make_shared<DuplicationState>();
        state->display = selected_display.info;

        const auto device_status = create_d3d_device(selected_display.adapter.Get(), state->device, state->context);
        if (!succeeded(device_status))
        {
            return device_status;
        }

        const auto duplicate_result = selected_display.output->DuplicateOutput(
            state->device.Get(),
            state->duplication.ReleaseAndGetAddressOf());
        if (FAILED(duplicate_result))
        {
            return detail::status_from_dxgi_error(duplicate_result);
        }

        LARGE_INTEGER frequency{};
        if (QueryPerformanceFrequency(&frequency) == FALSE)
        {
            return CaptureStatus::internal_error;
        }
        state->qpc_frequency = frequency.QuadPart;
        state->owner_thread_id = GetCurrentThreadId();

        auto impl = std::make_unique<Impl>();
        impl->state = std::move(state);
        capture = std::unique_ptr<DesktopDuplicationCapture>(
            new DesktopDuplicationCapture(std::move(impl)));
        return CaptureStatus::ok;
    }
    catch (...)
    {
        capture.reset();
        return CaptureStatus::internal_error;
    }
}

CaptureStatus DesktopDuplicationCapture::acquire_next_frame(
    const std::uint32_t timeout_ms,
    CapturedFrame& frame) noexcept
{
    // 先释放调用方传入的旧帧，确保每次 AcquireNextFrame 前上一帧都已归还给 DXGI。
    frame = CapturedFrame{};

    if (!impl_ || !impl_->state || !impl_->state->duplication)
    {
        return CaptureStatus::invalid_state;
    }

    auto& state = *impl_->state;
    if (state.owner_thread_id != GetCurrentThreadId())
    {
        return CaptureStatus::invalid_state;
    }
    if (state.frame_acquired)
    {
        return CaptureStatus::invalid_state;
    }

    DXGI_OUTDUPL_FRAME_INFO frame_info{};
    ComPtr<IDXGIResource> resource;
    const auto acquire_result = state.duplication->AcquireNextFrame(
        timeout_ms,
        &frame_info,
        resource.ReleaseAndGetAddressOf());
    if (FAILED(acquire_result))
    {
        return detail::status_from_dxgi_error(acquire_result);
    }

    state.frame_acquired = true;

    try
    {
        ComPtr<ID3D11Texture2D> texture;
        const auto texture_result = resource.As(&texture);
        if (FAILED(texture_result))
        {
            state.release_frame();
            return detail::status_from_dxgi_error(texture_result);
        }

        D3D11_TEXTURE2D_DESC texture_description{};
        texture->GetDesc(&texture_description);

        LARGE_INTEGER acquired_time{};
        if (QueryPerformanceCounter(&acquired_time) == FALSE)
        {
            state.release_frame();
            return CaptureStatus::internal_error;
        }

        auto frame_impl = std::make_unique<CapturedFrame::Impl>();
        frame_impl->state = impl_->state;
        frame_impl->texture = std::move(texture);
        frame_impl->metadata.sequence = ++state.sequence;
        frame_impl->metadata.acquired_qpc = acquired_time.QuadPart;
        frame_impl->metadata.present_qpc = frame_info.LastPresentTime.QuadPart;
        frame_impl->metadata.mouse_update_qpc = frame_info.LastMouseUpdateTime.QuadPart;
        frame_impl->metadata.qpc_frequency = state.qpc_frequency;
        frame_impl->metadata.width = texture_description.Width;
        frame_impl->metadata.height = texture_description.Height;
        frame_impl->metadata.accumulated_frames = frame_info.AccumulatedFrames;
        frame_impl->metadata.dirty_rect_count = query_dirty_rect_count(state.duplication.Get());
        frame_impl->metadata.move_rect_count = query_move_rect_count(state.duplication.Get());
        frame_impl->metadata.pointer_shape_bytes = frame_info.PointerShapeBufferSize;
        frame_impl->metadata.pointer_x = frame_info.PointerPosition.Position.x;
        frame_impl->metadata.pointer_y = frame_info.PointerPosition.Position.y;
        frame_impl->metadata.pointer_visible = frame_info.PointerPosition.Visible != FALSE;

        frame = CapturedFrame(std::move(frame_impl));
        return CaptureStatus::ok;
    }
    catch (...)
    {
        state.release_frame();
        return CaptureStatus::internal_error;
    }
}

const DisplayInfo& DesktopDuplicationCapture::display() const noexcept
{
    static const DisplayInfo empty{};
    return impl_ && impl_->state ? impl_->state->display : empty;
}

} // namespace ezdesk::capture
