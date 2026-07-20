# DXGI Desktop Duplication 学习说明

## 为什么选择 Desktop Duplication

Windows Desktop Duplication API 直接返回 D3D11 Texture，并附带脏区域、移动区域和鼠标元数据。它适合整屏远程桌面，也允许后续把 Texture 直接交给 GPU 颜色转换和硬件编码器。

参考：<https://learn.microsoft.com/windows/win32/direct3ddxgi/desktop-dup-api>

## 显示器枚举

枚举链路为：

```text
CreateDXGIFactory1
  -> IDXGIFactory1::EnumAdapters1
  -> IDXGIAdapter1::EnumOutputs
  -> IDXGIOutput::GetDesc
  -> IDXGIOutput1
```

当前 `display_index` 是一次枚举快照中的临时索引；`adapter_luid + output_index` 用于描述底层 GPU 输出。热插拔可能发生在查询数量和填充数组之间，所以 C# 封装最多重新枚举三次，绝不返回被截断的数组。

## 采集生命周期

```text
D3D11CreateDevice(selected adapter)
  -> IDXGIOutput1::DuplicateOutput
  -> AcquireNextFrame(timeout)
  -> IDXGIResource::QueryInterface(ID3D11Texture2D)
  -> 读取 FrameInfo / DirtyRects / MoveRects
  -> ReleaseFrame
```

`AcquireNextFrame` 成功后必须且只能调用一次 `ReleaseFrame`。EzDesk 使用 `CapturedFrame` RAII 对象持有这次租约，避免异常路径或提前返回造成遗漏。

## 状态处理

| 原生结果 | EzDesk 状态 | 上层动作 |
|---|---|---|
| `S_OK` | `ok` | 消费 Texture 和元数据 |
| `DXGI_ERROR_WAIT_TIMEOUT` | `timeout` | 正常继续等待，不重建 |
| `DXGI_ERROR_ACCESS_LOST` | `access_lost` | 释放 Session，重新枚举并创建 |
| `E_ACCESSDENIED` | `access_denied` | 检查交互会话和安全桌面 |
| `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE` | `device_busy` | 退避后重试，避免创建过多 Duplication |
| `DXGI_ERROR_UNSUPPORTED` | `not_supported` | 使用兼容采集路径或提示用户 |

## 旋转与坐标

桌面坐标可能包含负数，例如左侧副屏的 `desktop_left` 小于零。鼠标和窗口坐标必须保留有符号值。旋转屏幕的 Desktop Duplication Surface 仍需媒体管线根据 `DXGI_MODE_ROTATION` 做旋转处理，这部分在颜色转换阶段完成。

## 为什么 M1 不返回 CPU Bitmap

正式链路需要：

```text
DXGI Texture -> D3D11 Video Processor -> NV12 Texture -> Hardware Encoder
```

如果 M1 就把每帧复制回 CPU，后续很容易把低效接口固化进架构。当前仅在 `ezdesk_capture_smoke` 中做一次 GPU→CPU 回读并计算 FNV-1a 校验和，用来证明 Texture 内容真实可访问；生产路径不执行该拷贝。

## 线程规则

- 一个 Session 对应一个长期采集线程。
- 创建和 `AcquireNextFrame` 必须在相同线程。
- 每次只允许一个未释放帧。
- C# 使用 SafeHandle 防止采集调用期间并发 `Dispose` 释放句柄。
- 显示模式变化后放弃旧对象，不尝试复用失效 Duplication。

