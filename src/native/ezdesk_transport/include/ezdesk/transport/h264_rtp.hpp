#pragma once

#include "ezdesk/transport/network_stats.hpp"
#include "ezdesk/transport/rtp_packet.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <unordered_set>
#include <vector>

namespace ezdesk::transport
{

struct H264RtpConfig final
{
    std::uint32_t ssrc{0x455A444Bu};
    std::uint8_t payload_type{96};
    std::uint16_t initial_sequence{};
    std::size_t max_packet_size{1200};
    std::size_t reorder_window{64};
    std::uint32_t clock_rate{90'000};
};

struct H264AccessUnit final
{
    std::vector<std::uint8_t> annex_b;
    std::uint32_t rtp_timestamp{};
    bool key_frame{};
};

class H264RtpPacketizer final
{
public:
    explicit H264RtpPacketizer(H264RtpConfig config) noexcept;

    [[nodiscard]] TransportStatus packetize(
        std::span<const std::uint8_t> annex_b,
        std::uint32_t rtp_timestamp,
        std::vector<RtpPacket>& packets) noexcept;

    [[nodiscard]] std::uint16_t next_sequence() const noexcept;

private:
    H264RtpConfig config_;
    std::uint16_t next_sequence_{};
};

class H264RtpReceiver final
{
public:
    explicit H264RtpReceiver(H264RtpConfig config) noexcept;

    // arrival_time 由调用方注入，测试无需依赖系统时钟，生产路径则传 steady_clock::now()。
    [[nodiscard]] TransportStatus push(
        RtpPacket packet,
        std::chrono::steady_clock::time_point arrival_time,
        std::vector<H264AccessUnit>& completed,
        std::vector<std::uint16_t>& nack_sequences) noexcept;

    [[nodiscard]] const NetworkStats& stats() const noexcept;

private:
    void drain_ordered(std::vector<H264AccessUnit>& completed) noexcept;
    void consume_ordered(const RtpPacket& packet, std::vector<H264AccessUnit>& completed) noexcept;
    void update_jitter(const RtpPacket& packet, std::chrono::steady_clock::time_point arrival_time) noexcept;

    H264RtpConfig config_;
    std::uint16_t expected_sequence_{};
    std::map<std::uint16_t, RtpPacket> pending_;
    std::unordered_set<std::uint16_t> reported_missing_;
    std::vector<std::uint8_t> current_access_unit_;
    std::uint32_t current_timestamp_{};
    bool has_current_timestamp_{};
    bool current_key_frame_{};
    NetworkStats stats_;
    bool has_transit_{};
    double previous_transit_{};
    double jitter_timestamp_units_{};
};

} // namespace ezdesk::transport
