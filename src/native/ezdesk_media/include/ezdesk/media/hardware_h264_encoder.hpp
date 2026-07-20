#pragma once

#include "ezdesk/media/h264_codec.hpp"
#include "ezdesk/media/media_status.hpp"

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

struct ID3D11Texture2D;

namespace ezdesk::media
{

struct HardwareEncoderOptions final
{
    std::uint32_t event_timeout_ms{2'000};
};

class HardwareH264Encoder final
{
public:
    ~HardwareH264Encoder();

    HardwareH264Encoder(HardwareH264Encoder&& other) noexcept;
    HardwareH264Encoder& operator=(HardwareH264Encoder&& other) noexcept;

    HardwareH264Encoder(const HardwareH264Encoder&) = delete;
    HardwareH264Encoder& operator=(const HardwareH264Encoder&) = delete;

    [[nodiscard]] static MediaStatus create(
        ID3D11Texture2D* reference_nv12_texture,
        const H264CodecConfig& config,
        std::unique_ptr<HardwareH264Encoder>& encoder,
        const HardwareEncoderOptions& options = {}) noexcept;

    // 调用期间保持 Nv12Frame 租约，直到异步 MFT 产出对应访问单元，防止纹理池过早复用。
    [[nodiscard]] MediaStatus encode(
        const Nv12Frame& frame,
        std::vector<EncodedFrame>& output) noexcept;
    [[nodiscard]] MediaStatus drain(std::vector<EncodedFrame>& output) noexcept;

    [[nodiscard]] MediaStatus request_key_frame() noexcept;
    [[nodiscard]] MediaStatus update_bit_rate(std::uint32_t bit_rate) noexcept;

    [[nodiscard]] std::string_view backend_name() const noexcept;
    [[nodiscard]] bool zero_copy_input() const noexcept;

private:
    struct Impl;
    explicit HardwareH264Encoder(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::media
