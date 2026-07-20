using System.Text;

namespace EzDesk.Client.Core.Native;

internal static class NativeUtf8
{
    internal static unsafe string Read(byte* bytes, int capacity)
    {
        var length = 0;
        while (length < capacity && bytes[length] != 0)
        {
            length++;
        }

        // 固定缓冲区来自原生边界，只允许在 NUL 或已知容量内解码，避免越界扫描。
        return Encoding.UTF8.GetString(new ReadOnlySpan<byte>(bytes, length));
    }
}

