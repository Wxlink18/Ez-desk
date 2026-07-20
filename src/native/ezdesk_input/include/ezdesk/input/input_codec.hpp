#pragma once

#include "ezdesk/input/input_event.hpp"
#include "ezdesk/input/input_status.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ezdesk::input
{

inline constexpr std::uint8_t input_protocol_version = 1;
inline constexpr std::size_t input_event_wire_size = 56;

[[nodiscard]] InputStatus serialize_input_event(
    const InputEvent& event,
    std::vector<std::uint8_t>& wire) noexcept;
[[nodiscard]] InputStatus parse_input_event(
    std::span<const std::uint8_t> wire,
    InputEvent& event) noexcept;
[[nodiscard]] InputStatus validate_input_event(const InputEvent& event) noexcept;

} // namespace ezdesk::input
