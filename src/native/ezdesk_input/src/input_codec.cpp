#include "ezdesk/input/input_codec.hpp"

#include <algorithm>

namespace ezdesk::input
{
namespace
{

constexpr std::array<std::uint8_t, 4> magic{'E', 'Z', 'I', 'N'};
constexpr std::uint16_t pressed_flag = 1u;
constexpr std::uint16_t extended_flag = 2u;

void write_u16(std::uint8_t* output, const std::uint16_t value) noexcept
{
    output[0] = static_cast<std::uint8_t>(value >> 8u);
    output[1] = static_cast<std::uint8_t>(value);
}

void write_u32(std::uint8_t* output, const std::uint32_t value) noexcept
{
    for (std::size_t index = 0; index < 4; ++index)
        output[index] = static_cast<std::uint8_t>(value >> ((3u - index) * 8u));
}

void write_u64(std::uint8_t* output, const std::uint64_t value) noexcept
{
    for (std::size_t index = 0; index < 8; ++index)
        output[index] = static_cast<std::uint8_t>(value >> ((7u - index) * 8u));
}

std::uint16_t read_u16(const std::uint8_t* input) noexcept
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(input[0]) << 8u) | input[1]);
}

std::uint32_t read_u32(const std::uint8_t* input) noexcept
{
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < 4; ++index) value = (value << 8u) | input[index];
    return value;
}

std::uint64_t read_u64(const std::uint8_t* input) noexcept
{
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < 8; ++index) value = (value << 8u) | input[index];
    return value;
}

} // namespace

InputStatus validate_input_event(const InputEvent& event) noexcept
{
    if (event.sequence == 0 || event.expires_at_unix_ms == 0 ||
        std::ranges::all_of(event.session_id, [](const std::uint8_t value) { return value == 0; }))
        return InputStatus::invalid_argument;
    switch (event.type)
    {
    case InputEventType::mouse_move:
        return event.x >= 0 && event.x <= 65'535 && event.y >= 0 && event.y <= 65'535
            ? InputStatus::ok : InputStatus::invalid_argument;
    case InputEventType::mouse_button:
        return event.data >= static_cast<std::int32_t>(MouseButton::left) &&
            event.data <= static_cast<std::int32_t>(MouseButton::middle)
            ? InputStatus::ok : InputStatus::invalid_argument;
    case InputEventType::mouse_wheel:
        return event.data != 0 && event.data >= -12'000 && event.data <= 12'000
            ? InputStatus::ok : InputStatus::invalid_argument;
    case InputEventType::key:
        return event.virtual_key > 0 && event.virtual_key < 255
            ? InputStatus::ok : InputStatus::invalid_argument;
    default:
        return InputStatus::invalid_argument;
    }
}

InputStatus serialize_input_event(const InputEvent& event, std::vector<std::uint8_t>& wire) noexcept
{
    const auto status = validate_input_event(event);
    if (!succeeded(status)) return status;
    try
    {
        wire.assign(input_event_wire_size, 0);
        std::ranges::copy(magic, wire.begin());
        wire[4] = input_protocol_version;
        wire[5] = static_cast<std::uint8_t>(event.type);
        const auto flags = static_cast<std::uint16_t>((event.pressed ? pressed_flag : 0u) |
            (event.extended_key ? extended_flag : 0u));
        write_u16(wire.data() + 6u, flags);
        std::ranges::copy(event.session_id, wire.begin() + 8);
        write_u64(wire.data() + 24u, event.sequence);
        write_u64(wire.data() + 32u, event.expires_at_unix_ms);
        write_u32(wire.data() + 40u, static_cast<std::uint32_t>(event.x));
        write_u32(wire.data() + 44u, static_cast<std::uint32_t>(event.y));
        write_u32(wire.data() + 48u, static_cast<std::uint32_t>(event.data));
        write_u16(wire.data() + 52u, event.virtual_key);
        return InputStatus::ok;
    }
    catch (...)
    {
        wire.clear();
        return InputStatus::internal_error;
    }
}

InputStatus parse_input_event(const std::span<const std::uint8_t> wire, InputEvent& event) noexcept
{
    event = {};
    if (wire.size() != input_event_wire_size || !std::ranges::equal(magic, wire.first<4>()))
        return InputStatus::malformed_message;
    if (wire[4] != input_protocol_version) return InputStatus::unsupported_version;
    const auto flags = read_u16(wire.data() + 6u);
    if ((flags & ~(pressed_flag | extended_flag)) != 0 || wire[54] != 0 || wire[55] != 0)
        return InputStatus::malformed_message;
    std::ranges::copy(wire.subspan(8, 16), event.session_id.begin());
    event.type = static_cast<InputEventType>(wire[5]);
    event.pressed = (flags & pressed_flag) != 0;
    event.extended_key = (flags & extended_flag) != 0;
    event.sequence = read_u64(wire.data() + 24u);
    event.expires_at_unix_ms = read_u64(wire.data() + 32u);
    event.x = static_cast<std::int32_t>(read_u32(wire.data() + 40u));
    event.y = static_cast<std::int32_t>(read_u32(wire.data() + 44u));
    event.data = static_cast<std::int32_t>(read_u32(wire.data() + 48u));
    event.virtual_key = read_u16(wire.data() + 52u);
    const auto status = validate_input_event(event);
    return succeeded(status) ? InputStatus::ok : InputStatus::malformed_message;
}

} // namespace ezdesk::input
