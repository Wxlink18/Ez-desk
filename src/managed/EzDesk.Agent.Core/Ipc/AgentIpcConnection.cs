namespace EzDesk.Agent.Ipc;

public sealed class AgentIpcConnection(Stream stream) : IAsyncDisposable
{
    private readonly AgentSequenceGuard incoming = new();
    private readonly SemaphoreSlim writeLock = new(1, 1);
    private ulong outgoing;

    public async ValueTask SendAsync<T>(
        AgentMessageType type,
        T payload,
        Guid correlationId,
        CancellationToken cancellationToken)
    {
        var bytes = AgentProtocol.SerializePayload(payload);
        await writeLock.WaitAsync(cancellationToken);
        try
        {
            await AgentProtocol.WriteAsync(
                stream,
                new AgentFrame(type, ++outgoing, correlationId, bytes),
                cancellationToken);
        }
        finally { writeLock.Release(); }
    }

    public async ValueTask<AgentFrame> ReceiveAsync(CancellationToken cancellationToken)
    {
        var frame = await AgentProtocol.ReadAsync(stream, cancellationToken);
        incoming.Accept(frame.Sequence);
        return frame;
    }

    public async ValueTask DisposeAsync()
    {
        writeLock.Dispose();
        await stream.DisposeAsync();
    }
}
