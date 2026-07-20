#include "ezdesk/input/windows_input_sink.hpp"

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>

namespace ezdesk::input
{

InputStatus WindowsInputSink::inject(const InputEvent& event) noexcept
{
    INPUT input{};
    constexpr ULONG_PTR ezdesk_input_marker = 0x455A4445u; // “EZDE”，便于本地 hook 识别并阻止输入回环。
    if (event.type == InputEventType::key)
    {
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = event.virtual_key;
        input.ki.dwExtraInfo = ezdesk_input_marker;
        input.ki.dwFlags = (event.pressed ? 0u : KEYEVENTF_KEYUP) |
            (event.extended_key ? KEYEVENTF_EXTENDEDKEY : 0u);
    }
    else
    {
        input.type = INPUT_MOUSE;
        input.mi.dwExtraInfo = ezdesk_input_marker;
        switch (event.type)
        {
        case InputEventType::mouse_move:
            input.mi.dx = event.x;
            input.mi.dy = event.y;
            input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
            break;
        case InputEventType::mouse_button:
            if (event.data == static_cast<std::int32_t>(MouseButton::left))
                input.mi.dwFlags = event.pressed ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
            else if (event.data == static_cast<std::int32_t>(MouseButton::right))
                input.mi.dwFlags = event.pressed ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
            else
                input.mi.dwFlags = event.pressed ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
            break;
        case InputEventType::mouse_wheel:
            input.mi.mouseData = static_cast<DWORD>(event.data);
            input.mi.dwFlags = MOUSEEVENTF_WHEEL;
            break;
        default:
            return InputStatus::invalid_argument;
        }
    }

    // SendInput 受 UIPI 与安全桌面约束；EzDesk 不尝试绕过完整性级别或注入 Ctrl+Alt+Del。
    return SendInput(1, &input, sizeof(input)) == 1 ? InputStatus::ok : InputStatus::injection_failed;
}

} // namespace ezdesk::input
