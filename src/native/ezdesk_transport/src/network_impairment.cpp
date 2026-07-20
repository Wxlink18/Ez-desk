#include "ezdesk/transport/network_impairment.hpp"

#include <algorithm>

namespace ezdesk::transport
{

DeterministicNetworkLink::DeterministicNetworkLink(const NetworkImpairmentConfig config) noexcept : config_(config) {}

TransportStatus DeterministicNetworkLink::submit(
    const RtpPacket& packet,
    const std::chrono::steady_clock::time_point now) noexcept
{
    if (packet.payload.empty() || config_.base_delay.count() < 0 || config_.jitter.count() < 0 ||
        config_.bandwidth_bits_per_second == 0 || config_.max_queue_packets == 0)
        return TransportStatus::invalid_argument;
    try
    {
        const auto sample = ++stats_.packets_submitted;
        if (config_.loss_every_nth != 0 && sample % config_.loss_every_nth == 0)
        {
            ++stats_.packets_dropped;
            return TransportStatus::ok;
        }
        if (queue_.size() >= config_.max_queue_packets)
        {
            ++stats_.packets_dropped;
            ++stats_.queue_overflow;
            return TransportStatus::ok;
        }

        const auto packet_bytes = static_cast<std::uint64_t>(packet.payload.size() + 12u);
        const auto transmission_us = std::max<std::uint64_t>(1u,
            (packet_bytes * 8u * 1'000'000u + config_.bandwidth_bits_per_second - 1u) /
                config_.bandwidth_bits_per_second);
        const auto transmit_start = has_transmit_time_ ? std::max(now, next_transmit_at_) : now;
        next_transmit_at_ = transmit_start + std::chrono::microseconds(transmission_us);
        has_transmit_time_ = true;

        // 三点周期抖动避免随机种子导致 CI 偶发失败；额外延迟确定性制造乱序。
        const auto jitter_phase = static_cast<std::int64_t>(sample % 3u) - 1;
        auto ready_at = next_transmit_at_ + config_.base_delay + config_.jitter * jitter_phase;
        if (config_.reorder_every_nth != 0 && sample % config_.reorder_every_nth == 0)
        {
            ready_at += config_.jitter * 3 + std::chrono::milliseconds(1);
            ++stats_.packets_reordered;
        }
        queue_.push_back(ScheduledPacket{packet, ready_at, ++order_});

        if (config_.duplicate_every_nth != 0 && sample % config_.duplicate_every_nth == 0 &&
            queue_.size() < config_.max_queue_packets)
        {
            queue_.push_back(ScheduledPacket{packet, ready_at + std::chrono::milliseconds(1), ++order_});
            ++stats_.packets_duplicated;
        }
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus DeterministicNetworkLink::poll(
    const std::chrono::steady_clock::time_point now,
    std::vector<RtpPacket>& ready) noexcept
{
    ready.clear();
    try
    {
        std::ranges::sort(queue_, {}, [](const ScheduledPacket& scheduled) {
            return std::pair{scheduled.ready_at, scheduled.order};
        });
        auto first_pending = queue_.begin();
        while (first_pending != queue_.end() && first_pending->ready_at <= now)
        {
            stats_.bytes_delivered += first_pending->packet.payload.size() + 12u;
            ready.push_back(std::move(first_pending->packet));
            ++stats_.packets_delivered;
            ++first_pending;
        }
        queue_.erase(queue_.begin(), first_pending);
        return ready.empty() ? TransportStatus::would_block : TransportStatus::ok;
    }
    catch (...)
    {
        ready.clear();
        return TransportStatus::internal_error;
    }
}

const NetworkImpairmentStats& DeterministicNetworkLink::stats() const noexcept { return stats_; }
std::size_t DeterministicNetworkLink::queued_packets() const noexcept { return queue_.size(); }

} // namespace ezdesk::transport
