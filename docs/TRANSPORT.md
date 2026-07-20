# EzDesk 传输层

## M3.1 交付范围

M3.1 建立 H.264 编码器和 WebRTC/SRTP 之间可独立验证的 RTP 核心：

```text
EncodedFrame (H.264 Annex-B Access Unit)
  -> H264RtpPacketizer
  -> RTP v2 / RFC 6184 Single NAL 或 FU-A
  -> IWebRTC/SRTP adapter（后续）或 UdpChannel（当前 LAN 探针）
  -> H264RtpReceiver
  -> Annex-B Access Unit
  -> H264Decoder
```

当前 `UdpChannel` 只用于本机回环和后续受控 LAN 联调，不是发布产品的安全传输协议。正式会话必须由 WebRTC 提供 ICE、DTLS-SRTP、拥塞控制和身份绑定，不能把明文 UDP 暴露到不可信网络。

## RTP 包化

- 使用动态 Payload Type 96，视频时钟为 90 kHz。
- 每个 RTP 包大小默认不超过 1200 字节，给 UDP/IP 和后续 SRTP 认证标签保留空间。
- 小 NAL 使用 Single NAL Unit Packet；大 NAL 使用 FU-A 分片。
- Access Unit 最后一个 RTP 包设置 marker 位。
- 序列号按 16 位自然回绕，时间戳由会话时钟产生，不使用系统墙上时间。
- 接收端统一输出 4 字节 Annex-B 起始码，因此允许输入混用 3/4 字节起始码。

## 丢包与反馈

`H264RtpReceiver` 从协商得到的初始序列号开始维护有界乱序窗口：

- 提前到达的包暂存，并为缺口生成 RTCP Generic NACK 序列号。
- 重传包补齐后按序消费，恢复原始 Access Unit。
- 超出乱序窗口时丢弃损坏 Access Unit，避免内存和延迟无限增长。
- 支持序列化与解析 RTCP NACK（RTPFB/FMT=1）和 PLI（PSFB/FMT=1）。
- 统计接收包、字节、检测丢包、恢复包、重复包、乱序包、完整/丢弃 AU 和 RFC 3550 抖动估计。

## M3.2 发送端反馈闭环

`SenderFeedbackController` 把已发送 RTP 包保存在双重有界历史中：默认最多 512 包、最长 1000 ms。每个 NACK 最多接受 64 个序列号，并对重复序列号去重，避免反馈放大。

- 缓存命中时返回原始 RTP 包供 SRTP/UDP 层重传；过期和未命中分别进入统计。
- PLI 默认以 250 ms 为最小间隔去抖，防止连续反馈制造关键帧风暴。
- `VideoEncoder` 将 PLI 转换为“下一输入帧强制 IDR”意图，并支持运行时更新 CBR 平均码率。
- 强制关键帧优先使用 `CODECAPI_AVEncVideoForceKeyFrame`；厂商 MFT 拒绝该属性时，降级为输入样本 clean-point 数据扩展。
- 如果硬件编码器在请求和输入之间故障，统一门面会把尚未消费的关键帧意图迁移到参考编码器。

网络线程不能直接调用 Media Foundation MFT；它只把控制意图投递给编码器所有者线程。

## M3.3 WebRTC 安全会话

`WebRtcVideoSession` 用 Pimpl 隔离 libdatachannel 类型，对上层只暴露版本无关的 SDP、ICE Candidate、RTP 和状态回调：

```text
EzDesk RtpPacket
  -> WebRtcVideoSession / Track
  -> ICE host/srflx/relay candidate selection
  -> authenticated DTLS handshake + SHA-256 certificate fingerprint verification
  -> SRTP/SRTCP protect
  -> UDP
  -> SRTP/SRTCP unprotect
  -> EzDesk RtpPacket -> H264RtpReceiver
```

- libdatachannel 锁定 v0.24.3，不跟随浮动分支。
- Mbed TLS 锁定 3.6.6 LTS，并显式启用 RFC 5764 DTLS-SRTP 扩展。
- 指纹校验保持开启；配置没有提供绕过验证的产品开关。
- LAN 模式可以限制绑定地址和 ICE UDP 端口范围；正式外网会话由 M5 注入 STUN/TURN 配置。
- WebSocket 被禁用，因为 EzDesk 的 SDP/ICE 信令属于控制平面，不应隐藏在媒体库中。
- 已编码 RTP 直接写入媒体 Track，库负责 SRTP；媒体库不接管 Media Foundation 编解码。

自动探针使用两个独立 PeerConnection，在内存中转发 SDP/ICE 信令，确认安全 SDP、DTLS 指纹、候选对和加密 Track 后，传输并逐字节恢复 6021 字节 H.264 Access Unit。该探针证明安全媒体会话，但不是控制平面信令或两台物理主机认证测试。

## 可复现验证

```powershell
.\build.cmd -Configuration Release
.\test.cmd -Configuration Release -SkipBuild
.\probe-transport.cmd -Configuration Release
.\probe-webrtc.cmd -Configuration Release
```

探针在两个随机本机 UDP 端口间发送包含 5000 字节 IDR 的 Access Unit，故意丢弃一个 FU-A 包，验证接收端产生 NACK、发送端收到反馈、重传后逐字节恢复完整 Access Unit。

## M3 后续工作

- M3.1：RTP/RTCP 包化、接收乱序恢复和 UDP loopback（已完成）。
- M3.2：编码器关键帧请求、运行时码率更新、发送历史缓存和反馈控制器（已完成）。
- M3.3：接入 WebRTC PeerConnection/ICE/DTLS-SRTP，并建立双 PeerConnection 安全媒体测试（已完成）。
- M3.4：网络损伤模拟、带宽/RTT/丢包统计和自适应策略验收（已完成）。

## M3.4 网络损伤与自适应

`DeterministicNetworkLink` 是测试专用虚拟链路，以包编号而非随机数触发损伤，因此 Debug、Release 和 CI 会得到相同结果。链路同时约束排队包数和串行发送时间，防止“模拟限带宽但无限缓存”掩盖延迟问题。

```text
RTCP Receiver Report
  -> A - LSR - DLSR 得到 RTT
  -> NetworkQualitySample(loss / RTT / jitter / NACK / PLI)
  -> AdaptiveBitrateController
       ├─ 健康连续 3 次：加性增码率
       ├─ 拥塞：乘以 0.80
       └─ 严重拥塞/PLI：乘以 0.60，并传递关键帧意图
  -> 编码器所有者线程更新 MFT 码率
```

重传历史窗口使用 `2×RTT + 4×jitter + 50 ms`，并限制为 250–2000 ms。下限覆盖短时调度抖动，上限避免弱网中缓存和交互时延无界增长。控制器输出意图，不跨线程直接调用 Media Foundation。

可复现验收：

```powershell
.\build.cmd -Configuration Release
.\test.cmd -Configuration Release -SkipBuild
.\probe-network.cmd -Configuration Release
```

网络探针日志默认写入 `artifacts/logs/m3-network-<Configuration>-<timestamp>.log`，末行 JSON 可直接被 CI 解析。
