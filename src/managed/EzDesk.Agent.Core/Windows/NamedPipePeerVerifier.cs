using System.ComponentModel;
using System.IO.Pipes;
using System.Runtime.InteropServices;

namespace EzDesk.Agent.Windows;

public static partial class NamedPipePeerVerifier
{
    public static int GetClientProcessId(NamedPipeServerStream pipe)
    {
        if (!GetNamedPipeClientProcessId(pipe.SafePipeHandle, out var processId))
            throw new Win32Exception(Marshal.GetLastPInvokeError());
        return checked((int)processId);
    }

    public static int GetProcessSessionId(int processId)
    {
        if (!ProcessIdToSessionId((uint)processId, out var sessionId))
            throw new Win32Exception(Marshal.GetLastPInvokeError());
        return checked((int)sessionId);
    }

    [LibraryImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool GetNamedPipeClientProcessId(
        Microsoft.Win32.SafeHandles.SafePipeHandle pipe,
        out uint clientProcessId);

    [LibraryImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool ProcessIdToSessionId(uint processId, out uint sessionId);
}
