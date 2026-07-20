#pragma once

#include "ezdesk/media/d3d11_color_converter.hpp"
#include "ezdesk/media/media_status.hpp"

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace ezdesk::media
{

struct H264CodecConfig final
{
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t frame_rate_numerator{60};
    std::uint32_t frame_rate_denominator{1};
    std::uint32_t bit_rate{8'000'000};
};

struct EncodedFrame final
{
    std::vector<std::uint8_t> bytes;
    std::int64_t timestamp_100ns{};
    std::int64_t duration_100ns{};
    bool key_frame{};
};

class H264Encoder final
{
public:
    ~H264Encoder();

    H264Encoder(H264Encoder&& other) noexcept;
    H264Encoder& operator=(H264Encoder&& other) noexcept;

    H264Encoder(const H264Encoder&) = delete;
    H264Encoder& operator=(const H264Encoder&) = delete;

    [[nodiscard]] static MediaStatus create(
        ID3D11Texture2D* reference_nv12_texture,
        const H264CodecConfig& config,
        std::unique_ptr<H264Encoder>& encoder) noexcept;

    // 同步参考后端用于确定性验收；接口保持批量输出，以兼容后续异步硬件 MFT。
    [[nodiscard]] MediaStatus encode(
        const Nv12Frame& frame,
        std::vector<EncodedFrame>& output) noexcept;
    [[nodiscard]] MediaStatus drain(std::vector<EncodedFrame>& output) noexcept;

    // CODECAPI_AVEncVideoForceKeyFrame 只影响下一次 ProcessInput，成功后由 MFT 自动复位。
    [[nodiscard]] MediaStatus request_key_frame() noexcept;
    [[nodiscard]] MediaStatus update_bit_rate(std::uint32_t bit_rate) noexcept;

    [[nodiscard]] std::string_view backend_name() const noexcept;

private:
    struct Impl;
    explicit H264Encoder(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

class DecodedFrame final
{
public:
    DecodedFrame() noexcept;
    ~DecodedFrame();

    DecodedFrame(DecodedFrame&& other) noexcept;
    DecodedFrame& operator=(DecodedFrame&& other) noexcept;

    DecodedFrame(const DecodedFrame&) = delete;
    DecodedFrame& operator=(const DecodedFrame&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept;
    [[nodiscard]] ID3D11Texture2D* texture() const noexcept;
    [[nodiscard]] std::uint32_t subresource_index() const noexcept;
    [[nodiscard]] std::uint32_t width() const noexcept;
    [[nodiscard]] std::uint32_t height() const noexcept;
    [[nodiscard]] std::int64_t timestamp_100ns() const noexcept;
    [[nodiscard]] std::int64_t duration_100ns() const noexcept;

private:
    struct Impl;
    explicit DecodedFrame(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;

    friend class H264Decoder;
};

class H264Decoder final
{
public:
    ~H264Decoder();

    H264Decoder(H264Decoder&& other) noexcept;
    H264Decoder& operator=(H264Decoder&& other) noexcept;

    H264Decoder(const H264Decoder&) = delete;
    H264Decoder& operator=(const H264Decoder&) = delete;

    [[nodiscard]] static MediaStatus create(
        ID3D11Device* device,
        const H264CodecConfig& config,
        std::unique_ptr<H264Decoder>& decoder) noexcept;

    [[nodiscard]] MediaStatus decode(
        const EncodedFrame& frame,
        std::vector<DecodedFrame>& output) noexcept;
    [[nodiscard]] MediaStatus drain(std::vector<DecodedFrame>& output) noexcept;

    [[nodiscard]] std::string_view backend_name() const noexcept;
    [[nodiscard]] bool d3d11_accelerated() const noexcept;

private:
    struct Impl;
    explicit H264Decoder(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::media
