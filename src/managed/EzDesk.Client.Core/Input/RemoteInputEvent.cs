namespace EzDesk.Client.Core.Input;

public enum RemoteInputEventType : uint
{
    MouseMove = 1,
    MouseButton = 2,
    MouseWheel = 3,
    Key = 4,
}

public sealed record RemoteInputEvent(
    ulong Sequence,
    DateTimeOffset ExpiresAt,
    RemoteInputEventType Type,
    int X = 0,
    int Y = 0,
    int Data = 0,
    ushort VirtualKey = 0,
    bool Pressed = false,
    bool ExtendedKey = false);
