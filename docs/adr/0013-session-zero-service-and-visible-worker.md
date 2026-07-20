# ADR 0013：Session 0 Service 与可见用户 Worker 分离

- 状态：已接受
- 日期：2026-07-19

## 背景

Windows Service 运行在 Session 0，不能可靠访问交互桌面；让媒体与输入代码长期驻留 LocalSystem 还会把网络解析和编解码漏洞提升为系统级风险。反过来，普通用户进程不能可靠完成登录会话编排和机器级生命周期管理。

## 决策

`EzDesk.Agent.Service` 只作为 LocalSystem 编排器，通过 WTS 用户令牌在 `winsta0\\default` 启动 `asInvoker` 的 `EzDesk.Agent.Session`。媒体、输入和用户提示全部留在 Worker。Worker 始终显示托盘状态并允许用户退出。

两进程使用每次启动唯一的 Named Pipe。DACL、随机 HMAC secret、内核查询的客户端 PID/Session、版本化有界帧和防重放序列共同认证对端。Service 对 Worker 崩溃使用有界指数退避；无人值守默认关闭并要求设备注册与用户 SID allowlist。

## 结果

- 网络、媒体和 UI 故障不会直接获得 LocalSystem 权限。
- Windows Session 隔离与桌面 API 使用方式明确。
- 本机同用户恶意进程即使发现 Pipe 名，也缺少一次性 secret；伪报 PID/Session 会被内核信息比对拒绝。
- 多 RDP Session、签名安装包和策略管理仍需后续扩展。
