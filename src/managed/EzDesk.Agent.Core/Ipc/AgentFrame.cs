namespace EzDesk.Agent.Ipc;

public sealed record AgentFrame(
    AgentMessageType Type,
    ulong Sequence,
    Guid CorrelationId,
    byte[] Payload);

public sealed class AgentProtocolException(string message) : IOException(message);
