# ADR-0007：RTP 媒体核心与 WebRTC 适配器分离

- 状态：已接受
- 日期：2026-07-19

## 决策

编码器和解码器只依赖 EzDesk 自有的 Access Unit/RTP 接口。RTP 包化、反馈解析和网络统计放在 `ezdesk_transport`；ICE、DTLS-SRTP、SCTP 和拥塞控制由后续 WebRTC 适配器提供。

## 理由

- RTP/FU-A、NACK 和序列状态机可以在无外网、无信令服务时确定性测试。
- 媒体代码不直接依赖某个 WebRTC SDK 的线程、引用计数和构建系统。
- 更换 WebRTC 实现时，不需要重写硬件编解码和 D3D11 资源所有权。
- 设计审查和故障定位时能分别验证媒体、实时传输与安全会话边界。

## 安全约束

`UdpChannel` 不是 WebRTC 的替代品。它只能用于回环和受控 LAN 测试；正式产品不得绕过 DTLS-SRTP、会话身份校验或信令授权。
