#pragma once

#include "ezdesk/transport/transport_status.hpp"

#include <cstdint>
#include <chrono>
#include <span>
#include <vector>

namespace ezdesk::transport
{

struct RtcpNack final
{
    std::uint32_t sender_ssrc{};
    std::uint32_t media_ssrc{};
    std::vector<std::uint16_t> lost_sequences;
};

struct RtcpPli final
{
    std::uint32_t sender_ssrc{};
    std::uint32_t media_ssrc{};
};

struct RtcpReceiverReport final
{
    std::uint32_t sender_ssrc{};
    std::uint32_t source_ssrc{};
    std::uint8_t fraction_lost{};
    std::int32_t cumulative_packets_lost{};
    std::uint32_t extended_highest_sequence{};
    std::uint32_t interarrival_jitter{};
    std::uint32_t last_sender_report{};
    std::uint32_t delay_since_last_sender_report{};
};

[[nodiscard]] TransportStatus serialize_rtcp_nack(
    const RtcpNack& nack,
    std::vector<std::uint8_t>& wire) noexcept;
[[nodiscard]] TransportStatus parse_rtcp_nack(
    std::span<const std::uint8_t> wire,
    RtcpNack& nack) noexcept;
[[nodiscard]] TransportStatus serialize_rtcp_pli(
    const RtcpPli& pli,
    std::vector<std::uint8_t>& wire) noexcept;
[[nodiscard]] TransportStatus parse_rtcp_pli(
    std::span<const std::uint8_t> wire,
    RtcpPli& pli) noexcept;
[[nodiscard]] TransportStatus serialize_rtcp_receiver_report(
    const RtcpReceiverReport& report,
    std::vector<std::uint8_t>& wire) noexcept;
[[nodiscard]] TransportStatus parse_rtcp_receiver_report(
    std::span<const std::uint8_t> wire,
    RtcpReceiverReport& report) noexcept;

// RFC 3550 compact NTP 单位为 1/65536 秒；传入 RR 到达时刻即可得到往返时延。
[[nodiscard]] TransportStatus calculate_rtcp_rtt(
    std::uint32_t arrival_compact_ntp,
    const RtcpReceiverReport& report,
    std::chrono::milliseconds& rtt) noexcept;

} // namespace ezdesk::transport
