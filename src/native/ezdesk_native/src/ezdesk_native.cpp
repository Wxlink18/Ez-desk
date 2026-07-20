#include "ezdesk_native.h"

#include "ezdesk/capture/desktop_duplication_capture.hpp"
#include "ezdesk/capture/display.hpp"
#include "ezdesk/core/runtime.hpp"
#include "ezdesk/input/input_session.hpp"
#include "ezdesk/input/windows_input_sink.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <exception>
#include <memory>
#include <new>
#include <mutex>
#include <vector>

struct ezdesk_capture_session
{
    std::unique_ptr<ezdesk::capture::DesktopDuplicationCapture> capture;
};

struct ezdesk_input_session
{
    std::mutex mutex;
    std::unique_ptr<ezdesk::input::InputSession> session;
};

namespace
{

void copy_utf8(char* destination, const std::size_t capacity, const std::string_view source) noexcept
{
    if (capacity == 0)
    {
        return;
    }

    const auto length = std::min(capacity - 1, source.size());
    std::memcpy(destination, source.data(), length);
    destination[length] = '\0';
}

ezdesk_status to_abi_status(const ezdesk::capture::CaptureStatus status) noexcept
{
    using ezdesk::capture::CaptureStatus;

    switch (status)
    {
    case CaptureStatus::ok:
        return EZDESK_STATUS_OK;
    case CaptureStatus::invalid_argument:
        return EZDESK_STATUS_INVALID_ARGUMENT;
    case CaptureStatus::not_found:
        return EZDESK_STATUS_NOT_FOUND;
    case CaptureStatus::not_supported:
        return EZDESK_STATUS_NOT_SUPPORTED;
    case CaptureStatus::timeout:
        return EZDESK_STATUS_TIMEOUT;
    case CaptureStatus::access_denied:
        return EZDESK_STATUS_ACCESS_DENIED;
    case CaptureStatus::access_lost:
        return EZDESK_STATUS_ACCESS_LOST;
    case CaptureStatus::device_busy:
        return EZDESK_STATUS_DEVICE_BUSY;
    case CaptureStatus::gpu_failure:
        return EZDESK_STATUS_GPU_FAILURE;
    case CaptureStatus::invalid_state:
        return EZDESK_STATUS_INVALID_STATE;
    case CaptureStatus::internal_error:
    default:
        return EZDESK_STATUS_INTERNAL_ERROR;
    }
}

ezdesk_status to_abi_status(const ezdesk::input::InputStatus status) noexcept
{
    using ezdesk::input::InputStatus;
    switch (status)
    {
    case InputStatus::ok: return EZDESK_STATUS_OK;
    case InputStatus::invalid_argument:
    case InputStatus::malformed_message: return EZDESK_STATUS_INVALID_ARGUMENT;
    case InputStatus::unsupported_version: return EZDESK_STATUS_NOT_SUPPORTED;
    case InputStatus::wrong_session: return EZDESK_STATUS_WRONG_SESSION;
    case InputStatus::access_denied: return EZDESK_STATUS_ACCESS_DENIED;
    case InputStatus::expired: return EZDESK_STATUS_EXPIRED;
    case InputStatus::replay_detected: return EZDESK_STATUS_REPLAY_DETECTED;
    case InputStatus::invalid_state: return EZDESK_STATUS_INVALID_STATE;
    case InputStatus::injection_failed: return EZDESK_STATUS_INJECTION_FAILED;
    case InputStatus::internal_error:
    default: return EZDESK_STATUS_INTERNAL_ERROR;
    }
}

void copy_display_info(
    ezdesk_display_info& destination,
    const ezdesk::capture::DisplayInfo& source) noexcept
{
    destination = {};
    destination.struct_size = sizeof(destination);
    destination.display_index = source.display_index;
    destination.adapter_luid = source.adapter_luid;
    destination.output_index = source.output_index;
    destination.width = source.width;
    destination.height = source.height;
    destination.desktop_left = source.desktop_left;
    destination.desktop_top = source.desktop_top;
    destination.desktop_right = source.desktop_right;
    destination.desktop_bottom = source.desktop_bottom;
    destination.rotation = static_cast<std::uint32_t>(source.rotation);
    destination.attached_to_desktop = source.attached_to_desktop ? 1U : 0U;
    copy_utf8(destination.device_name, sizeof(destination.device_name), source.device_name);
    copy_utf8(destination.adapter_name, sizeof(destination.adapter_name), source.adapter_name);
}

} // namespace

uint32_t EZDESK_CALL ezdesk_get_abi_version(void) noexcept
{
    return ezdesk::core::runtime_info().abi_version;
}

ezdesk_status EZDESK_CALL ezdesk_get_runtime_info(ezdesk_runtime_info* const info) noexcept
{
    if (info == nullptr)
    {
        return EZDESK_STATUS_INVALID_ARGUMENT;
    }

    // 结构尺寸由调用方填写。先校验再写入，避免旧版或恶意调用方造成越界写。
    if (info->struct_size != sizeof(ezdesk_runtime_info))
    {
        return EZDESK_STATUS_ABI_MISMATCH;
    }

    try
    {
        const auto runtime = ezdesk::core::runtime_info();
        info->abi_version = runtime.abi_version;
        info->version_major = runtime.version_major;
        info->version_minor = runtime.version_minor;
        info->version_patch = runtime.version_patch;
        copy_utf8(info->build_id, sizeof(info->build_id), runtime.build_id);
        return EZDESK_STATUS_OK;
    }
    catch (...)
    {
        // 任何 C++ 异常都必须在 DLL 内终止传播；跨越 C ABI 会产生未定义行为。
        return EZDESK_STATUS_INTERNAL_ERROR;
    }
}

const char* EZDESK_CALL ezdesk_status_message(const ezdesk_status status) noexcept
{
    switch (status)
    {
    case EZDESK_STATUS_OK:
        return "ok";
    case EZDESK_STATUS_INVALID_ARGUMENT:
        return "invalid argument";
    case EZDESK_STATUS_ABI_MISMATCH:
        return "ABI mismatch";
    case EZDESK_STATUS_INTERNAL_ERROR:
        return "internal error";
    case EZDESK_STATUS_BUFFER_TOO_SMALL:
        return "buffer too small";
    case EZDESK_STATUS_NOT_FOUND:
        return "not found";
    case EZDESK_STATUS_NOT_SUPPORTED:
        return "not supported";
    case EZDESK_STATUS_TIMEOUT:
        return "timeout";
    case EZDESK_STATUS_ACCESS_DENIED:
        return "access denied";
    case EZDESK_STATUS_ACCESS_LOST:
        return "access lost";
    case EZDESK_STATUS_DEVICE_BUSY:
        return "device busy";
    case EZDESK_STATUS_GPU_FAILURE:
        return "GPU failure";
    case EZDESK_STATUS_INVALID_STATE:
        return "invalid state";
    case EZDESK_STATUS_EXPIRED:
        return "expired";
    case EZDESK_STATUS_REPLAY_DETECTED:
        return "replay detected";
    case EZDESK_STATUS_WRONG_SESSION:
        return "wrong session";
    case EZDESK_STATUS_INJECTION_FAILED:
        return "input injection failed";
    default:
        return "unknown status";
    }
}

ezdesk_status EZDESK_CALL ezdesk_input_create(
    const ezdesk_input_session_config* const config,
    ezdesk_input_handle* const session) noexcept
{
    if (config == nullptr || session == nullptr) return EZDESK_STATUS_INVALID_ARGUMENT;
    *session = nullptr;
    if (config->struct_size != sizeof(ezdesk_input_session_config)) return EZDESK_STATUS_ABI_MISMATCH;
    if (config->enable_system_injection > 1u) return EZDESK_STATUS_INVALID_ARGUMENT;
    try
    {
        ezdesk::input::SessionId id{};
        std::copy_n(config->session_id, id.size(), id.begin());
        if (std::ranges::all_of(id, [](const std::uint8_t value) { return value == 0; }))
            return EZDESK_STATUS_INVALID_ARGUMENT;
        std::unique_ptr<ezdesk::input::IInputSink> sink;
        if (config->enable_system_injection != 0)
            sink = std::make_unique<ezdesk::input::WindowsInputSink>();
        else
            sink = std::make_unique<ezdesk::input::NullInputSink>();
        auto handle = std::make_unique<ezdesk_input_session>();
        handle->session = std::make_unique<ezdesk::input::InputSession>(id, std::move(sink));
        *session = handle.release();
        return EZDESK_STATUS_OK;
    }
    catch (...)
    {
        return EZDESK_STATUS_INTERNAL_ERROR;
    }
}

void EZDESK_CALL ezdesk_input_destroy(ezdesk_input_handle const session) noexcept
{
    delete session;
}

ezdesk_status EZDESK_CALL ezdesk_input_grant(
    ezdesk_input_handle const session, const uint32_t permission) noexcept
{
    if (session == nullptr) return EZDESK_STATUS_INVALID_ARGUMENT;
    std::scoped_lock lock(session->mutex);
    if (permission == EZDESK_INPUT_PERMISSION_VIEW_ONLY)
        return to_abi_status(session->session->grant_view_only());
    if (permission == EZDESK_INPUT_PERMISSION_CONTROL)
        return to_abi_status(session->session->grant_control());
    return EZDESK_STATUS_INVALID_ARGUMENT;
}

ezdesk_status EZDESK_CALL ezdesk_input_revoke(ezdesk_input_handle const session) noexcept
{
    if (session == nullptr) return EZDESK_STATUS_INVALID_ARGUMENT;
    std::scoped_lock lock(session->mutex);
    return to_abi_status(session->session->revoke());
}

ezdesk_status EZDESK_CALL ezdesk_input_dispatch(
    ezdesk_input_handle const session, const ezdesk_input_event* const event,
    const uint64_t now_unix_ms) noexcept
{
    if (session == nullptr || event == nullptr || now_unix_ms == 0) return EZDESK_STATUS_INVALID_ARGUMENT;
    if (event->struct_size != sizeof(ezdesk_input_event)) return EZDESK_STATUS_ABI_MISMATCH;
    ezdesk::input::InputEvent native{};
    std::copy_n(event->session_id, native.session_id.size(), native.session_id.begin());
    native.sequence = event->sequence;
    native.expires_at_unix_ms = event->expires_at_unix_ms;
    native.type = static_cast<ezdesk::input::InputEventType>(event->type);
    native.x = event->x;
    native.y = event->y;
    native.data = event->data;
    native.virtual_key = event->virtual_key;
    native.pressed = event->pressed != 0;
    native.extended_key = event->extended_key != 0;
    if (event->pressed > 1u || event->extended_key > 1u) return EZDESK_STATUS_INVALID_ARGUMENT;
    std::scoped_lock lock(session->mutex);
    return to_abi_status(session->session->dispatch(native, now_unix_ms));
}

ezdesk_status EZDESK_CALL ezdesk_input_get_info(
    ezdesk_input_handle const session, ezdesk_input_session_info* const info) noexcept
{
    if (session == nullptr || info == nullptr) return EZDESK_STATUS_INVALID_ARGUMENT;
    if (info->struct_size != sizeof(ezdesk_input_session_info)) return EZDESK_STATUS_ABI_MISMATCH;
    std::scoped_lock lock(session->mutex);
    const auto& stats = session->session->stats();
    info->state = static_cast<uint32_t>(session->session->state());
    info->events_received = stats.events_received;
    info->events_injected = stats.events_injected;
    info->events_rejected = stats.events_rejected;
    info->replayed_events = stats.replayed_events;
    info->expired_events = stats.expired_events;
    return EZDESK_STATUS_OK;
}

ezdesk_status EZDESK_CALL ezdesk_enumerate_displays(
    ezdesk_display_info* const displays,
    const uint32_t capacity,
    const uint32_t display_info_size,
    uint32_t* const required_count) noexcept
{
    if (required_count == nullptr || display_info_size != sizeof(ezdesk_display_info))
    {
        return required_count == nullptr ? EZDESK_STATUS_INVALID_ARGUMENT : EZDESK_STATUS_ABI_MISMATCH;
    }
    if (capacity > 0 && displays == nullptr)
    {
        return EZDESK_STATUS_INVALID_ARGUMENT;
    }

    try
    {
        std::vector<ezdesk::capture::DisplayInfo> native_displays;
        const auto status = ezdesk::capture::enumerate_displays(native_displays);
        if (!ezdesk::capture::succeeded(status))
        {
            *required_count = 0;
            return to_abi_status(status);
        }

        *required_count = static_cast<uint32_t>(native_displays.size());
        if (capacity < native_displays.size())
        {
            return EZDESK_STATUS_BUFFER_TOO_SMALL;
        }

        for (std::size_t index = 0; index < native_displays.size(); ++index)
        {
            copy_display_info(displays[index], native_displays[index]);
        }

        return EZDESK_STATUS_OK;
    }
    catch (...)
    {
        *required_count = 0;
        return EZDESK_STATUS_INTERNAL_ERROR;
    }
}

ezdesk_status EZDESK_CALL ezdesk_capture_create(
    const ezdesk_capture_config* const config,
    ezdesk_capture_handle* const capture) noexcept
{
    if (capture == nullptr || config == nullptr)
    {
        return EZDESK_STATUS_INVALID_ARGUMENT;
    }
    *capture = nullptr;

    if (config->struct_size != sizeof(ezdesk_capture_config))
    {
        return EZDESK_STATUS_ABI_MISMATCH;
    }

    try
    {
        std::unique_ptr<ezdesk::capture::DesktopDuplicationCapture> native_capture;
        const auto status = ezdesk::capture::DesktopDuplicationCapture::create(
            config->display_index,
            native_capture);
        if (!ezdesk::capture::succeeded(status))
        {
            return to_abi_status(status);
        }

        auto session = std::unique_ptr<ezdesk_capture_session>(new (std::nothrow) ezdesk_capture_session{});
        if (!session)
        {
            return EZDESK_STATUS_INTERNAL_ERROR;
        }

        session->capture = std::move(native_capture);
        *capture = session.release();
        return EZDESK_STATUS_OK;
    }
    catch (...)
    {
        return EZDESK_STATUS_INTERNAL_ERROR;
    }
}

void EZDESK_CALL ezdesk_capture_destroy(ezdesk_capture_handle capture) noexcept
{
    delete capture;
}

ezdesk_status EZDESK_CALL ezdesk_capture_acquire_next_frame(
    ezdesk_capture_handle const capture,
    const uint32_t timeout_ms,
    ezdesk_capture_frame_info* const frame_info) noexcept
{
    if (capture == nullptr || frame_info == nullptr)
    {
        return EZDESK_STATUS_INVALID_ARGUMENT;
    }
    if (frame_info->struct_size != sizeof(ezdesk_capture_frame_info))
    {
        return EZDESK_STATUS_ABI_MISMATCH;
    }

    try
    {
        ezdesk::capture::CapturedFrame frame;
        const auto status = capture->capture->acquire_next_frame(timeout_ms, frame);
        if (!ezdesk::capture::succeeded(status))
        {
            return to_abi_status(status);
        }

        const auto& metadata = frame.metadata();
        frame_info->sequence = metadata.sequence;
        frame_info->acquired_qpc = metadata.acquired_qpc;
        frame_info->present_qpc = metadata.present_qpc;
        frame_info->mouse_update_qpc = metadata.mouse_update_qpc;
        frame_info->qpc_frequency = metadata.qpc_frequency;
        frame_info->width = metadata.width;
        frame_info->height = metadata.height;
        frame_info->accumulated_frames = metadata.accumulated_frames;
        frame_info->dirty_rect_count = metadata.dirty_rect_count;
        frame_info->move_rect_count = metadata.move_rect_count;
        frame_info->pointer_shape_bytes = metadata.pointer_shape_bytes;
        frame_info->pointer_x = metadata.pointer_x;
        frame_info->pointer_y = metadata.pointer_y;
        frame_info->pointer_visible = metadata.pointer_visible ? 1U : 0U;
        return EZDESK_STATUS_OK;
    }
    catch (...)
    {
        return EZDESK_STATUS_INTERNAL_ERROR;
    }
}
