#include "ezdesk/capture/display_selector.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <utility>

namespace ezdesk::capture
{

CaptureStatus compute_virtual_desktop_bounds(
    const std::span<const DisplayInfo> displays,
    VirtualDesktopBounds& bounds) noexcept
{
    bounds = {};
    auto attached = displays | std::views::filter([](const DisplayInfo& value) {
        return value.attached_to_desktop && value.desktop_right > value.desktop_left &&
            value.desktop_bottom > value.desktop_top;
    });
    auto iterator = attached.begin();
    if (iterator == attached.end()) return CaptureStatus::not_found;
    bounds = {iterator->desktop_left, iterator->desktop_top, iterator->desktop_right, iterator->desktop_bottom};
    for (++iterator; iterator != attached.end(); ++iterator)
    {
        bounds.left = std::min(bounds.left, iterator->desktop_left);
        bounds.top = std::min(bounds.top, iterator->desktop_top);
        bounds.right = std::max(bounds.right, iterator->desktop_right);
        bounds.bottom = std::max(bounds.bottom, iterator->desktop_bottom);
    }
    return CaptureStatus::ok;
}

CaptureStatus map_display_point_to_virtual_desktop(
    const DisplayInfo& display,
    const VirtualDesktopBounds& desktop,
    const std::uint16_t display_x,
    const std::uint16_t display_y,
    NormalizedDesktopPoint& point) noexcept
{
    point = {};
    const auto display_width = static_cast<std::int64_t>(display.desktop_right) - display.desktop_left;
    const auto display_height = static_cast<std::int64_t>(display.desktop_bottom) - display.desktop_top;
    const auto desktop_width = static_cast<std::int64_t>(desktop.right) - desktop.left;
    const auto desktop_height = static_cast<std::int64_t>(desktop.bottom) - desktop.top;
    if (!display.attached_to_desktop || display_width <= 0 || display_height <= 0 ||
        desktop_width <= 0 || desktop_height <= 0 || display.desktop_left < desktop.left ||
        display.desktop_top < desktop.top || display.desktop_right > desktop.right ||
        display.desktop_bottom > desktop.bottom) return CaptureStatus::invalid_argument;

    constexpr double normalized_max = 65'535.0;
    const auto global_x = static_cast<double>(display.desktop_left) +
        static_cast<double>(display_width - 1) * display_x / normalized_max;
    const auto global_y = static_cast<double>(display.desktop_top) +
        static_cast<double>(display_height - 1) * display_y / normalized_max;
    const auto normalized_x = (global_x - desktop.left) * normalized_max /
        static_cast<double>(std::max<std::int64_t>(desktop_width - 1, 1));
    const auto normalized_y = (global_y - desktop.top) * normalized_max /
        static_cast<double>(std::max<std::int64_t>(desktop_height - 1, 1));
    point.x = static_cast<std::uint16_t>(std::clamp(std::llround(normalized_x), 0LL, 65'535LL));
    point.y = static_cast<std::uint16_t>(std::clamp(std::llround(normalized_y), 0LL, 65'535LL));
    return CaptureStatus::ok;
}

CaptureStatus DisplaySelector::refresh(std::vector<DisplayInfo> displays) noexcept
{
    displays.erase(std::remove_if(displays.begin(), displays.end(), [](const DisplayInfo& display) {
        return !display.attached_to_desktop || display.width == 0 || display.height == 0;
    }), displays.end());
    if (displays.empty()) return CaptureStatus::not_found;
    std::sort(displays.begin(), displays.end(), [](const DisplayInfo& left, const DisplayInfo& right) {
        return left.display_index < right.display_index;
    });

    const auto previous = active_key_;
    displays_ = std::move(displays);
    if (previous)
    {
        const auto found = std::find_if(displays_.begin(), displays_.end(), [&](const DisplayInfo& display) {
            return DisplayKey{display.adapter_luid, display.output_index} == *previous;
        });
        active_key_ = found == displays_.end() ?
            std::optional<DisplayKey>{DisplayKey{displays_.front().adapter_luid, displays_.front().output_index}} :
            previous;
    }
    else active_key_ = DisplayKey{displays_.front().adapter_luid, displays_.front().output_index};
    ++revision_;
    return CaptureStatus::ok;
}

CaptureStatus DisplaySelector::select(const std::uint32_t display_index) noexcept
{
    const auto found = std::find_if(displays_.begin(), displays_.end(), [&](const DisplayInfo& display) {
        return display.display_index == display_index;
    });
    if (found == displays_.end()) return CaptureStatus::not_found;
    active_key_ = DisplayKey{found->adapter_luid, found->output_index};
    ++revision_;
    return CaptureStatus::ok;
}

const DisplayInfo* DisplaySelector::active() const noexcept
{
    if (!active_key_) return nullptr;
    const auto found = std::find_if(displays_.begin(), displays_.end(), [&](const DisplayInfo& display) {
        return DisplayKey{display.adapter_luid, display.output_index} == *active_key_;
    });
    return found == displays_.end() ? nullptr : &*found;
}

std::span<const DisplayInfo> DisplaySelector::displays() const noexcept { return displays_; }
std::uint64_t DisplaySelector::revision() const noexcept { return revision_; }

} // namespace ezdesk::capture
