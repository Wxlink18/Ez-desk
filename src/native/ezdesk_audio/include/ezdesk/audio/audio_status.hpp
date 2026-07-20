#pragma once

#include <cstdint>

namespace ezdesk::audio
{

enum class AudioStatus : std::uint8_t
{
    ok,
    timeout,
    invalid_argument,
    invalid_state,
    device_unavailable,
    codec_failure,
    platform_failure,
};

} // namespace ezdesk::audio
