#include "ezdesk/media/video_encoder.hpp"

#include <Windows.h>

#include <memory>
#include <utility>

namespace ezdesk::media
{

struct VideoEncoder::Impl final
{
    std::unique_ptr<HardwareH264Encoder> hardware_encoder;
    std::unique_ptr<H264Encoder> reference_encoder;
    H264CodecConfig config;
    VideoEncoderOptions options;
    MediaStatus last_hardware_status{MediaStatus::codec_not_found};
    std::uint32_t fallback_count{};
    DWORD owner_thread_id{};
    bool key_frame_pending{};
};

VideoEncoder::VideoEncoder(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

VideoEncoder::~VideoEncoder() = default;
VideoEncoder::VideoEncoder(VideoEncoder&& other) noexcept = default;
VideoEncoder& VideoEncoder::operator=(VideoEncoder&& other) noexcept = default;

MediaStatus VideoEncoder::create(
    ID3D11Texture2D* const reference_nv12_texture,
    const H264CodecConfig& config,
    std::unique_ptr<VideoEncoder>& encoder,
    const VideoEncoderOptions& options) noexcept
{
    encoder.reset();
    if (reference_nv12_texture == nullptr)
    {
        return MediaStatus::invalid_argument;
    }

    try
    {
        auto impl = std::make_unique<Impl>();
        impl->config = config;
        impl->options = options;
        impl->owner_thread_id = GetCurrentThreadId();

        if (options.prefer_hardware)
        {
            impl->last_hardware_status = HardwareH264Encoder::create(
                reference_nv12_texture,
                config,
                impl->hardware_encoder,
                options.hardware);
            if (succeeded(impl->last_hardware_status) && impl->hardware_encoder)
            {
                encoder = std::unique_ptr<VideoEncoder>(new VideoEncoder(std::move(impl)));
                return MediaStatus::ok;
            }
        }

        if (!options.allow_reference_fallback)
        {
            return impl->last_hardware_status;
        }

        const auto fallback_status = H264Encoder::create(
            reference_nv12_texture,
            config,
            impl->reference_encoder);
        if (!succeeded(fallback_status) || !impl->reference_encoder)
        {
            return fallback_status;
        }

        if (options.prefer_hardware)
        {
            ++impl->fallback_count;
        }
        encoder = std::unique_ptr<VideoEncoder>(new VideoEncoder(std::move(impl)));
        return MediaStatus::ok;
    }
    catch (...)
    {
        encoder.reset();
        return MediaStatus::internal_error;
    }
}

MediaStatus VideoEncoder::encode(const Nv12Frame& frame, std::vector<EncodedFrame>& output) noexcept
{
    output.clear();
    if (!impl_ || impl_->owner_thread_id != GetCurrentThreadId())
    {
        return MediaStatus::invalid_state;
    }

    if (impl_->hardware_encoder)
    {
        const auto hardware_status = impl_->hardware_encoder->encode(frame, output);
        if (succeeded(hardware_status))
        {
            impl_->key_frame_pending = false;
            return MediaStatus::ok;
        }

        impl_->last_hardware_status = hardware_status;
        if (!impl_->options.allow_reference_fallback || hardware_status == MediaStatus::invalid_argument ||
            hardware_status == MediaStatus::format_not_supported || hardware_status == MediaStatus::invalid_state)
        {
            return hardware_status;
        }

        // 当前帧租约仍有效，可以在销毁故障硬件 MFT 后用参考后端重新提交同一帧。
        impl_->hardware_encoder.reset();
        const auto fallback_status = H264Encoder::create(
            frame.texture(),
            impl_->config,
            impl_->reference_encoder);
        if (!succeeded(fallback_status) || !impl_->reference_encoder)
        {
            return fallback_status;
        }
        ++impl_->fallback_count;
        if (impl_->key_frame_pending)
        {
            const auto key_frame_status = impl_->reference_encoder->request_key_frame();
            if (!succeeded(key_frame_status)) return key_frame_status;
        }
    }

    if (!impl_->reference_encoder) return MediaStatus::invalid_state;
    const auto status = impl_->reference_encoder->encode(frame, output);
    if (succeeded(status)) impl_->key_frame_pending = false;
    return status;
}

MediaStatus VideoEncoder::drain(std::vector<EncodedFrame>& output) noexcept
{
    output.clear();
    if (!impl_ || impl_->owner_thread_id != GetCurrentThreadId())
    {
        return MediaStatus::invalid_state;
    }
    if (impl_->hardware_encoder)
    {
        return impl_->hardware_encoder->drain(output);
    }
    return impl_->reference_encoder ? impl_->reference_encoder->drain(output)
                                    : MediaStatus::invalid_state;
}

MediaStatus VideoEncoder::request_key_frame() noexcept
{
    if (!impl_ || impl_->owner_thread_id != GetCurrentThreadId()) return MediaStatus::invalid_state;
    const auto status = impl_->hardware_encoder ? impl_->hardware_encoder->request_key_frame()
                                                : (impl_->reference_encoder
                                                       ? impl_->reference_encoder->request_key_frame()
                                                       : MediaStatus::invalid_state);
    if (succeeded(status)) impl_->key_frame_pending = true;
    return status;
}

MediaStatus VideoEncoder::update_bit_rate(const std::uint32_t bit_rate) noexcept
{
    if (!impl_ || impl_->owner_thread_id != GetCurrentThreadId()) return MediaStatus::invalid_state;
    if (bit_rate == 0) return MediaStatus::invalid_argument;
    const auto status = impl_->hardware_encoder ? impl_->hardware_encoder->update_bit_rate(bit_rate)
                                                : (impl_->reference_encoder
                                                       ? impl_->reference_encoder->update_bit_rate(bit_rate)
                                                       : MediaStatus::invalid_state);
    if (succeeded(status)) impl_->config.bit_rate = bit_rate;
    return status;
}

std::string_view VideoEncoder::backend_name() const noexcept
{
    if (!impl_)
    {
        return {};
    }
    if (impl_->hardware_encoder)
    {
        return impl_->hardware_encoder->backend_name();
    }
    return impl_->reference_encoder ? impl_->reference_encoder->backend_name() : std::string_view{};
}

bool VideoEncoder::using_hardware() const noexcept
{
    return impl_ && impl_->hardware_encoder != nullptr;
}

bool VideoEncoder::zero_copy_input() const noexcept
{
    return impl_ && impl_->hardware_encoder && impl_->hardware_encoder->zero_copy_input();
}

std::uint32_t VideoEncoder::fallback_count() const noexcept
{
    return impl_ ? impl_->fallback_count : 0;
}

std::uint32_t VideoEncoder::bit_rate() const noexcept
{
    return impl_ ? impl_->config.bit_rate : 0;
}

MediaStatus VideoEncoder::last_hardware_status() const noexcept
{
    return impl_ ? impl_->last_hardware_status : MediaStatus::invalid_state;
}

} // namespace ezdesk::media
