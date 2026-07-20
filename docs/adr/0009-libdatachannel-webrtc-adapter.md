# ADR-0009：WebRTC 网络实现采用锁定的 libdatachannel

- 状态：已接受
- 日期：2026-07-19

## 决策

使用 libdatachannel v0.24.3 实现 PeerConnection、ICE、DTLS-SRTP 和媒体 Track，Mbed TLS 3.6.6 LTS 作为 DTLS/证书后端。第三方类型封装在 `WebRtcVideoSession` 的 Pimpl 中。

## 理由

- 支持 Windows/MSVC 和外部硬件编码 H.264 RTP，不要求引入 Google WebRTC 的完整编解码栈。
- 提供 ICE、指纹验证、DTLS-SRTP、RTCP 和浏览器兼容 SDP。
- 媒体与信令解耦，M5 可以把 SDP/ICE 消息放入现有 WSS 控制平面。
- 锁定提交和递归子模块，避免依赖随时间漂移。

## 代价与约束

- libdatachannel 为 MPL-2.0，安装包必须携带许可证，修改其覆盖文件时必须满足文件级源码义务。
- 依赖构建增加首次编译时间和静态产物体积。
- Mbed TLS 必须启用 `MBEDTLS_SSL_DTLS_SRTP`，否则编译期直接失败，不能静默退化为明文 RTP。
- 不开放 `disableFingerprintVerification`，测试也必须经过真实 DTLS 握手。
