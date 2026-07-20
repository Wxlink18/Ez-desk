# Third-party notices

EzDesk 源码采用 Apache-2.0。构建会下载并静态链接以下锁定依赖；使用者必须同时遵守对应许可证。

| 组件 | 版本/提交 | 用途 | 许可证 |
|---|---|---|---|
| libdatachannel | v0.24.3 / `c6696d157b5612df2a741d9a03b192b47ab6cefb` | WebRTC PeerConnection、ICE、DTLS-SRTP | MPL-2.0 |
| Mbed TLS | 3.6.6 / `0bebf8b8c7f07abe3571ded48a11aa907a1ffb20` | DTLS、证书、指纹与密钥导出 | Apache-2.0 OR GPL-2.0-or-later；EzDesk 选择 Apache-2.0 |
| libjuice | `22145ec3473c73d811417ac9a6aee0de530aaa3f` | ICE/STUN/TURN | MPL-2.0 |
| libsrtp | `24b3bf8f19b6f5ab4cd2bcceb4f4064efca86fd5` | SRTP/SRTCP | BSD-3-Clause |
| usrsctp | `fec583d54493f879d2ae44a743423bf8a04371ab` | SCTP DataChannel 基础 | BSD-3-Clause |
| nlohmann/json | `55f93686c01528224f448c19128836e7df245f72` | libdatachannel 内部 JSON | MIT |
| plog | `94899e0b926ac1b0f4750bfbd495167b4a6ae9ef` | libdatachannel 日志 | MIT |
| Microsoft Entity Framework Core | 10.0.10 | 控制平面 ORM、migration 与内存测试数据库 | MIT |
| Npgsql / Npgsql EF Core Provider | 10.0.3 | PostgreSQL 驱动与 EF Core Provider | PostgreSQL License |
| Coturn | 4.14.0-r0 | STUN/TURN 中继服务容器 | BSD-3-Clause |
| Microsoft.Extensions.Hosting.WindowsServices | 10.0.10 | Windows Service 生命周期集成 | MIT |
| Opus | 1.6 / `a8b13e40d751c7b40833b94fc9437c5c3439da89` | 48 kHz 双声道系统音频编解码、FEC 与 PLC | BSD-3-Clause |

许可证原文位于 `bootstrap.cmd` 下载后的 `.tools` 依赖目录，发布脚本会把直接静态链接依赖的文本复制到 `licenses/third-party/`。容器与 NuGet 组件仍以本表、SBOM 及其上游包内声明为准；MPL-2.0 覆盖文件的修改必须按其条款提供源码。
