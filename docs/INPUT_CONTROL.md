# EzDesk 输入控制

## 设计目标

M4 提供 Windows 鼠标与键盘控制，但输入注入必须位于用户确认、会话绑定、防重放和即时撤销之后。协议解析与权限状态机是平台无关 C++，`SendInput` 只是最后一层 Windows 适配器。

## 版本 1 消息

消息固定为 56 字节，整数使用网络字节序。固定布局便于模糊测试，也避免可变长输入消息扩大解析攻击面。

| 偏移 | 长度 | 字段 |
|---:|---:|---|
| 0 | 4 | `EZIN` magic |
| 4 | 1 | 协议版本 |
| 5 | 1 | 事件类型 |
| 6 | 2 | pressed / extended flags |
| 8 | 16 | 会话 ID |
| 24 | 8 | 单调序列号 |
| 32 | 8 | Unix 毫秒过期时间 |
| 40 | 12 | x、y、data |
| 52 | 2 | virtual key |
| 54 | 2 | 必须为零的保留字段 |

绝对鼠标坐标使用 0–65535 的虚拟桌面归一化空间。滚轮单条消息限制在 ±12000。键盘只接受 1–254 的虚拟键值。

## 权限状态机

```text
awaiting_consent ──允许查看──> view_only ──撤销──> revoked
        │
        └──允许控制──> controlling ──撤销──> revoked

任意活动状态 ──关闭/析构──> closed
```

- 授权只能发生一次，切换权限必须建立新会话并重新获得本地同意。
- 输入序列号严格递增；过期或超过未来 5 秒的消息拒绝。
- Ctrl+Alt+Delete 被状态机拦截；Windows 安全桌面不属于产品控制范围。
- 通用及左右 Ctrl/Alt 虚拟键均参与组合检测；注入事件带 `EZDE` 标记，供后续本地 hook 防止输入回环。
- 注入失败也会消费序列号，防止攻击者反复重放同一事件探测桌面状态。
- 撤销时生成本地释放事件，不通过网络协议重新授权。

## 线程与 ABI

C++ `InputSession` 由调用方串行使用；C ABI handle 在入口处加锁。C# 使用 `SafeInputHandle` 确保异常或窗口退出时销毁原生会话。ABI 测试和 Controller UI 的 `enable_system_injection` 固定为 0。

## 验收

```powershell
.\build.cmd -Configuration Release
.\test.cmd -Configuration Release -SkipBuild
.\probe-input.cmd -Configuration Release
```

日志写入 `artifacts/logs/m4-input-<Configuration>-<timestamp>.log`。自动验收不会向本机注入真实输入；平台适配器由 `/W4 /WX` 构建覆盖，真实双机输入验收归入 M5 安全会话集成。
