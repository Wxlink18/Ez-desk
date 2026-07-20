using System.ComponentModel;
using System.Runtime.InteropServices;

namespace EzDesk.Agent.Session;

public sealed class TextClipboardMonitor : NativeWindow, IDisposable
{
    private const int ClipboardUpdate = 0x031D;
    private bool disposed;

    public TextClipboardMonitor()
    {
        CreateHandle(new CreateParams
        {
            Caption = $"EzDeskClipboard-{Guid.NewGuid():N}",
            Parent = new IntPtr(-3), // HWND_MESSAGE：窗口不可见，只接收本机会话消息。
        });
        if (!AddClipboardFormatListener(Handle))
            throw new Win32Exception(Marshal.GetLastWin32Error());
    }

    public event Action<string>? TextChanged;

    public void SetRemoteText(string text)
    {
        if (string.IsNullOrEmpty(text)) Clipboard.Clear();
        else Clipboard.SetText(text, TextDataFormat.UnicodeText);
    }

    protected override void WndProc(ref Message message)
    {
        if (message.Msg == ClipboardUpdate)
        {
            try
            {
                if (Clipboard.ContainsText(TextDataFormat.UnicodeText))
                    TextChanged?.Invoke(Clipboard.GetText(TextDataFormat.UnicodeText));
            }
            catch (ExternalException)
            {
                // 剪贴板可能被另一个进程短暂占用；下一次 WM_CLIPBOARDUPDATE 会再次同步。
            }
        }
        base.WndProc(ref message);
    }

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        RemoveClipboardFormatListener(Handle);
        DestroyHandle();
        GC.SuppressFinalize(this);
    }

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AddClipboardFormatListener(IntPtr window);

    [DllImport("user32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool RemoveClipboardFormatListener(IntPtr window);
}
