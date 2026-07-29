# EzDesk

> 完整的架构、实现、测试与源码导航见 [EzDesk 总技术文档](docs/TECHNICAL_GUIDE.md)。

EzDesk 是一个以轻量化互联远程协助为目标的 Windows-first 远程桌面项目。核心媒体与系统能力使用 C++23，桌面控制端和控制平面使用 C# / .NET 10。

> 当前版本：1.0.0。M0–M9 开发均已实现；Release 构建、P2P/TURN、Agent 隔离、RBAC/审计、真实 PostgreSQL migration、硬件媒体 Benchmark、SHA-256 发布清单和 SPDX SBOM 均有自动验收入口。
<img width="1168" height="751" alt="image" src="https://github.com/user-attachments/assets/bb37c455-4990-4c7e-b4c7-9b20e8b76891" />
<img width="1064" height="781" alt="image" src="https://github.com/user-attachments/assets/67a8743e-a594-4dae-a3ec-50239b34bf74" />

## 设计目标

- 原生 Agent 保持小体积、低空闲占用，并明确区分 Windows Service 与用户会话进程。
- 媒体优先走 WebRTC P2P，穿透失败时通过 TURN 转发加密数据。
- 控制平面采用 ASP.NET Core 模块化单体，支持后续扩展设备、会话、RBAC 和审计。
- 所有发布结论必须来自自动化测试和可复现 Benchmark，不在文档中虚构性能数据。
- 不实现隐藏控制、静默监控或绕过系统安全桌面的能力。

## 仓库结构

```text
src/native/       C++ 原生核心和 C ABI
src/managed/      C# 桌面控制端
src/server/       ASP.NET Core 控制平面
tests/            原生与托管测试
docs/             架构、威胁模型、ADR 和开发文档
scripts/          引导、构建、测试脚本
```

## 快速开始

在 Windows PowerShell 中执行：

```powershell
.\bootstrap.cmd
.\build.cmd
.\test.cmd
.\probe-media.cmd
.\benchmark-media.cmd
.\probe-transport.cmd
.\probe-webrtc.cmd
.\probe-network.cmd
.\probe-input.cmd
.\probe-control-plane.cmd
.\probe-agent.cmd
.\probe-m7.cmd
.\probe-m8.cmd
.\probe-m9.cmd
.\publish-release.cmd -Configuration Release -Force
.\publish-agent.cmd
```

详细要求见 [开发指南](docs/DEVELOPMENT.md)，控制平面见 [M5 控制平面](docs/CONTROL_PLANE.md)，Agent 进程模型见 [M6 Agent 运行时](docs/AGENT_RUNTIME.md)，音频与协作见 [M7 音频与协作](docs/AUDIO_AND_COLLABORATION.md)，管理面见 [M8 企业管理](docs/ADMINISTRATION.md)，发布供应链见 [1.0 发布](docs/RELEASE.md)，媒体实现见 [媒体管线](docs/MEDIA_PIPELINE.md)，传输实现见 [传输层](docs/TRANSPORT.md)，产品边界见 [PRODUCT](docs/PRODUCT.md)。

