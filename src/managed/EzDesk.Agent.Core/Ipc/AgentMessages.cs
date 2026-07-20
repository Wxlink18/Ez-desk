namespace EzDesk.Agent.Ipc;

public sealed record WorkerHello(int SessionId, int ProcessId, string Proof);
public sealed record ServiceHello(string ServiceVersion, DateTimeOffset ConnectedAt);
public sealed record WorkerHeartbeat(int SessionId, int ProcessId, DateTimeOffset SentAt, bool UserVisible);
public sealed record StartRemoteSession(Guid SessionId, string Mode, bool UnattendedApproved);
public sealed record StopRemoteSession(Guid SessionId, string Reason);
public sealed record SessionStatus(Guid SessionId, string State, string? Detail = null);
public sealed record AgentError(string Code, string Message);
