namespace EzDesk.Client.Core.Input;

public enum InputPermissionState : uint
{
    AwaitingConsent,
    ViewOnly,
    Controlling,
    Revoked,
    Closed,
}

public sealed record InputSessionInfo(
    InputPermissionState State,
    ulong EventsReceived,
    ulong EventsInjected,
    ulong EventsRejected,
    ulong ReplayedEvents,
    ulong ExpiredEvents);
