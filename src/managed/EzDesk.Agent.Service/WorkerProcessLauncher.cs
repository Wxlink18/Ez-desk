using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace EzDesk.Agent.Service;

public sealed partial class WorkerProcessLauncher
{
    private const uint CreateUnicodeEnvironment = 0x00000400;
    private const uint CreateNoWindow = 0x08000000;

    public int Launch(int sessionId, string workerPath, string pipeName, byte[] secret)
    {
        if (!File.Exists(workerPath)) throw new FileNotFoundException("Session Worker executable was not found.", workerPath);
        if (!InteractiveSessionProvider.WTSQueryUserToken((uint)sessionId, out var token))
            throw new Win32Exception(Marshal.GetLastPInvokeError());
        using (token)
        {
            if (!CreateEnvironmentBlock(out var originalEnvironment, token, false))
                throw new Win32Exception(Marshal.GetLastPInvokeError());
            try
            {
                var environment = BuildEnvironmentBlock(
                    originalEnvironment,
                    "EZDESK_WORKER_SECRET",
                    Convert.ToBase64String(secret));
                try
                {
                    var startup = new StartupInfo
                    {
                        Size = Marshal.SizeOf<StartupInfo>(),
                        Desktop = @"winsta0\default",
                    };
                    var command = new StringBuilder($"\"{workerPath}\" --pipe {pipeName} --session {sessionId}");
                    if (!CreateProcessAsUser(
                            token, null, command, IntPtr.Zero, IntPtr.Zero, false,
                            CreateUnicodeEnvironment | CreateNoWindow, environment,
                            Path.GetDirectoryName(workerPath), ref startup, out var process))
                        throw new Win32Exception(Marshal.GetLastPInvokeError());
                    CloseHandle(process.Thread);
                    CloseHandle(process.Process);
                    return checked((int)process.ProcessId);
                }
                finally { Marshal.FreeHGlobal(environment); }
            }
            finally { DestroyEnvironmentBlock(originalEnvironment); }
        }
    }

    private static IntPtr BuildEnvironmentBlock(IntPtr source, string name, string value)
    {
        var entries = new List<string>();
        var cursor = source;
        while (true)
        {
            var entry = Marshal.PtrToStringUni(cursor) ?? string.Empty;
            if (entry.Length == 0) break;
            if (!entry.StartsWith(name + "=", StringComparison.OrdinalIgnoreCase)) entries.Add(entry);
            cursor += (entry.Length + 1) * sizeof(char);
        }
        entries.Add($"{name}={value}");
        entries.Sort(StringComparer.OrdinalIgnoreCase);
        return Marshal.StringToHGlobalUni(string.Join('\0', entries) + "\0\0");
    }

    [LibraryImport("userenv.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool CreateEnvironmentBlock(out IntPtr environment, SafeAccessTokenHandle token, [MarshalAs(UnmanagedType.Bool)] bool inherit);

    [LibraryImport("userenv.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool DestroyEnvironmentBlock(IntPtr environment);

    [DllImport("advapi32.dll", EntryPoint = "CreateProcessAsUserW", SetLastError = true, CharSet = CharSet.Unicode)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CreateProcessAsUser(
        SafeAccessTokenHandle token,
        string? applicationName,
        StringBuilder commandLine,
        IntPtr processAttributes,
        IntPtr threadAttributes,
        [MarshalAs(UnmanagedType.Bool)] bool inheritHandles,
        uint creationFlags,
        IntPtr environment,
        string? currentDirectory,
        ref StartupInfo startupInfo,
        out ProcessInformation processInformation);

    [LibraryImport("kernel32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static partial bool CloseHandle(IntPtr handle);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct StartupInfo
    {
        public int Size;
        public string? Reserved;
        public string? Desktop;
        public string? Title;
        public int X;
        public int Y;
        public int XSize;
        public int YSize;
        public int XCountChars;
        public int YCountChars;
        public int FillAttribute;
        public int Flags;
        public short ShowWindow;
        public short Reserved2Size;
        public IntPtr Reserved2;
        public IntPtr StandardInput;
        public IntPtr StandardOutput;
        public IntPtr StandardError;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct ProcessInformation
    {
        public IntPtr Process;
        public IntPtr Thread;
        public uint ProcessId;
        public uint ThreadId;
    }
}
