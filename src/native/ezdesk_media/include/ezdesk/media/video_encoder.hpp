#pragma once

#include "ezdesk/media/h264_codec.hpp"
#include "ezdesk/media/hardware_h264_encoder.hpp"
#include "ezdesk/media/media_status.hpp"

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

struct ID3D11Texture2D;

namespace ezdesk::media
{

struct VideoEncoderOptions final
{
    bool prefer_hardware{true};
    bool allow_reference_fallback{true};
    HardwareEncoderOptions hardware{};
};

class VideoEncoder final
{
public:
    ~VideoEncoder();

    VideoEncoder(VideoEncoder&& other) noexcept;
    VideoEncoder& operator=(VideoEncoder&& other) noexcept;

    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;

    [[nodiscard]] static MediaStatus create(
        ID3D11Texture2D* reference_nv12_texture,
        const H264CodecConfig& config,
        std::unique_ptr<VideoEncoder>& encoder,
        const VideoEncoderOptions& options = {}) noexcept;

    [[nodiscard]] MediaStatus encode(
        const Nv12Frame& frame,
        std::vector<EncodedFrame>& output) noexcept;
    [[nodiscard]] MediaStatus drain(std::vector<EncodedFrame>& output) noexcept;

    // 网络线程只投递控制意图；实际调用仍必须位于编码器所有者线程。
    [[nodiscard]] MediaStatus request_key_frame() noexcept;
    [[nodiscard]] MediaStatus update_bit_rate(std::uint32_t bit_rate) noexcept;

    [[nodiscard]] std::string_view backend_name() const noexcept;
    [[nodiscard]] bool using_hardware() const noexcept;
    [[nodiscard]] bool zero_copy_input() const noexcept;
    [[nodiscard]] std::uint32_t fallback_count() const noexcept;
    [[nodiscard]] std::uint32_t bit_rate() const noexcept;
    [[nodiscard]] MediaStatus last_hardware_status() const noexcept;

private:
    struct Impl;
    explicit VideoEncoder(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::media
