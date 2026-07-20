using Microsoft.Win32.SafeHandles;
using EzDesk.Client.Core.Native;

namespace EzDesk.Client.Core.Capture;

internal sealed class SafeCaptureHandle : SafeHandleZeroOrMinusOneIsInvalid
{
    internal SafeCaptureHandle(nint handle)
        : base(ownsHandle: true)
    {
        SetHandle(handle);
    }

    protected override bool ReleaseHandle()
    {
        NativeMethods.DestroyCapture(handle);
        return true;
    }
}

