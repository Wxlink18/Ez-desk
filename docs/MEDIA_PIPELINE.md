# EzDesk 媒体管线

## M2 最终交付范围

M2 建立可重复验证的本地视频闭环：

```text
DXGI BGRA Texture
  -> D3D11 Video Processor
  -> NV12 Texture Pool
  -> VideoEncoder
       -> Adapter-matched Hardware H.264 MFT
       -> Microsoft H264 Encoder MFT fallback
  -> H.264 Access Unit
  -> Microsoft H264 Decoder MFT + DXGI Device Manager
  -> D3D11 NV12 Texture
  -> D3D11 Video Processor
  -> BGRA Flip SwapChain
```

`ezdesk_media_probe` 会执行真实桌面采集、色彩转换、纹理池背压、硬件 H.264 编码、H.264 解码、解码纹理回读、强制软件降级、SwapChain Present 和 ResizeBuffers。它不是只检查接口是否存在。

## GPU 色彩转换

`D3D11ColorConverter` 从捕获 Texture 所属 Device 创建：

- 输入仅接受单层 `DXGI_FORMAT_B8G8R8A8_UNORM`。
- 输出为尺寸相同的 `DXGI_FORMAT_NV12`。
- 宽高必须为偶数，色彩矩阵使用 BT.709，输出名义范围为 16–235。
- 默认预分配 3 个输出 Texture 和 Output View，不在每帧热路径创建输出资源。
- 转换器只能在创建线程调用；输出 `Nv12Frame` 可以移动到消费线程。
- 所有槽位被占用时返回 `MediaStatus::would_block`，不会无限分配显存。

`Nv12Frame` 析构时自动归还纹理槽。即使转换器外壳先析构，帧持有的共享池状态仍然有效。

## 低延迟队列

`LatestFrameQueue<T>` 是容量固定的多线程队列。队列满时删除最旧元素并插入最新元素，同时累计 `dropped_count`。

这是远控视频的明确策略：网络或编码器拥塞时，旧桌面画面已经失去价值；继续排队只会增加操作反馈延迟。控制消息和文件传输不能复用这一丢弃策略。

## H.264 参考后端

M2.1 直接宿主 Windows 内置同步 Media Foundation Transform：

- 输出类型先设置为 H.264 Main Profile，再设置 NV12 输入类型。
- 请求 CBR、低延迟和零 B 帧；不支持的可选 `ICodecAPI` 属性不会破坏基础兼容性。
- 编码和解码接口都允许一次调用返回多个帧，以兼容后续异步硬件 MFT。
- 编解码器调用限制在创建线程，避免同步 MFT 和 D3D11 Immediate Context 被并发误用。
- 解码端检测 `MF_SA_D3D11_AWARE`，通过 `IMFDXGIDeviceManager` 接收 D3D11 Surface。
- 解码器不支持 D3D11 时，会把 CPU NV12 输出上传到 D3D11 Texture，保持下游渲染接口一致。

参考编码器目前会把 GPU NV12 拷到一个复用的 Staging Texture，再提交紧凑 CPU Buffer。这个后端用于稳定回归和无硬件编码器时降级，不作为最终性能结论。

## 异步硬件编码

`enumerate_codecs` 同时枚举同步、异步、本地和硬件 MFT，并记录 Friendly Name、CLSID、硬件标记和异步标记。不能把硬件 MFT 当作同步 MFT 直接轮询：异步 MFT 必须按 `METransformNeedInput` / `METransformHaveOutput` 事件驱动。

`HardwareH264Encoder` 的关键约束：

- 从输入 Texture 的 D3D11 Device 获取 Adapter LUID，使用 `MFTEnum2` 只枚举同 Adapter 硬件编码器。
- 激活后先设置 `MF_TRANSFORM_ASYNC_UNLOCK`，再配置 DXGI Device Manager 和媒体类型。
- 等待 `METransformNeedInput` 后通过 `MFCreateDXGISurfaceBuffer` 提交 NV12 Texture。
- 只有收到 `METransformHaveOutput` 才调用 `ProcessOutput`，所有事件等待都有超时边界。
- `encode` 返回前保持 `Nv12Frame` 租约，防止异步编码期间纹理池复用同一 Surface。
- Drain 等待 `METransformDrainComplete`，析构路径执行 Flush、EndStreaming 和 Device Manager 解绑。

`VideoEncoder` 首选该硬件后端；初始化失败或运行时 timeout/codec failure 时，重新用参考编码器提交仍在租约中的当前帧。格式错误、跨 Device Texture 和错误线程调用不会被降级掩盖。

M3.2 在统一门面增加运行时平均码率更新和下一帧关键帧请求。关键帧请求优先使用 CodecAPI，驱动拒绝时附加逐样本 clean-point 扩展；尚未消费的请求会跨硬件→参考后端降级保留。

## D3D11 渲染

`D3D11VideoRenderer` 接受解码器返回的 NV12 Texture/Subresource：

- 使用同一个 D3D11 Device 创建 Video Processor。
- 将 BT.709 limited-range NV12 转换为 full-range BGRA。
- 输出到双缓冲 `DXGI_SWAP_EFFECT_FLIP_DISCARD` SwapChain。
- 支持 `ResizeBuffers`，尺寸变化后重建 Video Processor Enumerator。
- 创建、渲染和 resize 限制在宿主窗口线程。

## 运行

```powershell
.\build.cmd -Configuration Release
.\probe-media.cmd -Configuration Release -Display 0
.\benchmark-media.cmd -Configuration Release -Display 0 -Seconds 30 -BitRate 8000000
```

退出码 `77` 表示当前环境缺少交互桌面、D3D11 Video Processor 或系统 H.264 组件；其他非零退出码表示实现或驱动调用失败。

Benchmark 会显示一个 96×96 的颜色变化窗口，以稳定产生 Desktop Duplication 更新；资源增量从第 10 个编码帧后开始统计。

## 已知限制

- 当前仅在 NVIDIA RTX 4070 SUPER 上实测硬件路径；AMD、Intel 和混合显卡需要独立验收。
- 参考编码器仍包含一次 GPU→CPU 回读，这是无硬件编码器时的兼容性代价。
- 码率热更新和关键帧请求已完成 NVIDIA 实测；动态分辨率切换仍留到后续 ABR。
- 尚未加入 RTP 分包、WebRTC、网络抖动和丢包测试。
- 本轮执行了 30 秒持续测试，未执行两小时媒体 soak，不将短测结果冒充长期稳定性认证。
