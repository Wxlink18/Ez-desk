namespace EzDesk.Client.Core.Capture;

public sealed record CaptureFrameInfo(
    ulong Sequence,
    long AcquiredQpc,
    long PresentQpc,
    long MouseUpdateQpc,
    long QpcFrequency,
    uint Width,
    uint Height,
    uint AccumulatedFrames,
    uint DirtyRectCount,
    uint MoveRectCount,
    uint PointerShapeBytes,
    int PointerX,
    int PointerY,
    bool PointerVisible)
{
    public double PresentToAcquireMilliseconds =>
        PresentQpc > 0 && QpcFrequency > 0
            ? (AcquiredQpc - PresentQpc) * 1000.0 / QpcFrequency
            : 0;
}

