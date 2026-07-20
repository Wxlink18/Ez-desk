namespace EzDesk.Agent.Session;

public sealed record WorkerArguments(string PipeName, int SessionId, byte[] Secret)
{
    public static WorkerArguments Parse(string[] args)
    {
        string? pipeName = null;
        int? sessionId = null;
        for (var index = 0; index < args.Length; index++)
        {
            if (args[index] == "--pipe" && ++index < args.Length) pipeName = args[index];
            else if (args[index] == "--session" && ++index < args.Length && int.TryParse(args[index], out var parsed))
                sessionId = parsed;
            else throw new ArgumentException($"未知或不完整的参数：{args[index]}");
        }

        var encodedSecret = Environment.GetEnvironmentVariable("EZDESK_WORKER_SECRET");
        if (string.IsNullOrWhiteSpace(pipeName) || sessionId is null || string.IsNullOrWhiteSpace(encodedSecret))
            throw new ArgumentException("缺少 Service 提供的 Pipe、Session 或一次性启动凭据。");
        byte[] secret;
        try { secret = Convert.FromBase64String(encodedSecret); }
        catch (FormatException error) { throw new ArgumentException("启动凭据格式无效。", error); }
        Environment.SetEnvironmentVariable("EZDESK_WORKER_SECRET", null);
        return new WorkerArguments(pipeName, sessionId.Value, secret);
    }
}
