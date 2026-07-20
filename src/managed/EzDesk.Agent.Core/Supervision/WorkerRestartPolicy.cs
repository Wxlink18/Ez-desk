namespace EzDesk.Agent.Supervision;

public sealed class WorkerRestartPolicy(
    int maximumFailures = 5,
    TimeSpan? failureWindow = null,
    TimeSpan? maximumDelay = null)
{
    private readonly Queue<DateTimeOffset> failures = new();
    private readonly TimeSpan window = failureWindow ?? TimeSpan.FromMinutes(10);
    private readonly TimeSpan maxDelay = maximumDelay ?? TimeSpan.FromMinutes(2);

    public int RecentFailures => failures.Count;

    public TimeSpan RecordFailure(DateTimeOffset now)
    {
        while (failures.TryPeek(out var oldest) && now - oldest >= window) failures.Dequeue();
        failures.Enqueue(now);

        // 指数退避限制快速崩溃循环；达到阈值后冷却到最早失败退出统计窗口。
        if (failures.Count >= maximumFailures)
            return failures.Peek() + window - now;
        var exponentialSeconds = Math.Pow(2, failures.Count - 1);
        return TimeSpan.FromSeconds(Math.Min(exponentialSeconds, maxDelay.TotalSeconds));
    }

    public void RecordStableRun() => failures.Clear();
}
