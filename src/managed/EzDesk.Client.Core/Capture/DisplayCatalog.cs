using EzDesk.Client.Core.Native;

namespace EzDesk.Client.Core.Capture;

public static class DisplayCatalog
{
    private const int MaximumHotPlugRetries = 3;

    public static unsafe IReadOnlyList<DisplayInfo> Enumerate()
    {
        uint requiredCount = 0;
        var status = NativeMethods.EnumerateDisplays(
            null,
            0,
            (uint)sizeof(NativeDisplayInfoBuffer),
            &requiredCount);
        if (status is not NativeStatus.Ok and not NativeStatus.BufferTooSmall)
        {
            throw CreateException("枚举显示器数量失败", status);
        }

        for (var attempt = 0; attempt < MaximumHotPlugRetries; attempt++)
        {
            if (requiredCount == 0)
            {
                return [];
            }

            var buffers = new NativeDisplayInfoBuffer[requiredCount];
            uint latestRequiredCount = 0;
            fixed (NativeDisplayInfoBuffer* pointer = buffers)
            {
                status = NativeMethods.EnumerateDisplays(
                    pointer,
                    (uint)buffers.Length,
                    (uint)sizeof(NativeDisplayInfoBuffer),
                    &latestRequiredCount);
            }

            // 热插拔可能发生在“查询数量”和“填充数组”之间，容量变化时重新分配而不是截断。
            if (status == NativeStatus.BufferTooSmall)
            {
                requiredCount = latestRequiredCount;
                continue;
            }
            if (status != NativeStatus.Ok)
            {
                throw CreateException("枚举显示器信息失败", status);
            }

            var result = new List<DisplayInfo>((int)latestRequiredCount);
            for (var index = 0; index < latestRequiredCount; index++)
            {
                result.Add(ToDisplayInfo(buffers[index]));
            }

            return result;
        }

        throw new NativeRuntimeException("显示器列表持续变化，无法获得一致快照，请稍后重试。");
    }

    private static unsafe DisplayInfo ToDisplayInfo(NativeDisplayInfoBuffer buffer)
    {
        return new DisplayInfo(
            buffer.DisplayIndex,
            buffer.AdapterLuid,
            buffer.OutputIndex,
            NativeUtf8.Read(buffer.DeviceName, NativeDisplayInfoBuffer.DeviceNameCapacity),
            NativeUtf8.Read(buffer.AdapterName, NativeDisplayInfoBuffer.AdapterNameCapacity),
            buffer.DesktopLeft,
            buffer.DesktopTop,
            buffer.DesktopRight,
            buffer.DesktopBottom,
            buffer.Width,
            buffer.Height,
            (DisplayRotation)buffer.Rotation,
            buffer.AttachedToDesktop != 0);
    }

    private static NativeRuntimeException CreateException(string operation, NativeStatus status) =>
        new($"{operation}：{NativeRuntime.GetStatusMessage(status)}。");
}

