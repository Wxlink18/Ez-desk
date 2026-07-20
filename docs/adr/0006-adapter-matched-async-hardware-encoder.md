# ADR-0006：硬件编码器按 Adapter LUID 匹配并使用异步事件宿主

- 状态：已接受
- 日期：2026-07-19

## 决策

生产 H.264 编码路径从输入 D3D11 Texture 获取 Adapter LUID，通过 `MFTEnum2` 只枚举同一 Adapter 的硬件 MFT。硬件 MFT 使用 `IMFMediaEventGenerator` 事件状态机，输入通过 `MFCreateDXGISurfaceBuffer` 提交。

`VideoEncoder` 对上层提供统一接口，首选硬件后端，并保留 Windows 同步参考 MFT 作为初始化或运行时故障降级。

## 理由

- 多 GPU 机器可能同时注册多个厂商编码器，仅按名称或枚举顺序选择会把 Texture 交给错误 Adapter。
- 硬件 MFT 必须使用异步模型；只有收到 NeedInput/HaveOutput 事件后才能安全调用 ProcessInput/ProcessOutput。
- DXGI Surface Buffer 让 NV12 Texture 保持在 GPU 路径，避免参考后端的 staging readback。
- 当前帧的 Texture 租约在硬件调用结束前保持有效，因此发生可降级故障时仍能向参考后端重新提交。

## 约束

- 所有事件等待都有有限超时，不能无限阻塞采集线程。
- invalid argument、格式不支持、跨 Device 和线程错误不自动降级，避免掩盖程序缺陷。
- Benchmark 可关闭参考后端，保证“硬件/零回读”性能结论不会被软件路径污染。

## 后续

M3 将在该编码接口上增加关键帧请求、码率更新和网络反馈驱动；不同 GPU 厂商必须保留独立验收记录。
