using EzDesk.Client.Core.Native;

namespace EzDesk.Client.Core.Input;

public sealed class RemoteInputSession : IDisposable
{
    private readonly Guid sessionId;
    private readonly SafeInputHandle handle;

    private RemoteInputSession(Guid sessionId, SafeInputHandle handle)
    {
        this.sessionId = sessionId;
        this.handle = handle;
    }

    // Controller UI 与自动测试始终创建预览会话，不向运行 UI 的机器注入真实输入。
    public static RemoteInputSession CreatePreview(Guid sessionId) => Create(sessionId, enableSystemInjection: false);

    internal static unsafe RemoteInputSession Create(Guid sessionId, bool enableSystemInjection)
    {
        if (sessionId == Guid.Empty) throw new ArgumentException("会话 ID 不能为空。", nameof(sessionId));
        NativeInputSessionConfig config = default;
        config.StructSize = (uint)sizeof(NativeInputSessionConfig);
        sessionId.TryWriteBytes(new Span<byte>(config.SessionId, 16));
        config.EnableSystemInjection = enableSystemInjection ? 1u : 0u;
        nint nativeHandle = nint.Zero;
        ThrowIfFailed(NativeMethods.CreateInput(&config, &nativeHandle), "创建输入会话");
        return new RemoteInputSession(sessionId, new SafeInputHandle(nativeHandle));
    }

    public void GrantViewOnly() => ThrowIfFailed(NativeMethods.GrantInput(handle.DangerousGetHandle(), 1), "授予仅查看权限");
    public void GrantControl() => ThrowIfFailed(NativeMethods.GrantInput(handle.DangerousGetHandle(), 2), "授予控制权限");
    public void Revoke() => ThrowIfFailed(NativeMethods.RevokeInput(handle.DangerousGetHandle()), "撤销输入权限");

    public unsafe void Dispatch(RemoteInputEvent inputEvent, DateTimeOffset? now = null)
    {
        ArgumentNullException.ThrowIfNull(inputEvent);
        NativeInputEvent native = default;
        native.StructSize = (uint)sizeof(NativeInputEvent);
        sessionId.TryWriteBytes(new Span<byte>(native.SessionId, 16));
        native.Sequence = inputEvent.Sequence;
        native.ExpiresAtUnixMs = checked((ulong)inputEvent.ExpiresAt.ToUnixTimeMilliseconds());
        native.Type = (uint)inputEvent.Type;
        native.X = inputEvent.X;
        native.Y = inputEvent.Y;
        native.Data = inputEvent.Data;
        native.VirtualKey = inputEvent.VirtualKey;
        native.Pressed = inputEvent.Pressed ? (byte)1 : (byte)0;
        native.ExtendedKey = inputEvent.ExtendedKey ? (byte)1 : (byte)0;
        var nowUnixMs = checked((ulong)(now ?? DateTimeOffset.UtcNow).ToUnixTimeMilliseconds());
        ThrowIfFailed(NativeMethods.DispatchInput(handle.DangerousGetHandle(), &native, nowUnixMs), "分发远程输入");
    }

    public unsafe InputSessionInfo GetInfo()
    {
        NativeInputSessionInfo native = default;
        native.StructSize = (uint)sizeof(NativeInputSessionInfo);
        ThrowIfFailed(NativeMethods.GetInputInfo(handle.DangerousGetHandle(), &native), "读取输入会话状态");
        return new InputSessionInfo((InputPermissionState)native.State, native.EventsReceived,
            native.EventsInjected, native.EventsRejected, native.ReplayedEvents, native.ExpiredEvents);
    }

    public void Dispose() => handle.Dispose();

    private static void ThrowIfFailed(NativeStatus status, string operation)
    {
        if (status != NativeStatus.Ok)
            throw new NativeRuntimeException($"{operation}失败：{NativeRuntime.GetStatusMessage(status)}。");
    }
}
