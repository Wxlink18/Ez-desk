# ADR-0003：媒体传输采用 WebRTC

- 状态：已接受
- 日期：2026-07-19

## 决策

音视频和实时控制优先使用 WebRTC PeerConnection；P2P 失败时回退到 Coturn。信令使用控制平面的 WSS 通道。

## 理由

- 复用 ICE、STUN、TURN、DTLS-SRTP、SCTP 和 RTP 标准能力。
- 媒体无需穿过业务 API 服务。
- 原生客户端未来可以与浏览器客户端互通。

## 风险控制

M3 必须验证 RTP 包化、关键帧请求、丢包恢复和网络统计。如果轻量实现无法满足验收标准，传输接口允许替换为更完整的 WebRTC 实现。

