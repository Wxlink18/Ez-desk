namespace EzDesk.Client.Core.Capture;

public sealed record DisplayInfo(
    uint DisplayIndex,
    ulong AdapterLuid,
    uint OutputIndex,
    string DeviceName,
    string AdapterName,
    int DesktopLeft,
    int DesktopTop,
    int DesktopRight,
    int DesktopBottom,
    uint Width,
    uint Height,
    DisplayRotation Rotation,
    bool AttachedToDesktop)
{
    public string DisplayLabel => $"显示器 {DisplayIndex + 1} · {Width} × {Height}";
}

