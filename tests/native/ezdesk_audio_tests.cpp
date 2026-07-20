#include "ezdesk/audio/opus_codec.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

namespace
{

bool require(const bool condition, const char* message)
{
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

} // namespace

int main()
{
    using namespace ezdesk::audio;
    OpusAudioConfig config;
    std::unique_ptr<OpusAudioEncoder> encoder;
    std::unique_ptr<OpusAudioDecoder> decoder;
    if (!require(OpusAudioEncoder::create(config, encoder) == AudioStatus::ok, "Opus encoder create") ||
        !require(OpusAudioDecoder::create(config, decoder) == AudioStatus::ok, "Opus decoder create")) return 1;

    std::vector<float> pcm(static_cast<std::size_t>(config.frame_samples) * config.channels);
    std::uint64_t encoded_bytes = 0;
    double decoded_energy = 0.0;
    for (std::uint64_t frame_index = 0; frame_index < 50; ++frame_index)
    {
        for (std::uint16_t sample = 0; sample < config.frame_samples; ++sample)
        {
            const auto absolute_sample = frame_index * config.frame_samples + sample;
            const auto value = static_cast<float>(0.2 * std::sin(
                2.0 * std::numbers::pi * 440.0 * static_cast<double>(absolute_sample) / config.sample_rate));
            pcm[static_cast<std::size_t>(sample) * 2] = value;
            pcm[static_cast<std::size_t>(sample) * 2 + 1] = value;
        }
        EncodedAudioFrame encoded;
        if (!require(encoder->encode(pcm, frame_index * config.frame_samples, encoded) == AudioStatus::ok,
                     "Opus encode") ||
            !require(!encoded.payload.empty() && encoded.payload.size() <= 4'000, "Opus payload bound")) return 1;
        encoded_bytes += encoded.payload.size();
        std::vector<float> decoded;
        if (!require(decoder->decode(&encoded, decoded) == AudioStatus::ok, "Opus decode") ||
            !require(decoded.size() == pcm.size(), "Opus decoded sample count")) return 1;
        if (frame_index >= 5)
            for (const auto value : decoded) decoded_energy += static_cast<double>(value) * value;
    }
    if (!require(decoded_energy > 100.0, "Decoded audio energy is unexpectedly low") ||
        !require(encoder->set_bit_rate(64'000) == AudioStatus::ok, "Runtime Opus bitrate update")) return 1;

    std::vector<float> concealed;
    if (!require(decoder->decode(nullptr, concealed) == AudioStatus::ok, "Opus packet-loss concealment") ||
        !require(concealed.size() == pcm.size(), "PLC sample count")) return 1;
    pcm[0] = std::numeric_limits<float>::quiet_NaN();
    EncodedAudioFrame rejected;
    if (!require(encoder->encode(pcm, 0, rejected) == AudioStatus::invalid_argument,
                 "Non-finite PCM was accepted")) return 1;

    std::cout << "Opus audio tests passed: frames=50 encoded_bytes=" << encoded_bytes
              << " decoded_energy=" << decoded_energy << " plc_samples=" << concealed.size() << '\n';
    return 0;
}
