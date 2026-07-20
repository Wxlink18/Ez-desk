# EzDesk 总体架构

## 进程边界

### 被控端

- `EzDesk.Agent.Service`：运行在 Session 0，负责启动、设备身份、会话进程编排和更新。
- `EzDesk.Agent.Session`：运行在交互用户会话，负责采集、编码、传输、输入和用户提示。
- 两者只通过带显式 ACL 的 Named Pipe 交换版本化消息。

M6 已实现该边界：Service 使用 WTS 用户令牌和 `CreateProcessAsUser` 启动普通权限 Worker。每次启动生成唯一 Pipe 与 HMAC secret，服务端同时核验内核报告的客户端 PID/Session；Worker 必须持续报告可见托盘状态。协议帧有版本、64 KiB payload 上限、correlation ID 和防重放序列号。

### 主控端

- `EzDesk.Controller`：C# WPF 外壳，负责页面、设备列表和会话状态。
- `ezdesk_native.dll`：C++ 媒体运行时，负责后续的 WebRTC、解码和 D3D11 渲染。
- 托管层通过稳定 C ABI 调用原生层，不直接暴露 STL、异常或原生内存所有权。

### 控制平面

- ASP.NET Core 模块化单体。
- HTTP API 负责身份、设备、策略和会话生命周期。
- WSS 只负责在线状态和 SDP/ICE 信令。
- 视频、音频和实时输入不经过 API 服务器。

## 媒体数据流

```text
DXGI Desktop Duplication
  -> D3D11 Texture
  -> NV12
  -> Media Foundation H.264 Encoder
  -> RTP/SRTP
  -> Media Foundation H.264 Decoder
  -> D3D11 SwapChain
```

### M3 传输分层

```text
EncodedFrame
  -> ezdesk_transport（H.264/RTP、NACK/PLI、乱序与统计）
  -> WebRTC Adapter（ICE、DTLS-SRTP、拥塞控制）
  -> Network
```

`UdpChannel` 只服务于 M3 的回环和受控 LAN 验证，不进入正式安全会话。该分层让硬件媒体管线不依赖具体 WebRTC SDK，同时保留浏览器互通和 TURN 回退目标。

M3.2 的反馈方向为 `RTCP -> SenderFeedbackController -> 编码线程控制邮箱 -> VideoEncoder`。发送历史只保存短期 RTP 包，不保存无限视频帧；PLI 有最小间隔，NACK 有批量、数量和时间上限。

M3.3 由 `WebRtcVideoSession` 适配 libdatachannel。C++ 头文件不暴露第三方类型，SDP/ICE 通过控制平面无关的数据结构传递；媒体 Track 接受 EzDesk 已包化 RTP，并在内部完成 DTLS-SRTP。这样 M5 接入 WSS 信令时无需修改媒体所有权模型。

## M5 身份与会话控制流

```text
P-256 设备私钥（Windows CNG）
  -> 一次性注册证明 / nonce challenge 签名
  -> 短期设备票据
  -> 被控端批准的 RemoteSession
  -> 会话绑定 WSS（SDP/ICE + 单调序列号）
  -> WebRTC P2P，失败时 Coturn REST 临时凭据回退
```

PostgreSQL 保存设备公钥、令牌摘要、challenge 消费状态和会话元数据。信令 Broker 不保存 SDP/ICE，媒体和输入永不经过控制平面。原生 WebRTC 配置直接消费控制平面签发的 TURN username/credential，并可强制 `relay_only` 做可复现验收。

## M4 输入控制流

```text
远端输入 DataChannel
  -> 版本/长度/字段校验
  -> 会话 ID + 单调序列号 + 5 秒过期上限
  -> InputSession 权限状态机
  -> 审计事件
  -> WindowsInputSink / SendInput
```

`InputSession` 不提供跳过授权的分发入口。仅查看和已撤销状态拒绝全部输入；撤销、断开与析构都会释放仍按下的键和鼠标按钮。Controller UI 只创建 `NullInputSink` 预览会话，真实系统注入只能由后续交互用户会话 Worker 在本地同意后启用。

系统音频使用 WASAPI Loopback、Opus 和独立 RTP Track。

## M7 音频、协作与多屏数据流

```text
WASAPI Loopback -> Opus -> WebRTC audio Track -----------+
DXGI -> H.264 -> WebRTC video Track ----------------------+-> DTLS-SRTP / TURN fallback
剪贴板/文件 -> EZCL 二进制帧 -> reliable DataChannel ----+
```

PeerConnection 同时保留音频与视频 Track，并只接受一条 label/protocol 均为 `ezdesk-control-v1` 的可靠二进制 DataChannel。DataChannel 业务载荷绑定会话 UUID 和严格递增序列号；剪贴板及文件永不经过控制平面或高权限 Service IPC。

显示选择使用 Adapter LUID + Output Index 稳定标识而非易变的枚举编号。网络统计先进入 AIMD，再由 `MediaAdaptationCoordinator` 联合决定视频码率、分辨率、帧率和 Opus 码率；分辨率降级立即执行，升级采用连续稳定样本迟滞。

### M2 媒体实现分层

```text
CapturedFrame (BGRA GPU Texture，DXGI 租约)
  -> D3D11ColorConverter
  -> Nv12Frame (三槽 GPU 纹理池租约)
  -> LatestFrameQueue (有界、满时丢最旧帧)
  -> VideoEncoder
       -> Adapter 匹配的异步硬件 H.264 MFT（优先）
       -> 同步参考 H.264 MFT（降级）
  -> EncodedFrame
  -> H264Decoder
  -> DecodedFrame (D3D11 NV12 Texture)
  -> D3D11VideoRenderer
  -> BGRA Flip SwapChain
```

- M2.1 使用 Windows 内置同步 H.264 MFT 建立确定性参考后端；该降级路径包含一次 NV12 GPU→CPU 回读。
- 解码器通过 `IMFDXGIDeviceManager` 输出 D3D11 Texture，避免解码结果再次复制到 CPU。
- M2.2 使用捕获 Device 的 Adapter LUID 枚举异步硬件 MFT，并通过 `MFCreateDXGISurfaceBuffer` 零回读提交 NV12 Texture。
- `VideoEncoder` 统一硬件优先、初始化降级和运行时故障降级；硬件 Benchmark 可禁止降级，避免误报软件性能。
- 渲染器用 D3D11 Video Processor 执行 NV12→BGRA，并提交双缓冲 Flip SwapChain。
- `Nv12Frame` 与 `DecodedFrame` 都是只能移动的租约对象，防止 GPU Surface 被意外复制或过早复用。

## DXGI 采集对象所有权

`DesktopDuplicationCapture`、`CapturedFrame` 与底层 `DuplicationState` 的关系如下：

```text
DesktopDuplicationCapture ----+
                              +--> shared DuplicationState --> IDXGIOutputDuplication
CapturedFrame ----------------+                         +--> ID3D11Device
        |
        +--> ID3D11Texture2D
```

- 每个采集对象同一时刻只能存在一个未释放帧。
- `CapturedFrame` 析构时调用 `ReleaseFrame`，不会依赖调用方手动配对。
- 帧共享底层状态，因此 Session 先销毁时帧租约仍然有效。
- 创建、采集和释放帧应位于同一采集线程。
- `DXGI_ERROR_ACCESS_LOST` 不在底层静默吞掉，由上层状态机重新枚举显示器并创建 Session。
- C ABI 只复制帧元数据；原生媒体管线内部直接传递 GPU Texture。只有兼容性参考编码后端包含显式回读。

## 依赖方向

```text
Controller UI -> Managed Interop -> C ABI -> Native Core
Agent Process -> Native Core
ControlPlane Endpoints -> Application Modules -> Domain
Infrastructure -> Application Interfaces
```

核心规则：平台实现依赖抽象，业务状态机不依赖 UI、数据库或具体媒体库。

## C ABI 规则

- 所有导出函数使用 `extern "C"` 和固定宽度整数。
- 所有结构体首字段为 `struct_size`，用于版本协商。
- C++ 异常不得穿越 ABI 边界。
- 分配内存的一方负责释放；M0 不导出跨边界动态内存。
- 字符串统一为 UTF-8，包含明确容量或固定长度。
- ABI 版本与产品版本分开管理。
