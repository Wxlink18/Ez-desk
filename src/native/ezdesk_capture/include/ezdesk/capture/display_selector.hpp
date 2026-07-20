#pragma once

#include "ezdesk/capture/capture_status.hpp"
#include "ezdesk/capture/display.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ezdesk::capture
{

struct DisplayKey final
{
    std::uint64_t adapter_luid{};
    std::uint32_t output_index{};
    bool operator==(const DisplayKey&) const noexcept = default;
};

struct VirtualDesktopBounds final
{
    std::int32_t left{};
    std::int32_t top{};
    std::int32_t right{};
    std::int32_t bottom{};
};

struct NormalizedDesktopPoint final
{
    std::uint16_t x{};
    std::uint16_t y{};
};

[[nodiscard]] CaptureStatus compute_virtual_desktop_bounds(
    std::span<const DisplayInfo> displays,
    VirtualDesktopBounds& bounds) noexcept;

[[nodiscard]] CaptureStatus map_display_point_to_virtual_desktop(
    const DisplayInfo& display,
    const VirtualDesktopBounds& desktop,
    std::uint16_t display_x,
    std::uint16_t display_y,
    NormalizedDesktopPoint& point) noexcept;

class DisplaySelector final
{
public:
    [[nodiscard]] CaptureStatus refresh(std::vector<DisplayInfo> displays) noexcept;
    [[nodiscard]] CaptureStatus select(std::uint32_t display_index) noexcept;
    [[nodiscard]] const DisplayInfo* active() const noexcept;
    [[nodiscard]] std::span<const DisplayInfo> displays() const noexcept;
    [[nodiscard]] std::uint64_t revision() const noexcept;

private:
    std::vector<DisplayInfo> displays_;
    std::optional<DisplayKey> active_key_;
    std::uint64_t revision_{};
};

} // namespace ezdesk::capture
