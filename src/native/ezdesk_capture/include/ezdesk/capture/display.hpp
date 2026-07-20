#pragma once

#include "ezdesk/capture/capture_status.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ezdesk::capture
{

enum class DisplayRotation : std::uint32_t
{
    identity = 0,
    rotate90 = 1,
    rotate180 = 2,
    rotate270 = 3,
    unspecified = 4,
};

struct DisplayInfo final
{
    std::uint32_t display_index{};
    std::uint64_t adapter_luid{};
    std::uint32_t output_index{};
    std::string device_name;
    std::string adapter_name;
    std::int32_t desktop_left{};
    std::int32_t desktop_top{};
    std::int32_t desktop_right{};
    std::int32_t desktop_bottom{};
    std::uint32_t width{};
    std::uint32_t height{};
    DisplayRotation rotation{DisplayRotation::unspecified};
    bool attached_to_desktop{};
};

[[nodiscard]] CaptureStatus enumerate_displays(std::vector<DisplayInfo>& displays) noexcept;

} // namespace ezdesk::capture

