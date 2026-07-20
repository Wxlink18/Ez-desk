# M7 音频与协作通道

## 目标与边界

M7 在既有 WebRTC 会话上增加系统音频、文本剪贴板和文件传输，并补齐多显示器热插拔与联合自适应码率。媒体和协作数据始终端到端走 WebRTC；控制平面只交换 SDP/ICE，LocalSystem Service 的 Named Pipe 只负责 Worker 生命周期和会话授权，绝不转发剪贴板、文件或音视频内容。

## 系统音频

被控端通过事件驱动的 WASAPI Loopback 在共享模式下采集默认渲染端点，要求 Windows 完成 48 kHz、双声道、32 位浮点格式转换。`OpusAudioEncoder` 每 20 ms 编码 960 个采样点，支持运行时码率调整和带内 FEC；`OpusAudioDecoder` 在丢包时使用 PLC 生成连续音频。

```text
WASAPI Loopback -> float32/48 kHz/stereo -> Opus -> 独立 RTP Track
远端 Opus Track -> Opus 解码/FEC/PLC -> 播放端（后续 UI 会话层接线）
```

音频与视频使用不同的 payload type、SSRC 和 MID。`WebRtcVideoSession` 会分别持有所有远端 Track，避免第二条 Track 到达后第一条被提前析构。

## 可靠协作 DataChannel

会话只允许一条可靠、有序的二进制 DataChannel：label 和 protocol 均为 `ezdesk-control-v1`，单消息上限 256 KiB。文本消息、超限消息、错误 label/protocol 和额外通道会被关闭或拒绝。C++ 层只传递不透明字节；业务协议由 `CollaborationWireCodec` 解析。

协作帧固定包含 magic `EZCL`、协议版本、消息类型、会话 UUID、严格递增序列号和 payload 长度。所有 UTF-8 使用严格解码，未知类型、尾随字节、空标识符、跨会话消息和重放消息均拒绝。

### 剪贴板

- 仅同步 Unicode 文本，不读取图片、HTML、文件列表或自定义格式。
- 默认最大 256 KiB UTF-8；策略可独立关闭发送或接收。
- 消息绑定会话 ID、来源 ID、序列号、创建时间和 SHA-256。
- 接收后记录一次性哈希，抑制 Windows 剪贴板更新事件造成的回声循环。
- `TextClipboardMonitor` 必须运行在普通用户的 STA Session Worker 中；Service 不访问用户剪贴板。

### 文件传输

- 发送端拒绝目录和 reparse point，以只读方式打开源文件并先计算整文件 SHA-256。
- 默认分块 64 KiB，策略范围 16–192 KiB，为 DataChannel 帧头和扩展字段预留空间。
- 每块包含 transfer ID、严格连续的 index/offset 和 SHA-256；接收端按序写入并立即 flush。
- 临时文件名绑定 manifest 指纹，可在完整块边界断点续传；目标文件存在时不隐式覆盖。
- 文件名经过规范化并限制在指定接收根目录，最终整文件哈希通过后才执行原子同卷重命名。

## 多显示器与联合 ABR

`DisplaySelector` 使用 Adapter LUID + Output Index 作为稳定身份，显示编号变化时仍保留选择；被选屏坐标可转换为 Windows 虚拟桌面的 0–65535 绝对坐标。显示器消失时回退到排序后的首个可用输出并增加 topology revision。

`MediaAdaptationCoordinator` 把网络 AIMD 结果转换为联合音视频决策：严重拥塞立即降至 1/2 分辨率、15 FPS 和 48 kbit/s Opus；一般拥塞使用 3/4 分辨率、30 FPS 和 64 kbit/s；稳定网络使用原分辨率、60 FPS 和 96 kbit/s。升级需要连续 5 个稳定样本，每次分辨率变化都要求重建视频编码器并请求关键帧。

## 复现

```powershell
.\build.cmd -Configuration Release
.\test.cmd -Configuration Release -SkipBuild
.\probe-m7.cmd -Configuration Release
.\probe-webrtc.cmd -Configuration Release
.\probe-turn-webrtc.cmd -Configuration Release
```

TURN 探针会启动 `deploy/compose.dev.yml` 中的本机 Coturn acceptance profile，并强制验证 `relay -> relay`，而不是把可用的 host candidate 误报成 TURN 成功。
