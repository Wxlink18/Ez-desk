namespace EzDesk.Client.Core.Capture;

public enum CaptureAttemptStatus
{
    Frame,
    Timeout,
    AccessLost,
}

public sealed record CaptureAttempt(CaptureAttemptStatus Status, CaptureFrameInfo? Frame);

