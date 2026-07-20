# EzDesk 1.0 发布与供应链

## 发布产物

`scripts/publish-release.ps1` 只允许写入 `artifacts/release` 的子目录，并生成：

```text
ezdesk-1.0.0-win-x64/
  agent/          Windows Service + 可见 Session Worker + 安装/卸载脚本
  controller/     WPF Controller + ezdesk_native.dll
  control-plane/  ASP.NET Core 控制平面
  deploy/         Dockerfile 与 Compose 模板
  docs/           架构、威胁模型、ADR 和验收记录
  LICENSE
  THIRD-PARTY-NOTICES.md
  sbom.spdx.json
  release-manifest.json
  SHA256SUMS
ezdesk-1.0.0-win-x64.zip
```

发布脚本拒绝携带 `.env`、PFX、PEM 或私钥文件。`release-manifest.json` 记录每个文件的相对路径、字节数和 SHA-256；`verify-release.ps1` 防止路径穿越、重复条目、漏列文件和哈希不一致，并验证 SPDX 2.3 SBOM 的基本完整性。

## 代码签名

开发机没有组织代码签名证书，因此本仓库验收产物的 `signed=false`。正式对外发布必须传入证书指纹：

```powershell
.\scripts\publish-release.ps1 -Configuration Release -Force `
  -CodeSigningCertificateThumbprint '<SHA1 thumbprint>'
```

脚本对所有 EXE/DLL 使用 SHA-256 Authenticode 和 RFC 3161 时间戳；验证脚本在 `signed=true` 时要求每个 PE 文件的签名状态均为 `Valid`。证书及私钥不得进入仓库、`.env`、发布目录或 CI artifact。

## 安装

在管理员 PowerShell 中执行：

```powershell
cd agent
.\install-agent-service.ps1
```

安装器只创建固定名称 `EzDeskAgent`，以 LocalSystem 自动启动 Service，配置三次有界恢复动作。Service 仅编排普通用户 Session Worker；媒体、剪贴板和输入不在 Session 0 处理。卸载器只停止并删除这一服务，不删除发布目录或用户数据。

## 发布门禁

```powershell
.\build.cmd -Configuration Release
.\test.cmd -Configuration Release -SkipBuild
.\publish-release.cmd -Configuration Release -Force
.\probe-m9.cmd -Configuration Release -BenchmarkSeconds 5
```

公开性能数字只能引用 `artifacts/logs` 中同一硬件、分辨率、时长和 Release 构建产生的日志；无硬件编码器时 Benchmark 明确失败，不回退软件编码后冒充硬件结果。
