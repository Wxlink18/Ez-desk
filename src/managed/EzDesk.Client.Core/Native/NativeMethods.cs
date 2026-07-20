using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

namespace EzDesk.Client.Core.Native;

internal enum NativeStatus : int
{
    Ok = 0,
    InvalidArgument = 1,
    AbiMismatch = 2,
    InternalError = 3,
    BufferTooSmall = 4,
    NotFound = 5,
    NotSupported = 6,
    Timeout = 7,
    AccessDenied = 8,
    AccessLost = 9,
    DeviceBusy = 10,
    GpuFailure = 11,
    InvalidState = 12,
    Expired = 13,
    ReplayDetected = 14,
    WrongSession = 15,
    InjectionFailed = 16,
}

internal enum NativeDisplayRotation : uint
{
    Identity = 0,
    Rotate90 = 1,
    Rotate180 = 2,
    Rotate270 = 3,
    Unspecified = 4,
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct NativeRuntimeInfoBuffer
{
    internal const int BuildIdCapacity = 64;

    internal uint StructSize;
    internal uint AbiVersion;
    internal uint VersionMajor;
    internal uint VersionMinor;
    internal uint VersionPatch;
    internal fixed byte BuildId[BuildIdCapacity];
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct NativeDisplayInfoBuffer
{
    internal const int DeviceNameCapacity = 64;
    internal const int AdapterNameCapacity = 128;

    internal uint StructSize;
    internal uint DisplayIndex;
    internal ulong AdapterLuid;
    internal uint OutputIndex;
    internal uint Width;
    internal uint Height;
    internal int DesktopLeft;
    internal int DesktopTop;
    internal int DesktopRight;
    internal int DesktopBottom;
    internal NativeDisplayRotation Rotation;
    internal uint AttachedToDesktop;
    internal fixed byte DeviceName[DeviceNameCapacity];
    internal fixed byte AdapterName[AdapterNameCapacity];
}

[StructLayout(LayoutKind.Sequential)]
internal struct NativeCaptureConfig
{
    internal uint StructSize;
    internal uint DisplayIndex;
}

[StructLayout(LayoutKind.Sequential)]
internal struct NativeCaptureFrameInfo
{
    internal uint StructSize;
    internal ulong Sequence;
    internal long AcquiredQpc;
    internal long PresentQpc;
    internal long MouseUpdateQpc;
    internal long QpcFrequency;
    internal uint Width;
    internal uint Height;
    internal uint AccumulatedFrames;
    internal uint DirtyRectCount;
    internal uint MoveRectCount;
    internal uint PointerShapeBytes;
    internal int PointerX;
    internal int PointerY;
    internal uint PointerVisible;
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct NativeInputSessionConfig
{
    internal uint StructSize;
    internal fixed byte SessionId[16];
    internal uint EnableSystemInjection;
}

[StructLayout(LayoutKind.Sequential)]
internal unsafe struct NativeInputEvent
{
    internal uint StructSize;
    internal fixed byte SessionId[16];
    internal ulong Sequence;
    internal ulong ExpiresAtUnixMs;
    internal uint Type;
    internal int X;
    internal int Y;
    internal int Data;
    internal ushort VirtualKey;
    internal byte Pressed;
    internal byte ExtendedKey;
}

[StructLayout(LayoutKind.Sequential)]
internal struct NativeInputSessionInfo
{
    internal uint StructSize;
    internal uint State;
    internal ulong EventsReceived;
    internal ulong EventsInjected;
    internal ulong EventsRejected;
    internal ulong ReplayedEvents;
    internal ulong ExpiredEvents;
}

internal static partial class NativeMethods
{
    private const string LibraryName = "ezdesk_native";

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_get_abi_version")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static partial uint GetAbiVersion();

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_get_runtime_info")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus GetRuntimeInfo(NativeRuntimeInfoBuffer* info);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_status_message")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static partial nint GetStatusMessage(NativeStatus status);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_enumerate_displays")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus EnumerateDisplays(
        NativeDisplayInfoBuffer* displays,
        uint capacity,
        uint displayInfoSize,
        uint* requiredCount);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_capture_create")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus CreateCapture(
        NativeCaptureConfig* config,
        nint* capture);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_capture_destroy")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static partial void DestroyCapture(nint capture);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_capture_acquire_next_frame")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus AcquireNextFrame(
        nint capture,
        uint timeoutMs,
        NativeCaptureFrameInfo* frameInfo);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_input_create")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus CreateInput(NativeInputSessionConfig* config, nint* session);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_input_destroy")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static partial void DestroyInput(nint session);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_input_grant")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static partial NativeStatus GrantInput(nint session, uint permission);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_input_revoke")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static partial NativeStatus RevokeInput(nint session);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_input_dispatch")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus DispatchInput(
        nint session, NativeInputEvent* inputEvent, ulong nowUnixMs);

    [LibraryImport(LibraryName, EntryPoint = "ezdesk_input_get_info")]
    [UnmanagedCallConv(CallConvs = [typeof(CallConvCdecl)])]
    internal static unsafe partial NativeStatus GetInputInfo(nint session, NativeInputSessionInfo* info);
}
