#pragma once

#include <array>
#include <cstdint>

namespace ezdesk::input
{

using SessionId = std::array<std::uint8_t, 16>;

enum class InputEventType : std::uint8_t
{
    mouse_move = 1,
    mouse_button = 2,
    mouse_wheel = 3,
    key = 4
};

enum class MouseButton : std::int32_t
{
    left = 1,
    right = 2,
    middle = 3
};

struct InputEvent final
{
    SessionId session_id{};
    std::uint64_t sequence{};
    std::uint64_t expires_at_unix_ms{};
    InputEventType type{InputEventType::mouse_move};
    bool pressed{};
    bool extended_key{};
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t data{};
    std::uint16_t virtual_key{};
};

} // namespace ezdesk::input
