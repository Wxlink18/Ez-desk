#include "ezdesk/transport/sender_feedback.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace ezdesk::transport
{

RtpSendHistory::RtpSendHistory(const SendHistoryConfig config) noexcept : config_(config) {}

TransportStatus RtpSendHistory::store(
    const RtpPacket& packet,
    const std::chrono::steady_clock::time_point sent_at) noexcept
{
    if (config_.max_packets == 0 || config_.max_age.count() <= 0 || config_.max_nack_batch == 0 ||
        packet.payload.empty())
        return TransportStatus::invalid_argument;
    try
    {
        expire(sent_at);
        // 同一序列号回绕或重复存储时移除旧顺序项，保证 deque 也受 max_packets 约束。
        std::erase_if(order_, [&](const OrderEntry& entry) { return entry.sequence == packet.sequence_number; });
        const auto generation = ++generation_;
        packets_[packet.sequence_number] = StoredPacket{packet, sent_at, generation};
        order_.push_back({packet.sequence_number, generation});
        while (packets_.size() > config_.max_packets && !order_.empty())
        {
            const auto oldest = order_.front();
            order_.pop_front();
            const auto found = packets_.find(oldest.sequence);
            if (found != packets_.end() && found->second.generation == oldest.generation)
            {
                packets_.erase(found);
                ++expired_count_;
            }
        }
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus RtpSendHistory::find_retransmissions(
    const std::span<const std::uint16_t> sequences,
    const std::chrono::steady_clock::time_point now,
    std::vector<RtpPacket>& packets,
    std::uint64_t& misses) noexcept
{
    packets.clear();
    misses = 0;
    if (sequences.empty() || sequences.size() > config_.max_nack_batch)
        return TransportStatus::invalid_argument;
    try
    {
        expire(now);
        packets.reserve(sequences.size());
        std::unordered_set<std::uint16_t> seen;
        for (const auto sequence : sequences)
        {
            if (!seen.insert(sequence).second) continue;
            const auto found = packets_.find(sequence);
            if (found == packets_.end()) ++misses;
            else packets.push_back(found->second.packet);
        }
        return TransportStatus::ok;
    }
    catch (...)
    {
        packets.clear();
        return TransportStatus::internal_error;
    }
}

std::size_t RtpSendHistory::size() const noexcept { return packets_.size(); }
std::uint64_t RtpSendHistory::expired_count() const noexcept { return expired_count_; }

TransportStatus RtpSendHistory::update_max_age(const std::chrono::milliseconds max_age) noexcept
{
    if (max_age.count() <= 0) return TransportStatus::invalid_argument;
    config_.max_age = max_age;
    return TransportStatus::ok;
}

std::chrono::milliseconds RtpSendHistory::max_age() const noexcept { return config_.max_age; }

void RtpSendHistory::expire(const std::chrono::steady_clock::time_point now) noexcept
{
    while (!order_.empty())
    {
        const auto oldest = order_.front();
        const auto found = packets_.find(oldest.sequence);
        if (found == packets_.end() || found->second.generation != oldest.generation)
        {
            order_.pop_front();
            continue;
        }
        if (now - found->second.sent_at <= config_.max_age) break;
        packets_.erase(found);
        order_.pop_front();
        ++expired_count_;
    }
}

SenderFeedbackController::SenderFeedbackController(
    const std::uint32_t media_ssrc,
    const SendHistoryConfig history_config,
    const std::chrono::milliseconds pli_min_interval) noexcept
    : media_ssrc_(media_ssrc), history_(history_config), pli_min_interval_(pli_min_interval)
{
}

TransportStatus SenderFeedbackController::remember(
    const RtpPacket& packet,
    const std::chrono::steady_clock::time_point sent_at) noexcept
{
    if (packet.ssrc != media_ssrc_) return TransportStatus::unsupported_packet;
    const auto status = history_.store(packet, sent_at);
    if (status == TransportStatus::ok) ++stats_.packets_cached;
    stats_.packets_expired = history_.expired_count();
    return status;
}

TransportStatus SenderFeedbackController::handle_nack(
    const RtcpNack& nack,
    const std::chrono::steady_clock::time_point now,
    std::vector<RtpPacket>& retransmissions) noexcept
{
    retransmissions.clear();
    if (nack.media_ssrc != media_ssrc_) return TransportStatus::unsupported_packet;
    ++stats_.nack_requests;
    std::uint64_t misses = 0;
    const auto status = history_.find_retransmissions(nack.lost_sequences, now, retransmissions, misses);
    if (status == TransportStatus::ok)
    {
        stats_.retransmissions += retransmissions.size();
        stats_.retransmission_misses += misses;
        stats_.packets_expired = history_.expired_count();
    }
    return status;
}

TransportStatus SenderFeedbackController::handle_pli(
    const RtcpPli& pli,
    const std::chrono::steady_clock::time_point now,
    bool& request_key_frame) noexcept
{
    request_key_frame = false;
    if (pli.media_ssrc != media_ssrc_) return TransportStatus::unsupported_packet;
    if (pli_min_interval_.count() < 0) return TransportStatus::invalid_argument;
    if (has_last_pli_ && now - last_pli_ < pli_min_interval_)
    {
        ++stats_.pli_suppressed;
        return TransportStatus::ok;
    }
    has_last_pli_ = true;
    last_pli_ = now;
    request_key_frame = true;
    ++stats_.pli_requests;
    return TransportStatus::ok;
}

const SenderFeedbackStats& SenderFeedbackController::stats() const noexcept { return stats_; }
std::size_t SenderFeedbackController::history_size() const noexcept { return history_.size(); }

TransportStatus SenderFeedbackController::update_network_timing(
    const std::chrono::milliseconds rtt,
    const std::chrono::milliseconds jitter) noexcept
{
    if (rtt.count() < 0 || jitter.count() < 0) return TransportStatus::invalid_argument;
    // 与自适应码率控制使用同一公式，避免历史缓存窗口和网络决策发生漂移。
    const auto requested = rtt * 2 + jitter * 4 + std::chrono::milliseconds(50);
    return history_.update_max_age(std::clamp(requested,
        std::chrono::milliseconds(250), std::chrono::milliseconds(2'000)));
}

std::chrono::milliseconds SenderFeedbackController::retransmission_window() const noexcept
{
    return history_.max_age();
}

} // namespace ezdesk::transport
