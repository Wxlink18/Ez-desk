#include "ezdesk/capture/display_selector.hpp"

#include <iostream>
#include <vector>

namespace
{

bool require(const bool condition, const char* message)
{
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

ezdesk::capture::DisplayInfo make_display(
    const std::uint32_t index,
    const std::uint64_t adapter,
    const std::uint32_t output,
    const std::int32_t left,
    const std::int32_t top,
    const std::int32_t right,
    const std::int32_t bottom)
{
    ezdesk::capture::DisplayInfo display;
    display.display_index = index;
    display.adapter_luid = adapter;
    display.output_index = output;
    display.desktop_left = left;
    display.desktop_top = top;
    display.desktop_right = right;
    display.desktop_bottom = bottom;
    display.width = static_cast<std::uint32_t>(right - left);
    display.height = static_cast<std::uint32_t>(bottom - top);
    display.attached_to_desktop = true;
    return display;
}

} // namespace

int main()
{
    using namespace ezdesk::capture;
    const auto left = make_display(1, 10, 0, -1920, 0, 0, 1080);
    const auto primary = make_display(0, 20, 1, 0, 0, 2560, 1440);
    std::vector<DisplayInfo> displays{primary, left};

    VirtualDesktopBounds bounds;
    if (!require(compute_virtual_desktop_bounds(displays, bounds) == CaptureStatus::ok,
                 "virtual desktop bounds failed") ||
        !require(bounds.left == -1920 && bounds.top == 0 && bounds.right == 2560 && bounds.bottom == 1440,
                 "virtual desktop bounds mismatch")) return 1;

    NormalizedDesktopPoint point;
    if (!require(map_display_point_to_virtual_desktop(left, bounds, 0, 0, point) == CaptureStatus::ok,
                 "left display origin mapping failed") ||
        !require(point.x == 0 && point.y == 0, "left display origin did not map to virtual origin") ||
        !require(map_display_point_to_virtual_desktop(primary, bounds, 65'535, 65'535, point) == CaptureStatus::ok,
                 "primary display end mapping failed") ||
        !require(point.x == 65'535 && point.y == 65'535, "primary display end did not map to virtual end")) return 1;

    DisplaySelector selector;
    if (!require(selector.refresh(displays) == CaptureStatus::ok, "display refresh failed") ||
        !require(selector.active() && selector.active()->display_index == 0, "default display selection mismatch") ||
        !require(selector.select(1) == CaptureStatus::ok, "display switch failed")) return 1;

    auto renumbered_left = left;
    renumbered_left.display_index = 7;
    auto renumbered_primary = primary;
    renumbered_primary.display_index = 8;
    if (!require(selector.refresh({renumbered_primary, renumbered_left}) == CaptureStatus::ok,
                 "hot-plug refresh failed") ||
        !require(selector.active() && selector.active()->adapter_luid == left.adapter_luid &&
                     selector.active()->output_index == left.output_index,
                 "stable display identity was not preserved") ||
        !require(selector.revision() == 3, "display topology revision mismatch")) return 1;

    std::cout << "Display selector tests passed: displays=2 bounds=-1920,0..2560,1440 hotplug=stable\n";
    return 0;
}
