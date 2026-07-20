#pragma once

#include "ezdesk/transport/rtp_packet.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ezdesk::transport
{

struct NetworkImpairmentConfig final
{
    std::uint32_t loss_every_nth{};
    std::uint32_t duplicate_every_nth{};
    std::uint32_t reorder_every_nth{};
    std::chrono::milliseconds base_delay{20};
    std::chrono::milliseconds jitter{5};
    std::uint64_t bandwidth_bits_per_second{10'000'000};
    std::size_t max_queue_packets{1'024};
};

struct NetworkImpairmentStats final
{
    std::uint64_t packets_submitted{};
    std::uint64_t packets_delivered{};
    std::uint64_t packets_dropped{};
    std::uint64_t packets_duplicated{};
    std::uint64_t packets_reordered{};
    std::uint64_t queue_overflow{};
    std::uint64_t bytes_delivered{};
};

// 可重复的虚拟链路：不依赖管理员权限即可在 CI 中稳定复现丢包、抖动和限带宽。
class DeterministicNetworkLink final
{
public:
    explicit DeterministicNetworkLink(NetworkImpairmentConfig config = {}) noexcept;

    [[nodiscard]] TransportStatus submit(
        const RtpPacket& packet,
        std::chrono::steady_clock::time_point now) noexcept;
    [[nodiscard]] TransportStatus poll(
        std::chrono::steady_clock::time_point now,
        std::vector<RtpPacket>& ready) noexcept;

    [[nodiscard]] const NetworkImpairmentStats& stats() const noexcept;
    [[nodiscard]] std::size_t queued_packets() const noexcept;

private:
    struct ScheduledPacket final
    {
        RtpPacket packet;
        std::chrono::steady_clock::time_point ready_at;
        std::uint64_t order{};
    };

    NetworkImpairmentConfig config_;
    std::vector<ScheduledPacket> queue_;
    std::chrono::steady_clock::time_point next_transmit_at_{};
    bool has_transmit_time_{};
    std::uint64_t order_{};
    NetworkImpairmentStats stats_;
};

} // namespace ezdesk::transport
