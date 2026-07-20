using EzDesk.Client.Core.Native;
using Microsoft.Win32.SafeHandles;

namespace EzDesk.Client.Core.Input;

internal sealed class SafeInputHandle : SafeHandleZeroOrMinusOneIsInvalid
{
    internal SafeInputHandle(nint handle) : base(ownsHandle: true) => SetHandle(handle);

    protected override bool ReleaseHandle()
    {
        NativeMethods.DestroyInput(handle);
        return true;
    }
}
