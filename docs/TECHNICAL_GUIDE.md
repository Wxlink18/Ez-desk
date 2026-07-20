# EzDesk 总技术文档

> 文档版本：1.0  
> 对应产品版本：EzDesk 1.0.0 / Native ABI 1 / Control Plane Protocol 1  
> 目标平台：Windows 10/11 x64  
> 最后更新：2026-07-20

## 1. 文档目的

本文是 EzDesk 的总技术入口，用于：

- 理解远程桌面从采集、编解码、传输到输入注入的完整链路；
- 按源码顺序系统学习 C++、C#、Windows、多媒体和后端开发；
- 复现构建、测试、性能测试和发布验收；
- 支持架构评审、故障定位和后续工程演进；
- 明确当前工程已经验证的能力、产品化边界和后续演进方向。

本文描述的是仓库当前代码，而不是理想化设计。底层模块、协议、安全边界和自动化探针已经实现并完成验收；Controller 仍是工程型桌面入口，企业 SSO、正式代码签名、完整安装 UI 和大规模生产运维不属于当前 1.0 范围。

## 2. 项目摘要

EzDesk 是一套 Windows-first、可私有部署的轻量远程协助工程，主体由 C++23 和 C#/.NET 10 构成：

- C++ 负责低延迟路径：DXGI 桌面采集、D3D11 颜色转换与渲染、Media Foundation H.264、WASAPI、Opus、RTP/RTCP、WebRTC 和 Windows 输入注入；
- C# 负责产品与系统路径：WPF 控制端、Windows Service/交互会话 Worker、设备身份、会话控制、信令、权限、审计、指标和 PostgreSQL 持久化；
- C ABI 作为语言边界，避免将 C++ ABI、STL 容器或异常暴露给托管层；
- 控制面只负责身份、授权、会话生命周期和 SDP/ICE 信令，音视频与控制数据通过 P2P 或 TURN 转发，不穿过业务 API 服务。

核心设计原则是：低延迟数据面下沉至原生层，复杂业务与运维能力留在托管层；所有跨进程、跨网络和跨语言输入均执行版本、长度、身份、状态和重放校验。

## 3. 产品边界

### 3.1 目标能力

- Windows 桌面枚举与单显示器捕获；
- H.264 实时视频编码、RTP 传输、解码和 D3D11 显示；
- WebRTC P2P 连接与 TURN relay-only 退化路径；
- 远程鼠标、键盘输入以及查看/控制权限切换；
- 系统音频采集、Opus 编解码；
- 文本剪贴板和受限文件传输；
- 前台可见的受控端 Worker 与本地同意/撤销模型；
- 设备注册、挑战认证、短期票据、会话审批和信令；
- Viewer、Operator、Admin 三级管理权限；
- 防篡改审计、低基数 Prometheus 指标、健康检查；
- 可复现构建、测试、基准测试和发布包校验。

### 3.2 明确不做

- 绕过 UAC、安全桌面或 Ctrl+Alt+Delete；
- 隐藏托盘、静默监控或规避用户知情；
- 自研密码算法、自研视频编码器；
- 内核驱动、虚拟显示器、隐私屏和群控；
- macOS/Linux/Android 受控端；
- 4K 120 FPS、H.265/AV1 和游戏串流级优化；
- 以当前工程候选包冒充已完成商业认证的生产发行版。

## 4. 总体架构

```mermaid
flowchart LR
    subgraph Controller["控制端 Windows 进程"]
        UI["WPF Controller"]
        Managed["EzDesk.Client.Core"]
        Native["ezdesk_native C ABI"]
        Media["C++ 媒体/传输/输入模块"]
        UI --> Managed --> Native --> Media
    end

    subgraph Controlled["受控端 Windows 主机"]
        Service["Agent.Service\nSession 0 / LocalSystem"]
        Worker["Agent.Session\n交互用户会话"]
        Capture["DXGI + D3D11 + MF"]
        Service <-->|"ACL Named Pipe + HMAC"| Worker
        Worker --> Capture
    end

    subgraph Server["私有控制面"]
        API["ASP.NET Core API/WSS"]
        DB[("PostgreSQL")]
        OBS["Health / Metrics / Audit"]
        API --> DB
        API --> OBS
    end

    Controller <-->|"HTTPS/WSS：身份、会话、SDP/ICE"| Server
    Controlled <-->|"HTTPS/WSS：身份、会话、SDP/ICE"| Server
    Controller <-->|"WebRTC：SRTP/SCTP，必要时经 TURN"| Controlled
```

### 4.1 控制面与数据面分离

| 平面 | 承载内容 | 技术 | 设计原因 |
|---|---|---|---|
| 控制面 | 注册、认证、授权、会话、SDP/ICE、管理 | ASP.NET Core、WebSocket、EF Core、PostgreSQL | 易扩展、可审计、便于企业集成 |
| 媒体面 | H.264 视频、Opus 音频 | WebRTC、RTP/RTCP、SRTP | 避免服务器中转造成带宽和时延压力 |
| 控制数据面 | 输入、剪贴板、文件块 | SCTP DataChannel | 可靠、有序，并复用 DTLS 安全通道 |
| 本机管理面 | Service 与 Session Worker | Named Pipe | 隔离 Session 0 与交互桌面权限 |

## 5. 进程与权限模型

### 5.1 Agent.Service

Windows Service 运行于 Session 0，默认使用 LocalSystem。它只承担设备级职责：发现交互会话、启动和监督 Worker、保存机器级策略、处理更新与服务生命周期。它不直接捕获桌面，也不在 Session 0 注入用户输入。

### 5.2 Agent.Session

Worker 通过 `WTSQueryUserToken`/`CreateProcessAsUser` 一类 Windows 会话机制启动在普通交互用户会话中。桌面捕获、用户提示、托盘可见性、媒体会话和输入注入都应位于该进程，因为这些能力依赖当前用户桌面与会话权限。

### 5.3 本机 IPC

Service 与 Worker 使用具有限定 ACL 的 Named Pipe。协议版本为 1，单帧负载上限为 64 KiB，并包含类型、长度、序列和关联信息。安全校验包括：

1. Service 每次拉起 Worker 时生成 256 位随机 HMAC 秘密；
2. Worker 首次握手提交与启动上下文绑定的证明；
3. Service 从内核查询管道对端 PID 和 Windows Session ID，不信任消息自报字段；
4. 序列守卫拒绝重复、倒退或跨连接重放；
5. 版本、消息类型和长度不合法时立即失败并关闭连接。

Worker 崩溃由有界退避策略处理，避免无限快速重启形成 CPU/日志风暴。无人值守访问默认拒绝，只有显式策略批准后才允许进入相应会话状态。

## 6. 一次远程会话的完整流程

```mermaid
sequenceDiagram
    participant C as Controller
    participant S as Control Plane
    participant A as Agent.Session
    participant T as STUN/TURN

    A->>S: 一次性注册令牌 + P-256 公钥证明
    S-->>A: DeviceId
    A->>S: 请求随机挑战
    S-->>A: Nonce + ChallengeId
    A->>S: ECDSA 签名
    S-->>A: 短期设备 AccessToken
    C->>S: 创建 RemoteSession
    A->>S: 查询待审批会话
    A->>S: 用户同意并批准
    C->>S: 建立 WSS 信令
    A->>S: 建立 WSS 信令
    C<<->>S: 交换 SDP/ICE，不传媒体
    C->>T: ICE 连通性检查
    A->>T: ICE 连通性检查
    C<<->>A: P2P SRTP/SCTP；失败时 TURN 中继
    A-->>C: H.264 + Opus
    C-->>A: 输入/剪贴板/文件消息
    A->>S: 关闭或被管理员强制关闭会话
```

会话服务维护显式状态转换，只有目标设备能够查询并批准属于自己的待处理会话。信令信封包含 Session ID 与单调序列号，避免把另一会话的 SDP/ICE 消息注入当前连接。

## 7. C++ 原生核心

原生代码使用 C++23 和 CMake。公共代码遵循 RAII、值语义、`std::span`、固定宽度整数和显式状态返回；COM、D3D11 资源、帧租约、句柄和网络对象都由所有权类型管理。

### 7.1 模块划分

| 模块 | 职责 | 关键实现 |
|---|---|---|
| `ezdesk_core` | 运行时和版本 | 初始化、构建信息、ABI 基础 |
| `ezdesk_capture` | 显示器与桌面采集 | DXGI Output Duplication、显示稳定标识、热插拔恢复 |
| `ezdesk_media` | 视频颜色转换、编解码、渲染 | D3D11、Media Foundation、帧池与最新帧队列 |
| `ezdesk_transport` | RTP/RTCP、网络反馈、WebRTC | H.264 packetization、NACK/PLI、ICE/DTLS-SRTP/SCTP |
| `ezdesk_audio` | 系统音频和 Opus | WASAPI loopback、48 kHz stereo、FEC/PLC |
| `ezdesk_input` | 输入协议和注入 | 状态机、重放/过期检查、`SendInput` |
| `ezdesk_native` | 稳定 C ABI | 不透明句柄、P/Invoke 入口、错误边界 |

## 8. 桌面采集

### 8.1 显示器身份

显示器不能只用数组下标标识，因为插拔、分辨率变化或显卡切换会改变枚举顺序。EzDesk 使用 `Adapter LUID + Output Index` 作为会话内稳定身份，同时保留设备名、适配器名、桌面坐标、尺寸和旋转信息供 UI 展示。

### 8.2 DXGI Output Duplication

采集器创建 D3D11 Device，并针对目标输出创建 `IDXGIOutputDuplication`。`AcquireNextFrame` 返回的 GPU 纹理由 move-only `CapturedFrame` 租约持有；租约析构时执行 `ReleaseFrame`，因此异常、提前返回和队列丢帧都不会泄漏 DXGI 帧所有权。

共享 `DuplicationState` 解决了一个常见生命周期问题：帧可能晚于采集器局部调用返回，但仍必须准确释放对应 duplication 对象。

重要状态：

- `timeout`：本周期没有桌面更新，不等同于故障；
- `access_lost`：显示模式切换、锁屏或驱动重置导致 duplication 失效，需要重建；
- `device_busy`：下游仍持有有限资源，应丢帧而不是无界等待；
- `gpu_failure`：记录 HRESULT 和阶段，交由上层决定重试或终止。

## 9. 视频管线

```text
DXGI Desktop Duplication
  -> D3D11 BGRA GPU Texture
  -> D3D11 Video Processor（BT.709 limited）
  -> 三槽 NV12 Texture Pool
  -> LatestFrameQueue（有界、丢最旧帧）
  -> Media Foundation H.264 Encoder
  -> H.264 RTP Packetizer
  -> WebRTC SRTP
  -> H.264 Depacketizer / Decoder
  -> D3D11 Flip-Discard SwapChain
```

### 9.1 BGRA 到 NV12

`D3D11ColorConverter` 只接受 BGRA 输入和偶数宽高，使用视频处理器在 GPU 上转换为 BT.709 limited-range NV12。转换器维护 3 个输出纹理槽：编码器持有租约时槽位不可复用；全部占用则返回 `would_block`，采集线程不会堆积内存。

### 9.2 最新帧优先

实时桌面的正确目标不是“每一帧都送达”，而是“用户看到尽可能新的帧”。`LatestFrameQueue` 是有界队列，满时丢弃最旧帧。该策略把拥塞转化为可控的画面跳帧，而不是不断增长的端到端时延。

### 9.3 H.264 编码

硬件路径通过 Media Foundation `MFTEnum2` 枚举 H.264 Encoder MFT，并优先选择与捕获 D3D11 适配器匹配、支持 DXGI surface 输入的异步编码器。编码器处理 MFT 事件和有界等待，在输出完成前保持 NV12 租约，避免 GPU 纹理被提前覆盖。

工程保留参考后端用于确定性测试和兼容性降级；参考路径可能包含 GPU 到 CPU readback，不代表生产性能路径。编码封装统一输出时间戳、关键帧标志与字节数据，上层不依赖具体 MFT 实现。

### 9.4 解码与渲染

接收端重组 H.264 access unit，经解码后送入 D3D11 渲染器。渲染使用 Flip-Discard SwapChain，减少传统 blit 模型的额外复制。窗口尺寸变化、设备丢失和颜色空间不匹配均作为显式状态处理。

## 10. 网络传输与 WebRTC

### 10.1 RTP/RTCP

`ezdesk_transport` 实现 RTP 头序列化、H.264 单 NAL/FU-A 分片与重组，以及发送历史缓存。RTCP 和反馈链路统计：

- 丢包率与累计丢包；
- 抖动；
- RTT；
- NACK 重传请求；
- PLI 关键帧请求。

测试使用确定性网络损伤器注入丢包、乱序、延迟与抖动，以验证 packetizer、depacketizer、重传和自适应逻辑，而不依赖不稳定的真实网络。

### 10.2 WebRTC 安全传输

项目固定使用 libdatachannel v0.24.3，并由其建立 ICE、DTLS-SRTP 和 SCTP。媒体经 SRTP/SRTCP 保护，控制消息经可靠 DataChannel 传输。STUN 用于发现可达路径；直连失败时使用 TURN，且有 relay-only 自动化探针验证中继路径。

EzDesk 没有自行实现密钥交换或加密算法。业务层只管理短期凭证、会话绑定和信令授权。

### 10.3 DataChannel 约束

控制数据只使用一个约定通道：

- label：`ezdesk-control-v1`；
- protocol：`ezdesk-control-v1`；
- 单消息最大 256 KiB；
- 每条业务消息包含协议版本、Session UUID、消息类型和单调序列号；
- 解码前先检查魔数、版本、总长度和类型，再读取负载。

### 10.4 自适应码率

自适应控制器综合丢包、RTT、抖动、NACK/PLI 和发送队列压力，使用类似 AIMD 的策略：拥塞时快速降码率，恢复时谨慎递增。视频和音频采用联合档位，避免视频独占带宽导致语音不可用。

| 网络状态 | 视频目标 | 帧率上限 | 音频目标 |
|---|---:|---:|---:|
| 严重拥塞 | 基准码率的 1/2 | 15 FPS | 48 kbit/s |
| 一般拥塞 | 基准码率的 3/4 | 30 FPS | 64 kbit/s |
| 稳定 | 基准码率 | 60 FPS | 96 kbit/s |

升级需要连续稳定样本，当前策略使用 5 个样本迟滞，防止网络临界点上频繁震荡。

## 11. 音频链路

系统声音通过事件驱动的 WASAPI loopback 捕获，统一转换为 Opus 期望格式：48 kHz、双声道、每包 20 ms（960 samples/channel）。Opus 支持运行时码率调整、FEC 和丢包隐藏 PLC。

音频测试既覆盖编码后可解码为 1920 个交错样本，也覆盖无播放设备或当前无系统声音时的可诊断状态。自动化环境没有实际播放内容时，不能把“端点初始化成功”误写为“已采集到真实声音”。

## 12. 远程输入

输入消息分为鼠标移动、鼠标按键、滚轮和键盘。接收端不是收到字节后直接调用 `SendInput`，而是经过以下防线：

1. C ABI/线协议结构大小和版本检查；
2. Session ID 必须与当前会话一致；
3. 序列号必须严格递增；
4. 事件时间戳默认不得超过 5 秒有效期；
5. 状态机必须处于 `Controlling`；
6. 用户撤销、只读或会话关闭后立即拒绝；
7. 注入结果写入结构化审计/日志。

状态机为：`AwaitingConsent -> ViewOnly/Controlling -> Revoked -> Closed`。权限变化是显式事件，而不是 UI 中的一个布尔值。项目不尝试绕过 Windows 安全桌面和完整性级别限制。

## 13. 协作能力

### 13.1 文本剪贴板

剪贴板消息包含版本、Session ID、Origin ID、序列、时间戳、UTF-8 文本和 SHA-256。策略限制 UTF-8 字节数，拒绝错误会话、未知来源、过期、重复和哈希不匹配消息；Origin ID 与内容摘要用于抑制双方反复回写造成的回声循环。

`TextClipboardMonitor` 提供 Windows 剪贴板监视能力，但协作消息应接入会话级 DataChannel，而不是通过 Service IPC 中转。当前代码完成了监视、协议和策略组件，产品 UI 的完整联动仍属于集成层工作。

### 13.2 文件传输

发送端拒绝目录和 reparse point；接收端执行路径规范化和根目录约束，不覆盖现有文件。默认块大小为 64 KiB，允许范围 16–192 KiB，为 256 KiB DataChannel 上限预留协议头和摘要空间。

传输过程包含 manifest、chunk、complete、cancel 消息；每块与完整文件均校验 SHA-256。临时数据写入 `.part`，支持按已确认块恢复，只有整文件验证成功后才能完成交付。

## 14. C ABI 与 C# 互操作

`ezdesk_native.dll` 是 C++ 与 C# 的稳定边界：

- 使用 `extern "C"` 和固定调用约定；
- 仅暴露固定宽度整数、POD 结构、不透明句柄和 UTF-8 缓冲区；
- 所有可扩展结构首字段为 `struct_size`；
- ABI 版本独立于产品版本，当前为 1；
- 不跨边界传递 STL、COM 对象、C++ 异常或所有权不清的裸指针；
- 所有导出函数为 `noexcept`，异常在 DLL 内转换为状态码；
- C# 使用 `SafeHandle` 和 `IDisposable` 确保原生资源释放。

状态码覆盖参数错误、ABI 不兼容、缓冲区不足、超时、访问丢失、GPU 失败、非法状态、过期、重放、错误会话和输入注入失败。调用方必须按类别处理，不应把所有非零结果统一成“未知错误”。

## 15. 控制面后端

控制面是 ASP.NET Core 模块化单体。当前规模下，单体让事务、迁移、调试和部署保持简单；模块间仍通过明确服务边界组织，未来可以按身份、会话、信令和管理域拆分。

### 15.1 主要模块

| 模块 | 职责 |
|---|---|
| Security | 注册令牌、P-256 设备身份、挑战认证、短期设备票据、操作员鉴权 |
| Sessions | 会话创建、审批、关闭和 TURN 临时凭证 |
| Signaling | 经过会话授权的 WebSocket SDP/ICE 转发 |
| Administration | 操作员、设备、会话管理和审计查询 |
| Data | EF Core 模型、PostgreSQL/InMemory provider、迁移 |
| Observability | 健康检查、关联 ID、Prometheus 文本指标 |

### 15.2 设备身份

设备本地生成 CNG P-256 密钥，私钥不上传。首次注册需要一次性、短有效期令牌，并对注册上下文签名。后续认证采用 nonce challenge：服务端保存一次性挑战，设备用私钥签名，验证后签发短期设备 AccessToken。挑战消费、过期和签名验证可防止静态密钥在网络中反复使用。

### 15.3 操作员权限

操作员通过 `EzDesk-Admin` 请求头提交 256 位 API Key。服务端只保存经 pepper 的 HMAC 摘要，明文密钥只在创建时返回一次。

| 角色 | 权限 |
|---|---|
| Viewer | 查询操作员、设备、会话和审计 |
| Operator | Viewer 权限 + 启停设备 + 强制关闭会话 |
| Admin | Operator 权限 + 创建、启停其他操作员 |

系统禁止管理员禁用自己，避免误操作导致管理面完全失联。Bootstrap Key 仅用于初始化首个管理员和灾难恢复，不应作为日常管理凭证。

### 15.4 API 摘要

| 类别 | 代表端点 |
|---|---|
| 注册认证 | `POST /api/v1/bootstrap/registration-tokens`、`/devices/register`、`/devices/{id}/challenges`、`/devices/{id}/authenticate` |
| 会话 | `POST /api/v1/sessions`、`GET /sessions/pending`、`POST /sessions/{id}/approve`、`POST /sessions/{id}/close` |
| TURN | `GET /api/v1/sessions/{id}/turn-credentials` |
| 管理 | `/api/v1/admin/operators`、`/devices`、`/sessions`、`/audit` |
| 运维 | `/health/live`、`/health/ready`、`/metrics`、系统信息端点 |

实际请求/响应字段以 `Contracts` 和 Endpoint 源码为准。所有管理拒绝也进入审计，日志只保留认证摘要，不记录 API Key 明文。

## 16. 数据模型与一致性

控制面核心实体包括 Device、RegistrationToken、DeviceChallenge、RemoteSession、Operator 和 AuditEvent。EF Core 迁移保存在源码中；生产使用 PostgreSQL，集成测试可使用 InMemory provider。

关键一致性规则：

- 一次性令牌和挑战只能成功消费一次；
- 被禁用设备不能继续认证或批准会话；
- 只有指定受控设备可看到和批准其待处理会话；
- 已关闭/过期会话不能恢复到活动状态；
- TURN 凭证与会话和过期时间绑定；
- 管理变更和拒绝事件必须产生审计记录。

## 17. 安全设计

### 17.1 信任边界

| 边界 | 主要威胁 | 控制措施 |
|---|---|---|
| Internet -> Control Plane | 伪造设备、盗用管理权限、重放 | TLS、P-256 challenge、短期票据、RBAC、序列和过期检查 |
| Peer -> DataChannel | 畸形输入、跨会话消息、超大负载 | DTLS、Session ID、版本、长度、序列、状态机 |
| Service -> Worker | 权限提升、伪造 Worker | Pipe ACL、随机 HMAC、内核 PID/Session 校验 |
| GPU/Codec -> Native Core | 驱动失败、资源泄漏、阻塞 | RAII、有界等待、显式 HRESULT/状态、恢复路径 |
| File -> Local Disk | 路径穿越、覆盖、链接逃逸 | 根目录约束、拒绝 reparse、无覆盖、摘要和 `.part` |
| Build -> Release | 秘密泄露、依赖不明、包被替换 | 文件清单、SHA-256、SBOM、路径约束、可选 Authenticode |

### 17.2 审计完整性

审计记录使用版本化 HMAC 完整性标签。v2 覆盖事件 ID、时间、主体、动作、目标、结果、Correlation ID、来源 IP 和详情。查询接口会重新验证标签并返回 `IntegrityValid`，从而发现数据库中的离线篡改。HMAC 不能阻止拥有服务密钥的管理员重签，因此它是篡改检测机制，不是不可否认签名。

### 17.3 秘密管理

仓库和发布包不得包含私钥、真实 API Key、数据库口令或 TURN 长期密钥。开发配置只能使用占位值；生产秘密应从受控环境变量或秘密管理系统注入。日志必须对票据、Authorization、API Key 和签名材料脱敏。

## 18. 并发、背压与资源生命周期

实时系统最危险的问题通常不是单次算法速度，而是生产者快于消费者后形成无界积压。EzDesk 的统一策略是：

- 帧队列有界并保留最新帧；
- NV12 纹理池固定为 3 槽；
- MFT、IPC、网络和进程停止均使用有界等待；
- DataChannel 单消息、IPC 帧、剪贴板和文件块均有硬上限；
- 编码纹理以租约跨异步边界持有；
- COM、HANDLE、socket 和 native handle 使用 RAII/SafeHandle；
- Worker 重启和网络恢复采用退避，不使用忙循环。

这套约束使内存、句柄和端到端延迟在异常网络或慢编码器下仍保持可预测。

## 19. 可观测性与故障恢复

### 19.1 日志

日志应包含时间、阶段、Session/Device/Correlation ID、状态码和必要的原生错误信息，但不得包含秘密。PowerShell 探针将完整输出保存至 `artifacts/logs`，便于把“测试通过”追溯到原始证据。

### 19.2 指标

控制面导出固定、低基数 Prometheus 指标：

- `ezdesk_http_requests_total`；
- `ezdesk_http_request_failures_total`；
- `ezdesk_authorization_denied_total`；
- `ezdesk_audit_events_total`；
- `ezdesk_http_request_duration_seconds_total`。

不以 Device ID、Session ID、IP 或 URL 原始值作为高基数 label。

### 19.3 恢复策略

- DXGI `ACCESS_LOST`：释放旧 duplication，重新枚举并按稳定显示身份恢复；
- GPU/MFT 失败：记录阶段，重建组件或切换参考后端；
- 网络抖动：NACK/PLI、关键帧、AIMD 降档和 TURN 退化；
- Worker 崩溃：Service 有界退避重启；
- WebSocket 断线：重新认证会话并恢复信令，旧序列不可复用；
- 文件中断：保留受控 `.part` 和已确认块信息，校验后续传。

## 20. 构建与依赖

### 20.1 环境

- Windows 10/11 x64；
- Visual Studio 2022 C++ Build Tools 与 Windows SDK；
- .NET SDK 10；
- CMake；
- PowerShell 7（Windows PowerShell 也可执行主要脚本）；
- Docker（启动 PostgreSQL/TURN 集成环境时使用）。

第三方关键依赖固定版本，包括 libdatachannel v0.24.3、Mbed TLS 3.6.6、Opus 1.6。`bootstrap.ps1` 负责准备依赖，构建与中间产物分别进入 `artifacts` 和 `build`。

### 20.2 常用命令

```powershell
# 准备第三方依赖
.\scripts\bootstrap.ps1

# Release 全量构建
.\scripts\build.ps1 -Configuration Release

# 全量自动化测试
.\scripts\test.ps1 -Configuration Release

# 分层探针
.\scripts\probe-media.ps1 -Configuration Release
.\scripts\probe-transport.ps1 -Configuration Release
.\scripts\probe-input.ps1 -Configuration Release
.\scripts\probe-agent.ps1 -Configuration Release
.\scripts\probe-control-plane.ps1 -Configuration Release
.\scripts\probe-m7.ps1 -Configuration Release
.\scripts\probe-m8.ps1 -Configuration Release
.\scripts\probe-m9.ps1 -Configuration Release

# 生成并验证发布包
.\scripts\publish-release.ps1 -Configuration Release
.\scripts\verify-release.ps1 -Configuration Release
```

具体参数和前置条件以 [DEVELOPMENT.md](DEVELOPMENT.md) 与 [RELEASE.md](RELEASE.md) 为准。

## 21. 测试策略与验收结果

### 21.1 测试分层

| 层级 | 代表测试 | 关注点 |
|---|---|---|
| Native unit/smoke | 12 个 CTest 用例 | ABI、采集、队列、输入、RTP/RTCP、音频、WebRTC |
| Managed smoke | `EzDesk.Managed.SmokeTests` | P/Invoke、SafeHandle、控制面客户端 |
| Agent tests | `EzDesk.Agent.Core.Tests` | IPC、HMAC、序列、重启策略、协作协议 |
| Server integration | `EzDesk.ControlPlane.IntegrationTests` | 身份、会话、RBAC、审计、指标、数据库 |
| Stage probes | M0–M9 PowerShell 脚本 | 跨模块真实进程、P2P/TURN、发布与性能 |

### 21.2 已验收基线

最终 Release 构建为 0 warning、0 error，原生测试 12/12 通过，Managed/Native ABI 均报告 1.0.0，Agent IPC 与控制面 M8 集成探针通过。

M7 协作与 WebRTC 验收：

- P2P 和 TURN relay-only 均传送 8 个 H.264 RTP 包，共 6021 bytes；
- Opus 181 bytes 成功解码为 1920 个交错样本；
- DataChannel 50,000 bytes 往返逐字节一致。

M9 在 RTX 4070 SUPER、2560×1440、8 Mbit/s、5 秒基准中的结果：

| 指标 | 结果 |
|---|---:|
| 编码器 | NVIDIA H.264 Encoder MFT |
| 硬件 / 零复制路径 | 是 / 是 |
| 捕获 / 编码帧 | 300 / 300 |
| 实际吞吐 | 59.27 FPS |
| BGRA -> NV12 p95 | 0.04 ms |
| 编码 p95 | 14.39 ms |
| Present -> Encoded p95 | 27.90 ms |
| Capture Present -> Acquire p95 | 0.10 ms |
| Working Set 增量 | 4,915,200 bytes |
| Handle 增量 | 2 |
| 采集恢复次数 | 0 |

这些数字是指定机器和 5 秒窗口的工程证据，不应外推为所有硬件、网络和长稳场景的 SLA。完整证据见 `artifacts/logs/m9-release-final-Release-20260719.log`、`m9-capture-benchmark-Release-20260719-211833.log` 和 `m9-media-benchmark-Release-20260719-211838.log`。

## 22. 发布与部署

发布目录包含 Agent、Controller、Control Plane、部署脚本、文档、许可证、第三方声明、SBOM、文件 manifest 与 `SHA256SUMS`。发布脚本只允许在 `artifacts/release` 下生成输出，并拒绝把秘密文件或越界路径打包。

Windows Agent 服务名固定为 `EzDeskAgent`，安装脚本配置 LocalSystem 和有界故障恢复；卸载脚本只删除该服务，不递归删除用户目录。开发候选包默认 `signed=false`；只有提供有效 Authenticode 证书指纹并完成 SHA-256/RFC 3161 签名后，才能称为正式签名包。

每次重新发布都会改变归档摘要，因此交付时应从同批次 `SHA256SUMS` 读取哈希，不要在文档中长期硬编码 zip 摘要。

## 23. 当前完成度与技术债

### 23.1 已完成并有自动化证据

- C++ 捕获、转换、硬件 H.264、渲染、音频、RTP/RTCP、WebRTC 和输入组件；
- C ABI 与 C# 封装；
- Service/Worker IPC、安全握手和监督策略；
- 控制面身份、会话、信令、TURN、RBAC、审计、指标和迁移；
- 剪贴板/文件协议与安全策略；
- P2P、TURN、DataChannel、性能和发布探针。

### 23.2 工程候选版仍需产品化的部分

- 将媒体、输入和协作组件完整编排进 Controller/Agent 的最终用户会话 UI；
- 真实多机、多 NAT、弱网和 8–24 小时长稳压测；
- 企业 IdP/SSO、证书轮换、集中秘密管理和审计外送；
- 正式安装器 UI、自动升级回滚、代码签名与发布流水线；
- 可访问性、多语言、崩溃收集和生产支持流程；
- 更多显卡、混合 GPU、RDP 会话、锁屏/解锁和显示热插拔兼容矩阵。

对外说明时应准确表述为“完成核心链路和工程化验证的 1.0 候选版”，不能将其描述为已经过大规模商业部署验证的产品。

## 24. 源码阅读路线

建议按照数据从外到内、再从底到上的顺序阅读。

### 第一阶段：项目边界和构建

1. [`README.md`](../README.md)：项目入口和命令；
2. [`PRODUCT.md`](PRODUCT.md)：需求与非目标；
3. [`ARCHITECTURE.md`](ARCHITECTURE.md)：组件和 ADR；
4. [`scripts/build.ps1`](../scripts/build.ps1)、[`scripts/test.ps1`](../scripts/test.ps1)：构建与验收编排。

### 第二阶段：C++ 与跨语言边界

1. [`ezdesk_native.h`](../src/native/ezdesk_native/include/ezdesk_native.h)：先理解 ABI 契约；
2. [`ezdesk_native.cpp`](../src/native/ezdesk_native/src/ezdesk_native.cpp)：异常到状态码、句柄包装；
3. [`NativeMethods.cs`](../src/managed/EzDesk.Client.Core/Native/NativeMethods.cs)：P/Invoke 对应关系；
4. [`SafeCaptureHandle.cs`](../src/managed/EzDesk.Client.Core/Capture/SafeCaptureHandle.cs) 与 [`SafeInputHandle.cs`](../src/managed/EzDesk.Client.Core/Input/SafeInputHandle.cs)：托管资源所有权。

### 第三阶段：视频主链路

1. [`desktop_duplication_capture.cpp`](../src/native/ezdesk_capture/src/desktop_duplication_capture.cpp)；
2. [`d3d11_color_converter.cpp`](../src/native/ezdesk_media/src/d3d11_color_converter.cpp)；
3. [`latest_frame_queue.hpp`](../src/native/ezdesk_media/include/ezdesk/media/latest_frame_queue.hpp)；
4. [`hardware_h264_encoder.cpp`](../src/native/ezdesk_media/src/hardware_h264_encoder.cpp)；
5. [`h264_rtp.cpp`](../src/native/ezdesk_transport/src/h264_rtp.cpp)；
6. [`d3d11_video_renderer.cpp`](../src/native/ezdesk_media/src/d3d11_video_renderer.cpp)。

阅读时重点追踪“谁创建、谁持有、何时释放”以及队列满、设备丢失和编码超时的行为。

### 第四阶段：网络、音频和输入

1. [`webrtc_session.cpp`](../src/native/ezdesk_transport/src/webrtc_session.cpp)；
2. [`rtcp.cpp`](../src/native/ezdesk_transport/src/rtcp.cpp) 与 [`sender_feedback.cpp`](../src/native/ezdesk_transport/src/sender_feedback.cpp)；
3. [`adaptive_controller.cpp`](../src/native/ezdesk_transport/src/adaptive_controller.cpp)；
4. [`wasapi_loopback_capture.cpp`](../src/native/ezdesk_audio/src/wasapi_loopback_capture.cpp) 与 [`opus_codec.cpp`](../src/native/ezdesk_audio/src/opus_codec.cpp)；
5. [`input_session.cpp`](../src/native/ezdesk_input/src/input_session.cpp) 与 [`windows_input_sink.cpp`](../src/native/ezdesk_input/src/windows_input_sink.cpp)。

### 第五阶段：Agent 和后端

1. [`AgentProtocol.cs`](../src/managed/EzDesk.Agent.Core/Ipc/AgentProtocol.cs) 与 [`WorkerProof.cs`](../src/managed/EzDesk.Agent.Core/Ipc/WorkerProof.cs)；
2. [`AgentServiceWorker.cs`](../src/managed/EzDesk.Agent.Service/AgentServiceWorker.cs) 与 [`WorkerProcessLauncher.cs`](../src/managed/EzDesk.Agent.Service/WorkerProcessLauncher.cs)；
3. [`Program.cs`](../src/server/EzDesk.ControlPlane/Program.cs)；
4. [`DeviceIdentityService.cs`](../src/server/EzDesk.ControlPlane/Security/DeviceIdentityService.cs)；
5. [`RemoteSessionService.cs`](../src/server/EzDesk.ControlPlane/Sessions/RemoteSessionService.cs)；
6. [`SignalingBroker.cs`](../src/server/EzDesk.ControlPlane/Signaling/SignalingBroker.cs)；
7. [`AdministrationService.cs`](../src/server/EzDesk.ControlPlane/Administration/AdministrationService.cs) 与 [`AuditService.cs`](../src/server/EzDesk.ControlPlane/Administration/AuditService.cs)。

最后阅读相邻测试；测试比 UI 更直接地展示协议不变量、失败分支和验收意图。

## 25. 技术研读路线

### 25.1 C++ 主线

- RAII、move-only 类型、智能指针和 `std::span`；
- COM 引用计数、HRESULT 与线程模型；
- D3D11 texture、DXGI duplication、GPU/CPU 同步；
- Media Foundation MFT、异步事件和零复制；
- RTP 序列、时间戳、FU-A、RTCP 反馈；
- C ABI 稳定性、错误边界和内存所有权。

### 25.2 C# 主线

- P/Invoke、结构布局、SafeHandle 和异步取消；
- Windows Service、用户 Session 与 Named Pipe；
- ASP.NET Core middleware、Minimal API、WebSocket；
- EF Core 建模、迁移、事务和 PostgreSQL；
- 密钥摘要、挑战认证、RBAC 和审计；
- 集成测试、依赖注入、`TimeProvider` 和可测试性。

### 25.3 音视频与后端主线

- 像素格式、色彩空间、帧率、码率与关键帧；
- 实时系统中的背压、丢帧和尾延迟；
- Opus 帧、FEC/PLC 与音视频带宽协调；
- ICE/STUN/TURN、DTLS-SRTP、SCTP；
- 控制面/数据面分离、短期凭证和会话状态机；
- 指标基数、结构化日志、审计完整性和发布供应链。

## 26. 设计问答与项目摘要

### 26.1 项目摘要

> 我实现了一套 Windows-first 的轻量远程协助工程。C++23 负责 DXGI/D3D11 桌面采集、Media Foundation H.264、WASAPI/Opus、RTP/RTCP、WebRTC 和输入注入，C#/.NET 10 负责 WPF、Windows Service、设备身份、会话信令、RBAC、审计和 PostgreSQL。架构上把控制面与媒体数据面分离，通过固定 C ABI 连接 C++ 与 C#，并重点解决了 GPU 资源生命周期、实时背压、跨会话重放、Service/Worker 权限隔离以及 P2P/TURN 退化。Release 探针在 1440p 下达到约 59 FPS，Present 到编码完成 p95 约 27.9 ms。

### 26.2 常见设计问题

**为什么不全部使用 C#？**  
Windows 桌面采集、D3D11 texture、MFT 与实时网络需要精确控制资源生命周期、复制次数和等待行为，C++ 更自然；控制面和桌面业务更适合 C# 的开发效率。C ABI 将二者风险隔离。

**为什么队列满时丢旧帧？**  
远程桌面关注新鲜度而非逐帧完整性。积压旧帧会持续增加操控反馈延迟；丢旧帧可以让延迟有界。

**什么叫零复制？**  
这里指主要硬件路径让 DXGI/D3D11 纹理经 GPU 颜色转换后直接以 DXGI surface 交给硬件 MFT，避免每帧读回 CPU。协议封装和编码输出仍然会有必要的内存操作，不能笼统声称全链路零拷贝。

**Service 为什么不能直接抓桌面？**  
Service 位于 Session 0，与交互用户桌面隔离。捕获和输入必须运行在目标用户 Session 中，因此使用可见 Worker，并通过受保护的 Named Pipe 让 Service 做监督。

**TURN 和控制面是什么关系？**  
控制面只签发短期 TURN 凭证并交换 ICE 信息；TURN 在 P2P 失败时中继加密媒体包，业务 API 不解码或转发音视频。

**如何避免远程输入被重放？**  
传输层有 DTLS，业务层继续绑定 Session ID、单调序列、短时间窗、权限状态和用户撤销状态。任一条件不满足就拒绝。

**项目最大的工程取舍？**  
1.0 选择 Windows-only 和模块化单体，集中完成可验证的媒体链路与安全边界；没有同时扩展跨平台、内核驱动和微服务，从而把复杂度控制在可解释、可测试的范围内。

### 26.3 工程亮点摘要

- 使用 C++23、DXGI/D3D11 和 Media Foundation 构建 Windows 远程桌面视频链路，实现 BGRA->NV12 GPU 转换、硬件 H.264、RTP/RTCP 与有界最新帧队列；1440p/8 Mbit/s 基准达到 59.27 FPS，Present->Encoded p95 27.90 ms。
- 基于 libdatachannel 实现 ICE/DTLS-SRTP/SCTP 传输，完成 P2P 与 TURN relay-only 自动化验收，并基于丢包、RTT、NACK/PLI 设计联合音视频 AIMD 降级策略。
- 设计稳定 C ABI 与 C# SafeHandle 封装，隔离 C++ 异常/所有权；实现 Session 0 Service 与交互 Worker 的 ACL Named Pipe、256 位 HMAC 启动证明和 PID/Session 内核校验。
- 使用 ASP.NET Core、EF Core 和 PostgreSQL 实现 P-256 设备挑战认证、短期票据、会话审批、WSS 信令、三级 RBAC、HMAC 防篡改审计与低基数 Prometheus 指标。

引用性能数字时必须保留测试条件，并确保结果能够从源码、脚本和原始日志中复现。

## 27. 文档索引

- [PRODUCT.md](PRODUCT.md)：产品范围与验收定义；
- [ARCHITECTURE.md](ARCHITECTURE.md)：总体架构与设计决策；
- [DEVELOPMENT.md](DEVELOPMENT.md)：开发环境、构建和编码规范；
- [MEDIA_PIPELINE.md](MEDIA_PIPELINE.md)：视频采集、转换、编解码和渲染；
- [TRANSPORT.md](TRANSPORT.md)：RTP/RTCP、网络统计与 WebRTC；
- [INPUT_CONTROL.md](INPUT_CONTROL.md)：输入协议和状态机；
- [AGENT_RUNTIME.md](AGENT_RUNTIME.md)：Service/Worker 与 IPC；
- [CONTROL_PLANE.md](CONTROL_PLANE.md)：设备身份、会话和信令；
- [AUDIO_AND_COLLABORATION.md](AUDIO_AND_COLLABORATION.md)：音频、剪贴板和文件；
- [ADMINISTRATION.md](ADMINISTRATION.md)：RBAC、审计与指标；
- [THREAT_MODEL.md](THREAT_MODEL.md)：威胁模型和安全不变量；
- [RELEASE.md](RELEASE.md)：打包、签名、安装和校验；
- [`docs/acceptance`](acceptance)：各里程碑验收记录。

## 28. 结论

EzDesk 的核心价值不只是“能远程看到桌面”，而是展示了一个跨 C++、C#、Windows 多媒体、实时网络和企业后端的完整工程方法：把权限与进程边界画清楚，把热路径资源做成有界生命周期，把不可信输入变成可验证协议，把性能结论绑定到自动化证据，并诚实区分底层能力完成与商业产品化完成。

学习本项目时，建议始终围绕四个问题追踪代码：数据从哪里来、由谁拥有、拥塞或失败时如何退化、跨越信任边界时验证了什么。能够结合源码、测试和日志回答这四个问题，就已经具备深入讲解该项目的基础。
