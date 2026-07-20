# ADR-0004：DXGI 帧使用共享状态租约

- 状态：已接受
- 日期：2026-07-19

## 决策

`CapturedFrame` 是只能移动的 RAII 对象，内部持有 `ID3D11Texture2D` 和共享 `DuplicationState`。帧析构时归还 `IDXGIOutputDuplication::ReleaseFrame`。

## 理由

- `AcquireNextFrame` 与 `ReleaseFrame` 必须严格一一对应。
- 编码器消费 Texture 的时间可能超过采集函数调用栈。
- 共享状态允许 Session 外壳先销毁，而不让尚未消费的帧变成悬空引用。
- 移动语义禁止意外复制同一个帧租约。

## 约束

- 同一个 Session 不能并行持有多帧。
- Session 与帧应限制在同一采集线程。
- 编码完成后必须尽快析构帧，否则会阻塞下一次采集。

## 后续

M2 会在帧租约有效期间完成 BGRA→NV12 和编码输入提交，然后立即归还 DXGI 帧。

