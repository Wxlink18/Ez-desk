#pragma once

#include "ezdesk/transport/rtcp.hpp"
#include "ezdesk/transport/rtp_packet.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <span>
#include <unordered_map>
#include <vector>

namespace ezdesk::transport
{

struct SendHistoryConfig final
{
    std::size_t max_packets{512};
    std::chrono::milliseconds max_age{1'000};
    std::size_t max_nack_batch{64};
};

struct SenderFeedbackStats final
{
    std::uint64_t packets_cached{};
    std::uint64_t packets_expired{};
    std::uint64_t nack_requests{};
    std::uint64_t retransmissions{};
    std::uint64_t retransmission_misses{};
    std::uint64_t pli_requests{};
    std::uint64_t pli_suppressed{};
};

class RtpSendHistory final
{
public:
    explicit RtpSendHistory(SendHistoryConfig config = {}) noexcept;

    [[nodiscard]] TransportStatus store(
        const RtpPacket& packet,
        std::chrono::steady_clock::time_point sent_at) noexcept;

    [[nodiscard]] TransportStatus find_retransmissions(
        std::span<const std::uint16_t> sequences,
        std::chrono::steady_clock::time_point now,
        std::vector<RtpPacket>& packets,
        std::uint64_t& misses) noexcept;

    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] std::uint64_t expired_count() const noexcept;
    [[nodiscard]] TransportStatus update_max_age(std::chrono::milliseconds max_age) noexcept;
    [[nodiscard]] std::chrono::milliseconds max_age() const noexcept;

private:
    struct StoredPacket final
    {
        RtpPacket packet;
        std::chrono::steady_clock::time_point sent_at;
        std::uint64_t generation{};
    };
    struct OrderEntry final
    {
        std::uint16_t sequence{};
        std::uint64_t generation{};
    };

    void expire(std::chrono::steady_clock::time_point now) noexcept;

    SendHistoryConfig config_;
    std::unordered_map<std::uint16_t, StoredPacket> packets_;
    std::deque<OrderEntry> order_;
    std::uint64_t generation_{};
    std::uint64_t expired_count_{};
};

class SenderFeedbackController final
{
public:
    SenderFeedbackController(
        std::uint32_t media_ssrc,
        SendHistoryConfig history_config = {},
        std::chrono::milliseconds pli_min_interval = std::chrono::milliseconds{250}) noexcept;

    [[nodiscard]] TransportStatus remember(
        const RtpPacket& packet,
        std::chrono::steady_clock::time_point sent_at) noexcept;

    [[nodiscard]] TransportStatus handle_nack(
        const RtcpNack& nack,
        std::chrono::steady_clock::time_point now,
        std::vector<RtpPacket>& retransmissions) noexcept;

    [[nodiscard]] TransportStatus handle_pli(
        const RtcpPli& pli,
        std::chrono::steady_clock::time_point now,
        bool& request_key_frame) noexcept;

    [[nodiscard]] const SenderFeedbackStats& stats() const noexcept;
    [[nodiscard]] std::size_t history_size() const noexcept;
    [[nodiscard]] TransportStatus update_network_timing(
        std::chrono::milliseconds rtt,
        std::chrono::milliseconds jitter) noexcept;
    [[nodiscard]] std::chrono::milliseconds retransmission_window() const noexcept;

private:
    std::uint32_t media_ssrc_{};
    RtpSendHistory history_;
    std::chrono::milliseconds pli_min_interval_{};
    std::chrono::steady_clock::time_point last_pli_{};
    bool has_last_pli_{};
    SenderFeedbackStats stats_;
};

} // namespace ezdesk::transport
