#pragma once

#include "ezdesk/transport/transport_status.hpp"

#include <chrono>
#include <cstdint>

namespace ezdesk::transport
{

enum class NetworkCondition : std::uint8_t
{
    stable,
    recovering,
    congested,
    severe
};

struct NetworkQualitySample final
{
    double loss_ratio{};
    double rtt_ms{};
    double jitter_ms{};
    std::uint32_t nack_count{};
    bool pli_received{};
};

struct AdaptiveBitrateConfig final
{
    std::uint32_t minimum_bit_rate{500'000};
    std::uint32_t initial_bit_rate{8'000'000};
    std::uint32_t maximum_bit_rate{20'000'000};
    std::uint32_t additive_increase{250'000};
    double congestion_decrease{0.80};
    double severe_decrease{0.60};
    std::uint32_t healthy_samples_before_increase{3};
};

struct AdaptiveDecision final
{
    std::uint32_t target_bit_rate{};
    std::chrono::milliseconds retransmission_window{};
    NetworkCondition condition{NetworkCondition::stable};
    bool bit_rate_changed{};
    bool request_key_frame{};
};

// 面向编码器所有者线程的有界 AIMD 控制器。网络线程只提交采样，不直接操作 MFT。
class AdaptiveBitrateController final
{
public:
    explicit AdaptiveBitrateController(AdaptiveBitrateConfig config = {}) noexcept;

    [[nodiscard]] TransportStatus update(
        const NetworkQualitySample& sample,
        AdaptiveDecision& decision) noexcept;

    [[nodiscard]] std::uint32_t target_bit_rate() const noexcept;

private:
    AdaptiveBitrateConfig config_;
    std::uint32_t target_bit_rate_{};
    std::uint32_t healthy_samples_{};
};

} // namespace ezdesk::transport
