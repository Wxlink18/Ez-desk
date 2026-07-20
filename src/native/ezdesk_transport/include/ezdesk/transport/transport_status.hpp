#pragma once

#include <cstdint>

namespace ezdesk::transport
{

enum class TransportStatus : std::uint32_t
{
    ok = 0,
    invalid_argument,
    malformed_packet,
    unsupported_packet,
    would_block,
    timeout,
    socket_failure,
    access_unit_lost,
    invalid_state,
    internal_error,
};

[[nodiscard]] constexpr const char* transport_status_name(const TransportStatus status) noexcept
{
    switch (status)
    {
    case TransportStatus::ok: return "ok";
    case TransportStatus::invalid_argument: return "invalid_argument";
    case TransportStatus::malformed_packet: return "malformed_packet";
    case TransportStatus::unsupported_packet: return "unsupported_packet";
    case TransportStatus::would_block: return "would_block";
    case TransportStatus::timeout: return "timeout";
    case TransportStatus::socket_failure: return "socket_failure";
    case TransportStatus::access_unit_lost: return "access_unit_lost";
    case TransportStatus::invalid_state: return "invalid_state";
    case TransportStatus::internal_error: return "internal_error";
    }
    return "unknown";
}

} // namespace ezdesk::transport
