#pragma once

#include "ezdesk/media/h264_codec.hpp"
#include "ezdesk/media/media_status.hpp"

#include <cstdint>
#include <memory>

struct ID3D11Device;

namespace ezdesk::media
{

class D3D11VideoRenderer final
{
public:
    ~D3D11VideoRenderer();

    D3D11VideoRenderer(D3D11VideoRenderer&& other) noexcept;
    D3D11VideoRenderer& operator=(D3D11VideoRenderer&& other) noexcept;

    D3D11VideoRenderer(const D3D11VideoRenderer&) = delete;
    D3D11VideoRenderer& operator=(const D3D11VideoRenderer&) = delete;

    [[nodiscard]] static MediaStatus create(
        ID3D11Device* device,
        void* window_handle,
        std::uint32_t width,
        std::uint32_t height,
        std::unique_ptr<D3D11VideoRenderer>& renderer) noexcept;

    [[nodiscard]] MediaStatus render(const DecodedFrame& frame) noexcept;
    [[nodiscard]] MediaStatus resize(std::uint32_t width, std::uint32_t height) noexcept;

    [[nodiscard]] std::uint32_t width() const noexcept;
    [[nodiscard]] std::uint32_t height() const noexcept;
    [[nodiscard]] std::uint64_t rendered_frame_count() const noexcept;

private:
    struct Impl;
    explicit D3D11VideoRenderer(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::media
