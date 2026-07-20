#pragma once

#include "ezdesk/input/input_session.hpp"

namespace ezdesk::input
{

class WindowsInputSink final : public IInputSink
{
public:
    [[nodiscard]] InputStatus inject(const InputEvent& event) noexcept override;
};

// 测试、UI 预览和“仅查看”流程使用；它明确不向本机操作系统注入输入。
class NullInputSink final : public IInputSink
{
public:
    [[nodiscard]] InputStatus inject(const InputEvent&) noexcept override { return InputStatus::ok; }
};

} // namespace ezdesk::input
