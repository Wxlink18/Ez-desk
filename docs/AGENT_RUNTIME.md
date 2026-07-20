# M6 Windows Agent 运行时

M6 把被控端拆为 LocalSystem Windows Service 与普通用户 Session Worker。Service 只负责设备身份、会话编排和特权边界；屏幕、媒体、输入与用户提示必须在交互 Session 的 Worker 内运行。

## 进程与启动

```text
Windows SCM / Session 0
  -> EzDesk.Agent.Service.exe (LocalSystem)
       -> WTSGetActiveConsoleSessionId + WTSQueryUserToken
       -> CreateProcessAsUser(winsta0\\default)
       -> EzDesk.Agent.Session.exe (登录用户、asInvoker)
            -> 始终可见的托盘图标与主动退出入口
```

Service 使用 `.NET BackgroundService + AddWindowsService`，Session Worker 使用 WinForms `NotifyIcon`。Worker manifest 固定 `asInvoker`，不能继承 Service 的高权限。

## IPC 安全边界

每次 Worker 启动都会生成随机 Pipe 名和 256 位一次性 secret。Service 先创建 `FirstPipeInstance`，DACL 禁止继承并只允许 LocalSystem、管理员和目标用户读写。握手同时验证：

- HMAC-SHA256 启动证明；
- `GetNamedPipeClientProcessId` 返回的真实 PID；
- `ProcessIdToSessionId` 返回的真实 Windows Session；
- Worker 自报 PID/Session 与预期值一致。

协议头固定 36 字节：magic、v1 版本、消息类型、payload 长度、64 位序列号、128 位 correlation ID。JSON payload 最大 64 KiB，序列号必须严格递增。支持 Worker/Service hello、heartbeat、开始/停止远程会话、状态、关闭与错误消息。

启动 secret 通过仅属于目标进程的环境块传入，Worker 读取后立即删除环境变量；完成握手后两端清零 secret。日志不得输出 Pipe secret 或远程凭据。

## 无人值守策略

`UnattendedAccessPolicy` 默认 `Enabled=false`。没有本地交互批准时，只有同时满足以下条件才能允许：

1. 管理员显式启用无人值守；
2. 控制设备已经注册；
3. 当前 Windows 用户 SID 在 allowlist 中。

Session Worker 的托盘图标不会因无人值守而隐藏；M4 的输入授权和立即撤销规则仍然生效。M8 将把策略持久化、变更审计和 RBAC 接入管理后台。

## 崩溃与恢复

Service 对 Worker 采用指数退避，并在 10 分钟内达到 5 次失败后进入冷却，避免错误配置造成无限拉起。Worker 连续健康一分钟才清空失败历史；20 秒收不到可见性 heartbeat 会断开并重建。

## 构建、探针与安装

```powershell
.\probe-agent.cmd -Configuration Release
.\publish-agent.cmd -Configuration Release
```

前者执行跨进程 Pipe/PID/Session/HMAC/双向命令测试，并用 `LaunchWorker=false` 安全启动 Service Host。后者生成 `artifacts/package/agent/`，同时包含 Service 和 Session Worker。

真实 SCM 安装需要管理员 PowerShell：

```powershell
.\scripts\install-agent-service.ps1
# 卸载只删除服务注册，不删除发布目录
.\scripts\uninstall-agent-service.ps1
```

安装脚本只操作精确服务名 `EzDeskAgent`；已存在时默认停止，只有显式 `-ReplaceExisting` 才会替换。Service 配置自动启动并设置有限恢复动作。

## 已知边界

- M6 当前编排活动控制台 Session；多并发 RDP Session 编排属于后续企业扩展。
- M5 信令与 Worker 媒体会话的业务编排将在后续端到端阶段合并；M6 已锁定其本机特权边界和命令协议。
- M9 已提供可验证 ZIP、服务安装/卸载脚本和可选 Authenticode；MSI/MSIX 与组织升级回滚平台仍是后续部署扩展。
