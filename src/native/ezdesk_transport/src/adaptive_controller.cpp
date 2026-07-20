#include "ezdesk/transport/adaptive_controller.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ezdesk::transport
{
namespace
{

bool valid_config(const AdaptiveBitrateConfig& config) noexcept
{
    return config.minimum_bit_rate > 0 &&
        config.minimum_bit_rate <= config.initial_bit_rate &&
        config.initial_bit_rate <= config.maximum_bit_rate &&
        config.additive_increase > 0 && config.congestion_decrease > 0.0 &&
        config.congestion_decrease < 1.0 && config.severe_decrease > 0.0 &&
        config.severe_decrease < config.congestion_decrease &&
        config.healthy_samples_before_increase > 0;
}

std::chrono::milliseconds retransmission_window(const NetworkQualitySample& sample) noexcept
{
    // 至少覆盖两次 RTT、四倍抖动和 50 ms 调度余量，同时限制交互延迟和缓存内存。
    const auto milliseconds = std::clamp(2.0 * sample.rtt_ms + 4.0 * sample.jitter_ms + 50.0, 250.0, 2'000.0);
    return std::chrono::milliseconds{static_cast<std::int64_t>(std::ceil(milliseconds))};
}

} // namespace

AdaptiveBitrateController::AdaptiveBitrateController(const AdaptiveBitrateConfig config) noexcept
    : config_(config), target_bit_rate_(config.initial_bit_rate)
{
}

TransportStatus AdaptiveBitrateController::update(
    const NetworkQualitySample& sample,
    AdaptiveDecision& decision) noexcept
{
    decision = {};
    if (!valid_config(config_) || !std::isfinite(sample.loss_ratio) || !std::isfinite(sample.rtt_ms) ||
        !std::isfinite(sample.jitter_ms) || sample.loss_ratio < 0.0 || sample.loss_ratio > 1.0 ||
        sample.rtt_ms < 0.0 || sample.jitter_ms < 0.0)
        return TransportStatus::invalid_argument;

    const auto previous = target_bit_rate_;
    const bool severe = sample.pli_received || sample.loss_ratio >= 0.12 || sample.rtt_ms >= 500.0;
    const bool congested = sample.loss_ratio >= 0.03 || sample.rtt_ms >= 250.0 ||
        sample.jitter_ms >= 60.0 || sample.nack_count >= 8;
    const bool healthy = sample.loss_ratio <= 0.01 && sample.rtt_ms <= 150.0 &&
        sample.jitter_ms <= 30.0 && sample.nack_count <= 2;

    if (severe)
    {
        target_bit_rate_ = std::max(config_.minimum_bit_rate,
            static_cast<std::uint32_t>(static_cast<double>(target_bit_rate_) * config_.severe_decrease));
        healthy_samples_ = 0;
        decision.condition = NetworkCondition::severe;
    }
    else if (congested)
    {
        target_bit_rate_ = std::max(config_.minimum_bit_rate,
            static_cast<std::uint32_t>(static_cast<double>(target_bit_rate_) * config_.congestion_decrease));
        healthy_samples_ = 0;
        decision.condition = NetworkCondition::congested;
    }
    else if (healthy)
    {
        ++healthy_samples_;
        decision.condition = NetworkCondition::recovering;
        if (healthy_samples_ >= config_.healthy_samples_before_increase)
        {
            const auto increase = std::max(config_.additive_increase, target_bit_rate_ / 20u);
            const auto candidate = static_cast<std::uint64_t>(target_bit_rate_) + increase;
            target_bit_rate_ = static_cast<std::uint32_t>(std::min<std::uint64_t>(candidate, config_.maximum_bit_rate));
            healthy_samples_ = 0;
        }
    }
    else
    {
        healthy_samples_ = 0;
        decision.condition = NetworkCondition::stable;
    }

    decision.target_bit_rate = target_bit_rate_;
    decision.retransmission_window = retransmission_window(sample);
    decision.bit_rate_changed = previous != target_bit_rate_;
    decision.request_key_frame = sample.pli_received;
    return TransportStatus::ok;
}

std::uint32_t AdaptiveBitrateController::target_bit_rate() const noexcept { return target_bit_rate_; }

} // namespace ezdesk::transport
