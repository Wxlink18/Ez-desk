using EzDesk.Client.Core.Native;

namespace EzDesk.Client.Core.Capture;

public sealed class DesktopCaptureSession : IDisposable
{
    private readonly SafeCaptureHandle handle;
    private readonly int ownerThreadId;
    private bool disposed;

    private DesktopCaptureSession(SafeCaptureHandle handle)
    {
        this.handle = handle;
        ownerThreadId = Environment.CurrentManagedThreadId;
    }

    public static unsafe DesktopCaptureSession Create(uint displayIndex)
    {
        NativeCaptureConfig config = new()
        {
            StructSize = (uint)sizeof(NativeCaptureConfig),
            DisplayIndex = displayIndex,
        };
        nint nativeHandle = nint.Zero;
        var status = NativeMethods.CreateCapture(&config, &nativeHandle);
        if (status != NativeStatus.Ok)
        {
            throw new NativeRuntimeException($"创建桌面采集会话失败：{NativeRuntime.GetStatusMessage(status)}。");
        }
        if (nativeHandle == nint.Zero)
        {
            throw new NativeRuntimeException("原生采集接口返回了空句柄。");
        }

        return new DesktopCaptureSession(new SafeCaptureHandle(nativeHandle));
    }

    public unsafe CaptureAttempt AcquireNextFrame(TimeSpan timeout)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        if (Environment.CurrentManagedThreadId != ownerThreadId)
        {
            throw new InvalidOperationException("DesktopCaptureSession 必须始终由创建它的采集线程调用。");
        }
        if (timeout <= TimeSpan.Zero || timeout.TotalMilliseconds > uint.MaxValue)
        {
            throw new ArgumentOutOfRangeException(nameof(timeout));
        }

        NativeCaptureFrameInfo frame = new()
        {
            StructSize = (uint)sizeof(NativeCaptureFrameInfo),
        };

        var addedReference = false;
        try
        {
            // DangerousAddRef 将“正在调用原生函数”计入 SafeHandle 生命周期，避免并发 Dispose 导致悬空指针。
            handle.DangerousAddRef(ref addedReference);
            var status = NativeMethods.AcquireNextFrame(
                handle.DangerousGetHandle(),
                checked((uint)Math.Ceiling(timeout.TotalMilliseconds)),
                &frame);

            return status switch
            {
                NativeStatus.Ok => new CaptureAttempt(CaptureAttemptStatus.Frame, ToFrameInfo(frame)),
                NativeStatus.Timeout => new CaptureAttempt(CaptureAttemptStatus.Timeout, null),
                NativeStatus.AccessLost => new CaptureAttempt(CaptureAttemptStatus.AccessLost, null),
                _ => throw new NativeRuntimeException(
                    $"采集桌面帧失败：{NativeRuntime.GetStatusMessage(status)}。"),
            };
        }
        finally
        {
            if (addedReference)
            {
                handle.DangerousRelease();
            }
        }
    }

    public void Dispose()
    {
        if (disposed)
        {
            return;
        }

        disposed = true;
        handle.Dispose();
    }

    private static CaptureFrameInfo ToFrameInfo(NativeCaptureFrameInfo frame) =>
        new(
            frame.Sequence,
            frame.AcquiredQpc,
            frame.PresentQpc,
            frame.MouseUpdateQpc,
            frame.QpcFrequency,
            frame.Width,
            frame.Height,
            frame.AccumulatedFrames,
            frame.DirtyRectCount,
            frame.MoveRectCount,
            frame.PointerShapeBytes,
            frame.PointerX,
            frame.PointerY,
            frame.PointerVisible != 0);
}
