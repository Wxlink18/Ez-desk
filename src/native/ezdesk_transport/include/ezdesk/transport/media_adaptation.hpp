#pragma once

#include "ezdesk/transport/adaptive_controller.hpp"

#include <cstdint>

namespace ezdesk::transport
{

struct MediaAdaptationConfig final
{
    std::uint32_t normal_audio_bit_rate{96'000};
    std::uint32_t congested_audio_bit_rate{64'000};
    std::uint32_t severe_audio_bit_rate{48'000};
    std::uint32_t three_quarter_threshold{4'000'000};
    std::uint32_t half_resolution_threshold{2'000'000};
    std::uint32_t stable_samples_before_resolution_upgrade{5};
};

struct MediaAdaptationDecision final
{
    std::uint32_t video_bit_rate{};
    std::uint32_t audio_bit_rate{};
    std::uint32_t encode_width{};
    std::uint32_t encode_height{};
    std::uint32_t maximum_frame_rate{};
    NetworkCondition condition{NetworkCondition::stable};
    bool update_video_bit_rate{};
    bool update_audio_bit_rate{};
    bool restart_video_encoder{};
    bool request_key_frame{};
};

// 把网络 AIMD 输出收敛为编码线程可执行的音频码率、帧率和分辨率决策。
// 分辨率降级立即生效，升级需要连续稳定样本，避免拥塞边缘来回重建硬件编码器。
class MediaAdaptationCoordinator final
{
public:
    explicit MediaAdaptationCoordinator(MediaAdaptationConfig config = {}) noexcept;

    [[nodiscard]] TransportStatus update(
        const AdaptiveDecision& network,
        std::uint32_t source_width,
        std::uint32_t source_height,
        bool audio_enabled,
        MediaAdaptationDecision& decision) noexcept;

private:
    MediaAdaptationConfig config_;
    std::uint8_t resolution_tier_{};
    std::uint32_t stable_samples_{};
    std::uint32_t previous_video_bit_rate_{};
    std::uint32_t previous_audio_bit_rate_{};
};

} // namespace ezdesk::transport
