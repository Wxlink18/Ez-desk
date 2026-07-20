# ADR 0014：Opus 音频与可靠协作 DataChannel

- 状态：已接受
- 日期：2026-07-19

## 决策

系统音频采用 WASAPI Loopback + Opus 1.6，并使用独立 WebRTC RTP Track。剪贴板和文件传输共用一条可靠、有序、二进制 DataChannel，业务层使用 EzDesk 自有的定长头协议；Service IPC 不承载任何远程内容。

## 理由

Opus 对交互音频的低延迟、码率切换、FEC 和 PLC 支持成熟，且无需引入平台外的音频容器。把协作数据放在已认证的 DTLS/SCTP 会话中，可以复用 WebRTC 的加密和 NAT 穿透，同时避免控制平面成为高带宽数据代理。自有二进制帧提供明确的版本、长度、会话和防重放边界，也不把 JSON 解析器暴露给任意文件块。

## 后果

- 音频、视频和协作消息共享 PeerConnection，但拥有独立 Track/DataChannel 与统计。
- 单条协作消息限制为 256 KiB，文件必须分块传输。
- 协作业务对象保持传输无关，后续会话 UI 只需把 codec 输出接到 DataChannel 回调。
- Opus BSD-3-Clause 许可证和锁定提交必须进入第三方声明及发布包。
