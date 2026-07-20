#pragma once

#include "ezdesk/audio/audio_status.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ezdesk::audio
{

struct OpusAudioConfig final
{
    std::uint32_t sample_rate{48'000};
    std::uint8_t channels{2};
    std::uint16_t frame_samples{960};
    std::uint32_t bit_rate{96'000};
    std::uint8_t complexity{8};
    bool in_band_fec{true};
    std::uint8_t expected_packet_loss_percent{5};
};

struct EncodedAudioFrame final
{
    std::uint64_t sample_timestamp{};
    std::uint16_t samples_per_channel{};
    std::vector<std::uint8_t> payload;
};

class OpusAudioEncoder final
{
public:
    ~OpusAudioEncoder();
    OpusAudioEncoder(OpusAudioEncoder&&) noexcept;
    OpusAudioEncoder& operator=(OpusAudioEncoder&&) noexcept;
    OpusAudioEncoder(const OpusAudioEncoder&) = delete;
    OpusAudioEncoder& operator=(const OpusAudioEncoder&) = delete;

    [[nodiscard]] static AudioStatus create(
        const OpusAudioConfig& config,
        std::unique_ptr<OpusAudioEncoder>& encoder) noexcept;
    [[nodiscard]] AudioStatus encode(
        std::span<const float> interleaved_pcm,
        std::uint64_t sample_timestamp,
        EncodedAudioFrame& frame) noexcept;
    [[nodiscard]] AudioStatus set_bit_rate(std::uint32_t bit_rate) noexcept;

private:
    struct Impl;
    explicit OpusAudioEncoder(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

class OpusAudioDecoder final
{
public:
    ~OpusAudioDecoder();
    OpusAudioDecoder(OpusAudioDecoder&&) noexcept;
    OpusAudioDecoder& operator=(OpusAudioDecoder&&) noexcept;
    OpusAudioDecoder(const OpusAudioDecoder&) = delete;
    OpusAudioDecoder& operator=(const OpusAudioDecoder&) = delete;

    [[nodiscard]] static AudioStatus create(
        const OpusAudioConfig& config,
        std::unique_ptr<OpusAudioDecoder>& decoder) noexcept;
    [[nodiscard]] AudioStatus decode(
        const EncodedAudioFrame* frame,
        std::vector<float>& interleaved_pcm) noexcept;

private:
    struct Impl;
    explicit OpusAudioDecoder(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::audio
