#pragma once

#include "ezdesk/capture/capture_status.hpp"
#include "ezdesk/capture/display.hpp"

#include <cstdint>
#include <memory>

struct ID3D11Texture2D;

namespace ezdesk::capture
{

struct FrameMetadata final
{
    std::uint64_t sequence{};
    std::int64_t acquired_qpc{};
    std::int64_t present_qpc{};
    std::int64_t mouse_update_qpc{};
    std::int64_t qpc_frequency{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint32_t accumulated_frames{};
    std::uint32_t dirty_rect_count{};
    std::uint32_t move_rect_count{};
    std::uint32_t pointer_shape_bytes{};
    std::int32_t pointer_x{};
    std::int32_t pointer_y{};
    bool pointer_visible{};
};

class CapturedFrame final
{
public:
    CapturedFrame() noexcept;
    ~CapturedFrame();

    CapturedFrame(CapturedFrame&& other) noexcept;
    CapturedFrame& operator=(CapturedFrame&& other) noexcept;

    CapturedFrame(const CapturedFrame&) = delete;
    CapturedFrame& operator=(const CapturedFrame&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept;
    [[nodiscard]] ID3D11Texture2D* texture() const noexcept;
    [[nodiscard]] const FrameMetadata& metadata() const noexcept;

private:
    struct Impl;
    explicit CapturedFrame(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;

    friend class DesktopDuplicationCapture;
};

class DesktopDuplicationCapture final
{
public:
    ~DesktopDuplicationCapture();

    DesktopDuplicationCapture(DesktopDuplicationCapture&& other) noexcept;
    DesktopDuplicationCapture& operator=(DesktopDuplicationCapture&& other) noexcept;

    DesktopDuplicationCapture(const DesktopDuplicationCapture&) = delete;
    DesktopDuplicationCapture& operator=(const DesktopDuplicationCapture&) = delete;

    [[nodiscard]] static CaptureStatus create(
        std::uint32_t display_index,
        std::unique_ptr<DesktopDuplicationCapture>& capture) noexcept;

    // 同一采集对象只允许一个未释放帧，且所有调用必须来自同一采集线程。
    [[nodiscard]] CaptureStatus acquire_next_frame(
        std::uint32_t timeout_ms,
        CapturedFrame& frame) noexcept;

    [[nodiscard]] const DisplayInfo& display() const noexcept;

private:
    struct Impl;
    explicit DesktopDuplicationCapture(std::unique_ptr<Impl> impl) noexcept;

    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::capture

