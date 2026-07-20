using System.Runtime.InteropServices;
using System.Text;

namespace EzDesk.Client.Core.Native;

public static class NativeRuntime
{
    public const uint ExpectedAbiVersion = 1;

    public static unsafe NativeRuntimeInfo Query()
    {
        try
        {
            var exportedAbiVersion = NativeMethods.GetAbiVersion();
            if (exportedAbiVersion != ExpectedAbiVersion)
            {
                throw new NativeRuntimeException(
                    $"原生 ABI 不兼容：托管端要求 {ExpectedAbiVersion}，实际为 {exportedAbiVersion}。");
            }

            NativeRuntimeInfoBuffer buffer = default;
            buffer.StructSize = (uint)sizeof(NativeRuntimeInfoBuffer);

            var status = NativeMethods.GetRuntimeInfo(&buffer);
            if (status != NativeStatus.Ok)
            {
                throw new NativeRuntimeException($"读取原生运行时信息失败：{GetStatusMessage(status)}。");
            }

            return new NativeRuntimeInfo(
                buffer.AbiVersion,
                buffer.VersionMajor,
                buffer.VersionMinor,
                buffer.VersionPatch,
                NativeUtf8.Read(buffer.BuildId, NativeRuntimeInfoBuffer.BuildIdCapacity));
        }
        catch (NativeRuntimeException)
        {
            throw;
        }
        catch (DllNotFoundException exception)
        {
            throw new NativeRuntimeException(
                "找不到 ezdesk_native.dll，请先构建原生项目并确认 DLL 已复制到应用目录。",
                exception);
        }
        catch (BadImageFormatException exception)
        {
            throw new NativeRuntimeException(
                "ezdesk_native.dll 架构不匹配，控制端和原生库必须均为 x64。",
                exception);
        }
        catch (EntryPointNotFoundException exception)
        {
            throw new NativeRuntimeException(
                "原生 DLL 缺少预期导出函数，请检查 DLL 与托管端版本。",
                exception);
        }
    }

    internal static string GetStatusMessage(NativeStatus status)
    {
        var pointer = NativeMethods.GetStatusMessage(status);
        return pointer == nint.Zero ? status.ToString() : Marshal.PtrToStringUTF8(pointer) ?? status.ToString();
    }

}
