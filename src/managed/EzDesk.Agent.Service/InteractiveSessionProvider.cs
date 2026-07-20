using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Principal;
using Microsoft.Win32.SafeHandles;

namespace EzDesk.Agent.Service;

public sealed partial class InteractiveSessionProvider
{
    public InteractiveSession? GetActiveConsoleSession()
    {
        var sessionId = WTSGetActiveConsoleSessionId();
        if (sessionId == uint.MaxValue) return null;
        if (!WTSQueryUserToken(sessionId, out var token))
        {
            var error = Marshal.GetLastPInvokeError();
            // 非 LocalSystem 的开发运行没有 SeTcbPrivilege，此时明确记录而不是伪装成无人登录。
            throw new Win32Exception(error, "WTSQueryUserToken requires the LocalSystem service context.");
        }
        using (token)
        using (var identity = new WindowsIdentity(token.DangerousGetHandle()))
        {
            var sid = identity.User ?? throw new InvalidOperationException("Interactive user has no SID.");
            return new InteractiveSession(checked((int)sessionId), sid.Value);
        }
    }

    [LibraryImport("kernel32.dll")]
    private static partial uint WTSGetActiveConsoleSessionId();

    [LibraryImport("wtsapi32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    internal static partial bool WTSQueryUserToken(uint sessionId, out SafeAccessTokenHandle token);
}

public sealed record InteractiveSession(int SessionId, string UserSid);
