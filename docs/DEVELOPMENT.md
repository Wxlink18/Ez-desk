# 开发指南

## 环境要求

- Windows 10/11 x64。
- Visual Studio 2022 Build Tools 或 Community，包含 MSVC 与 Windows SDK。
- PowerShell 5.1 或更新版本。
- Git（用于下载锁定提交及递归子模块）。
- .NET 10 SDK。`bootstrap.ps1` 会优先使用仓库内 `.tools/dotnet`。
- Docker Desktop 从 M5 开始需要。

## 构建

```powershell
.\bootstrap.cmd
.\build.cmd -Configuration Debug
.\test.cmd -Configuration Debug
```

构建产物统一进入 `artifacts/`，中间文件进入 `build/`，两者均不提交。

`bootstrap.cmd` 会把 libdatachannel v0.24.3 和 Mbed TLS 3.6.6 下载到被忽略的 `.tools/`。脚本校验精确提交；目录存在但提交不匹配时会停止，不能在本地悄悄使用另一个安全库版本。许可证清单见根目录 `THIRD-PARTY-NOTICES.md`。

WebRTC 可复现探针：

```powershell
.\probe-webrtc.cmd -Configuration Release
```

网络损伤与自适应探针：

```powershell
.\probe-network.cmd -Configuration Release
```

脚本默认在 `artifacts/logs/` 生成带时间戳的 UTF-8 日志，同时保留便于阅读的指标和便于 CI 采集的单行 JSON。可用 `-LogPath` 指定其他工作区内路径；日志属于可再生产物，不提交 Git，阶段结论记录在 `docs/acceptance/`。

输入协议、权限和托管 ABI 探针：

```powershell
.\probe-input.cmd -Configuration Release
```

该命令只运行 dry-run/空注入器，不会移动本机鼠标或产生键盘输入。

M5 PostgreSQL、设备身份、WSS、Coturn 与原生 relay-only 探针：

```powershell
.\probe-control-plane.cmd -Configuration Release
```

该脚本使用 `.env.example` 的公开本地测试值，并启动 Docker 验收容器。生产部署必须复制配置并替换全部密钥；宿主机回环 TURN 服务只用于本地探针。

M6 Service/Session IPC 与发布探针：

```powershell
.\probe-agent.cmd -Configuration Release
.\publish-agent.cmd -Configuration Release
```

探针不会安装系统服务；真实 SCM 安装必须在管理员 PowerShell 中显式执行 `scripts/install-agent-service.ps1`。

## DXGI 采集基准

```powershell
.\benchmark-capture.cmd -Configuration Release -Display 0 -Seconds 30
```

桌面静止时 `WAIT_TIMEOUT` 是正常结果；观察重点是 `recoveries`、稳态工作集、句柄增量和 `present_to_acquire_p95_ms`。两小时采集可使用 `-Seconds 7200`。

## 编码规则

- 关键并发、资源所有权、协议校验和安全边界使用中文注释解释“为什么”。
- 普通赋值、循环和显而易见的代码不添加噪声注释。
- C++ 优先 RAII、值语义、`std::span` 和固定宽度整数。
- 禁止跨 DLL 边界传递 STL 类型或 C++ 异常。
- C# 开启 Nullable 和 warnings-as-errors。
- 每个外部输入必须具备长度、版本、权限和状态校验。

## 提交前检查

```powershell
.\scripts\test.ps1
git diff --check
git status --short
```
