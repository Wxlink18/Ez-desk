#pragma once

#include <cstdint>

namespace ezdesk::capture
{

enum class CaptureStatus : std::uint32_t
{
    ok = 0,
    invalid_argument,
    not_found,
    not_supported,
    timeout,
    access_denied,
    access_lost,
    device_busy,
    gpu_failure,
    invalid_state,
    internal_error,
};

[[nodiscard]] constexpr bool succeeded(const CaptureStatus status) noexcept
{
    return status == CaptureStatus::ok;
}

} // namespace ezdesk::capture

