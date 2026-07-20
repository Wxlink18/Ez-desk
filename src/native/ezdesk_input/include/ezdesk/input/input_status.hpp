#pragma once

#include <cstdint>

namespace ezdesk::input
{

enum class InputStatus : std::uint32_t
{
    ok = 0,
    invalid_argument,
    malformed_message,
    unsupported_version,
    wrong_session,
    access_denied,
    expired,
    replay_detected,
    invalid_state,
    injection_failed,
    internal_error
};

[[nodiscard]] constexpr bool succeeded(const InputStatus status) noexcept { return status == InputStatus::ok; }

} // namespace ezdesk::input
