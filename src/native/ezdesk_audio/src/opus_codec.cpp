#include "ezdesk/audio/opus_codec.hpp"

#include <opus.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ezdesk::audio
{
namespace
{

bool valid_config(const OpusAudioConfig& config) noexcept
{
    const bool valid_rate = config.sample_rate == 8'000 || config.sample_rate == 12'000 ||
        config.sample_rate == 16'000 || config.sample_rate == 24'000 || config.sample_rate == 48'000;
    const bool valid_frame = config.frame_samples == config.sample_rate / 400 ||
        config.frame_samples == config.sample_rate / 200 || config.frame_samples == config.sample_rate / 100 ||
        config.frame_samples == config.sample_rate / 50 || config.frame_samples == config.sample_rate / 25 ||
        config.frame_samples == config.sample_rate * 3 / 50;
    return valid_rate && (config.channels == 1 || config.channels == 2) && valid_frame &&
        config.bit_rate >= 6'000 && config.bit_rate <= 510'000 && config.complexity <= 10 &&
        config.expected_packet_loss_percent <= 100;
}

} // namespace

struct OpusAudioEncoder::Impl final
{
    OpusAudioConfig config;
    OpusEncoder* encoder{};
    ~Impl() { if (encoder) opus_encoder_destroy(encoder); }
};

OpusAudioEncoder::OpusAudioEncoder(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
OpusAudioEncoder::~OpusAudioEncoder() = default;
OpusAudioEncoder::OpusAudioEncoder(OpusAudioEncoder&&) noexcept = default;
OpusAudioEncoder& OpusAudioEncoder::operator=(OpusAudioEncoder&&) noexcept = default;

AudioStatus OpusAudioEncoder::create(
    const OpusAudioConfig& config,
    std::unique_ptr<OpusAudioEncoder>& encoder) noexcept
{
    encoder.reset();
    if (!valid_config(config)) return AudioStatus::invalid_argument;
    auto impl = std::make_unique<Impl>();
    impl->config = config;
    int error = OPUS_OK;
    impl->encoder = opus_encoder_create(
        static_cast<opus_int32>(config.sample_rate), config.channels, OPUS_APPLICATION_AUDIO, &error);
    if (!impl->encoder || error != OPUS_OK) return AudioStatus::codec_failure;
    if (opus_encoder_ctl(impl->encoder, OPUS_SET_BITRATE(static_cast<opus_int32>(config.bit_rate))) != OPUS_OK ||
        opus_encoder_ctl(impl->encoder, OPUS_SET_COMPLEXITY(config.complexity)) != OPUS_OK ||
        opus_encoder_ctl(impl->encoder, OPUS_SET_INBAND_FEC(config.in_band_fec ? 1 : 0)) != OPUS_OK ||
        opus_encoder_ctl(impl->encoder, OPUS_SET_PACKET_LOSS_PERC(config.expected_packet_loss_percent)) != OPUS_OK)
        return AudioStatus::codec_failure;
    encoder.reset(new OpusAudioEncoder(std::move(impl)));
    return AudioStatus::ok;
}

AudioStatus OpusAudioEncoder::encode(
    const std::span<const float> interleaved_pcm,
    const std::uint64_t sample_timestamp,
    EncodedAudioFrame& frame) noexcept
{
    frame = {};
    if (!impl_ || interleaved_pcm.size() !=
            static_cast<std::size_t>(impl_->config.frame_samples) * impl_->config.channels)
        return AudioStatus::invalid_argument;
    if (!std::all_of(interleaved_pcm.begin(), interleaved_pcm.end(), [](const float sample) {
            return std::isfinite(sample);
        })) return AudioStatus::invalid_argument;

    std::vector<std::uint8_t> payload(4'000);
    const auto encoded = opus_encode_float(
        impl_->encoder,
        interleaved_pcm.data(),
        impl_->config.frame_samples,
        payload.data(),
        static_cast<opus_int32>(payload.size()));
    if (encoded < 0) return AudioStatus::codec_failure;
    payload.resize(static_cast<std::size_t>(encoded));
    frame = {sample_timestamp, impl_->config.frame_samples, std::move(payload)};
    return AudioStatus::ok;
}

AudioStatus OpusAudioEncoder::set_bit_rate(const std::uint32_t bit_rate) noexcept
{
    if (!impl_ || bit_rate < 6'000 || bit_rate > 510'000) return AudioStatus::invalid_argument;
    if (opus_encoder_ctl(impl_->encoder, OPUS_SET_BITRATE(static_cast<opus_int32>(bit_rate))) != OPUS_OK)
        return AudioStatus::codec_failure;
    impl_->config.bit_rate = bit_rate;
    return AudioStatus::ok;
}

struct OpusAudioDecoder::Impl final
{
    OpusAudioConfig config;
    OpusDecoder* decoder{};
    ~Impl() { if (decoder) opus_decoder_destroy(decoder); }
};

OpusAudioDecoder::OpusAudioDecoder(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
OpusAudioDecoder::~OpusAudioDecoder() = default;
OpusAudioDecoder::OpusAudioDecoder(OpusAudioDecoder&&) noexcept = default;
OpusAudioDecoder& OpusAudioDecoder::operator=(OpusAudioDecoder&&) noexcept = default;

AudioStatus OpusAudioDecoder::create(
    const OpusAudioConfig& config,
    std::unique_ptr<OpusAudioDecoder>& decoder) noexcept
{
    decoder.reset();
    if (!valid_config(config)) return AudioStatus::invalid_argument;
    auto impl = std::make_unique<Impl>();
    impl->config = config;
    int error = OPUS_OK;
    impl->decoder = opus_decoder_create(static_cast<opus_int32>(config.sample_rate), config.channels, &error);
    if (!impl->decoder || error != OPUS_OK) return AudioStatus::codec_failure;
    decoder.reset(new OpusAudioDecoder(std::move(impl)));
    return AudioStatus::ok;
}

AudioStatus OpusAudioDecoder::decode(
    const EncodedAudioFrame* frame,
    std::vector<float>& interleaved_pcm) noexcept
{
    interleaved_pcm.clear();
    if (!impl_ || (frame && (frame->payload.empty() ||
            frame->samples_per_channel != impl_->config.frame_samples))) return AudioStatus::invalid_argument;
    interleaved_pcm.resize(static_cast<std::size_t>(impl_->config.frame_samples) * impl_->config.channels);
    const auto decoded = opus_decode_float(
        impl_->decoder,
        frame ? frame->payload.data() : nullptr,
        frame ? static_cast<opus_int32>(frame->payload.size()) : 0,
        interleaved_pcm.data(),
        impl_->config.frame_samples,
        0);
    if (decoded < 0)
    {
        interleaved_pcm.clear();
        return AudioStatus::codec_failure;
    }
    interleaved_pcm.resize(static_cast<std::size_t>(decoded) * impl_->config.channels);
    return AudioStatus::ok;
}

} // namespace ezdesk::audio
