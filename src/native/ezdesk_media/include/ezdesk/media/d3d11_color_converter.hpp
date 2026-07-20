#pragma once

#include "ezdesk/media/media_status.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

struct ID3D11Texture2D;

namespace ezdesk::media
{

struct VideoFrameTiming final
{
    std::uint64_t sequence{};
    std::int64_t timestamp_100ns{};
    std::int64_t duration_100ns{};
};

class Nv12Frame final
{
public:
    Nv12Frame() noexcept;
    ~Nv12Frame();

    Nv12Frame(Nv12Frame&& other) noexcept;
    Nv12Frame& operator=(Nv12Frame&& other) noexcept;

    Nv12Frame(const Nv12Frame&) = delete;
    Nv12Frame& operator=(const Nv12Frame&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept;
    [[nodiscard]] ID3D11Texture2D* texture() const noexcept;
    [[nodiscard]] std::uint32_t width() const noexcept;
    [[nodiscard]] std::uint32_t height() const noexcept;
    [[nodiscard]] const VideoFrameTiming& timing() const noexcept;

private:
    struct Impl;
    explicit Nv12Frame(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;

    friend class D3D11ColorConverter;
};

class D3D11ColorConverter final
{
public:
    ~D3D11ColorConverter();

    D3D11ColorConverter(D3D11ColorConverter&& other) noexcept;
    D3D11ColorConverter& operator=(D3D11ColorConverter&& other) noexcept;

    D3D11ColorConverter(const D3D11ColorConverter&) = delete;
    D3D11ColorConverter& operator=(const D3D11ColorConverter&) = delete;

    [[nodiscard]] static MediaStatus create(
        ID3D11Texture2D* source_texture,
        std::unique_ptr<D3D11ColorConverter>& converter,
        std::size_t texture_pool_size = 3) noexcept;

    // 转换在创建线程执行；输出帧可移动到编码线程，析构时自动归还纹理槽位。
    [[nodiscard]] MediaStatus convert(
        ID3D11Texture2D* source_texture,
        const VideoFrameTiming& timing,
        Nv12Frame& destination) noexcept;

    [[nodiscard]] std::uint32_t width() const noexcept;
    [[nodiscard]] std::uint32_t height() const noexcept;
    [[nodiscard]] std::size_t pool_size() const noexcept;
    [[nodiscard]] std::size_t available_texture_count() const noexcept;

private:
    struct Impl;
    explicit D3D11ColorConverter(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::media
