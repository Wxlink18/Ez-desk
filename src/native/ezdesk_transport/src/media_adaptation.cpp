#include "ezdesk/transport/media_adaptation.hpp"

#include <algorithm>
#include <cstdint>

namespace ezdesk::transport
{
namespace
{

std::uint32_t scaled_even(const std::uint32_t value, const std::uint32_t numerator) noexcept
{
    const auto scaled = static_cast<std::uint64_t>(value) * numerator / 4u;
    return static_cast<std::uint32_t>(std::max<std::uint64_t>(2u, scaled & ~1ULL));
}

} // namespace

MediaAdaptationCoordinator::MediaAdaptationCoordinator(MediaAdaptationConfig config) noexcept : config_(config) {}

TransportStatus MediaAdaptationCoordinator::update(
    const AdaptiveDecision& network,
    const std::uint32_t source_width,
    const std::uint32_t source_height,
    const bool audio_enabled,
    MediaAdaptationDecision& decision) noexcept
{
    decision = {};
    if (source_width < 2 || source_height < 2 || network.target_bit_rate == 0 ||
        config_.normal_audio_bit_rate < config_.congested_audio_bit_rate ||
        config_.congested_audio_bit_rate < config_.severe_audio_bit_rate ||
        config_.severe_audio_bit_rate < 6'000 ||
        config_.half_resolution_threshold >= config_.three_quarter_threshold ||
        config_.stable_samples_before_resolution_upgrade == 0)
        return TransportStatus::invalid_argument;

    std::uint8_t requested_tier = 0;
    if (network.condition == NetworkCondition::severe ||
        network.target_bit_rate < config_.half_resolution_threshold) requested_tier = 2;
    else if (network.condition == NetworkCondition::congested ||
             network.target_bit_rate < config_.three_quarter_threshold) requested_tier = 1;

    const auto previous_tier = resolution_tier_;
    if (requested_tier > resolution_tier_)
    {
        resolution_tier_ = requested_tier;
        stable_samples_ = 0;
    }
    else if (requested_tier < resolution_tier_ && network.condition == NetworkCondition::stable)
    {
        if (++stable_samples_ >= config_.stable_samples_before_resolution_upgrade)
        {
            --resolution_tier_;
            stable_samples_ = 0;
        }
    }
    else stable_samples_ = 0;

    const auto audio_bit_rate = !audio_enabled ? 0u :
        (network.condition == NetworkCondition::severe ? config_.severe_audio_bit_rate :
         network.condition == NetworkCondition::congested ? config_.congested_audio_bit_rate :
         config_.normal_audio_bit_rate);
    const auto scale_numerator = resolution_tier_ == 0 ? 4u : resolution_tier_ == 1 ? 3u : 2u;
    const auto frame_rate = network.condition == NetworkCondition::severe ? 15u :
        network.condition == NetworkCondition::congested ? 30u : 60u;

    decision.video_bit_rate = network.target_bit_rate;
    decision.audio_bit_rate = audio_bit_rate;
    decision.encode_width = scaled_even(source_width, scale_numerator);
    decision.encode_height = scaled_even(source_height, scale_numerator);
    decision.maximum_frame_rate = frame_rate;
    decision.condition = network.condition;
    decision.update_video_bit_rate = previous_video_bit_rate_ != network.target_bit_rate;
    decision.update_audio_bit_rate = previous_audio_bit_rate_ != audio_bit_rate;
    decision.restart_video_encoder = previous_tier != resolution_tier_;
    decision.request_key_frame = network.request_key_frame || decision.restart_video_encoder;
    previous_video_bit_rate_ = network.target_bit_rate;
    previous_audio_bit_rate_ = audio_bit_rate;
    return TransportStatus::ok;
}

} // namespace ezdesk::transport
