#pragma once

#include <cstdint>

namespace ezdesk::media
{

enum class MediaStatus : std::uint32_t
{
    ok = 0,
    invalid_argument,
    not_supported,
    codec_not_found,
    format_not_supported,
    would_block,
    timeout,
    need_more_input,
    stream_changed,
    gpu_failure,
    codec_failure,
    invalid_state,
    internal_error,
};

[[nodiscard]] constexpr bool succeeded(const MediaStatus status) noexcept
{
    return status == MediaStatus::ok;
}

[[nodiscard]] constexpr const char* media_status_name(const MediaStatus status) noexcept
{
    switch (status)
    {
    case MediaStatus::ok:
        return "ok";
    case MediaStatus::invalid_argument:
        return "invalid_argument";
    case MediaStatus::not_supported:
        return "not_supported";
    case MediaStatus::codec_not_found:
        return "codec_not_found";
    case MediaStatus::format_not_supported:
        return "format_not_supported";
    case MediaStatus::would_block:
        return "would_block";
    case MediaStatus::timeout:
        return "timeout";
    case MediaStatus::need_more_input:
        return "need_more_input";
    case MediaStatus::stream_changed:
        return "stream_changed";
    case MediaStatus::gpu_failure:
        return "gpu_failure";
    case MediaStatus::codec_failure:
        return "codec_failure";
    case MediaStatus::invalid_state:
        return "invalid_state";
    case MediaStatus::internal_error:
        return "internal_error";
    }

    return "unknown";
}

} // namespace ezdesk::media
