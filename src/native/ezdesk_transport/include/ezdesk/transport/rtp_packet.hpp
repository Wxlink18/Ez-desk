#pragma once

#include "ezdesk/transport/transport_status.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ezdesk::transport
{

inline constexpr std::size_t rtp_fixed_header_size = 12;

struct RtpPacket final
{
    std::uint8_t payload_type{96};
    bool marker{};
    std::uint16_t sequence_number{};
    std::uint32_t timestamp{};
    std::uint32_t ssrc{};
    std::vector<std::uint8_t> payload;
};

[[nodiscard]] TransportStatus serialize_rtp(
    const RtpPacket& packet,
    std::vector<std::uint8_t>& wire) noexcept;

[[nodiscard]] TransportStatus parse_rtp(
    std::span<const std::uint8_t> wire,
    RtpPacket& packet) noexcept;

} // namespace ezdesk::transport

