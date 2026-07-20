namespace EzDesk.Agent.Ipc;

public enum AgentMessageType : ushort
{
    WorkerHello = 1,
    ServiceHello = 2,
    Heartbeat = 3,
    StartRemoteSession = 10,
    StopRemoteSession = 11,
    SessionStatus = 12,
    Shutdown = 20,
    Error = 255,
}
