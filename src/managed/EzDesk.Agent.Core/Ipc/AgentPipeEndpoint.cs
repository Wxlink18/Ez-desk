using System.IO.Pipes;

namespace EzDesk.Agent.Ipc;

public static class AgentPipeEndpoint
{
    public static async Task<AgentIpcConnection> AcceptAuthenticatedAsync(
        NamedPipeServerStream pipe,
        string pipeName,
        byte[] secret,
        int expectedSessionId,
        CancellationToken cancellationToken)
    {
        await pipe.WaitForConnectionAsync(cancellationToken);
        try
        {
            var connection = new AgentIpcConnection(pipe);
            var frame = await connection.ReceiveAsync(cancellationToken);
            if (frame.Type != AgentMessageType.WorkerHello)
                throw new AgentProtocolException("Worker did not start with WorkerHello.");

            var hello = AgentProtocol.DeserializePayload<WorkerHello>(frame);
            var actualProcessId = Windows.NamedPipePeerVerifier.GetClientProcessId(pipe);
            var actualSessionId = Windows.NamedPipePeerVerifier.GetProcessSessionId(actualProcessId);
            if (hello.ProcessId != actualProcessId || hello.SessionId != expectedSessionId ||
                actualSessionId != expectedSessionId ||
                !WorkerProof.Verify(secret, pipeName, hello.SessionId, hello.ProcessId, hello.Proof))
                throw new UnauthorizedAccessException("Worker process, Windows session, or launch proof is invalid.");

            await connection.SendAsync(
                AgentMessageType.ServiceHello,
                new ServiceHello("1.0.0", DateTimeOffset.UtcNow),
                frame.CorrelationId,
                cancellationToken);
            return connection;
        }
        catch
        {
            await pipe.DisposeAsync();
            throw;
        }
    }

    public static async Task<AgentIpcConnection> ConnectWorkerAsync(
        string pipeName,
        byte[] secret,
        int sessionId,
        TimeSpan timeout,
        CancellationToken cancellationToken)
    {
        var pipe = new NamedPipeClientStream(
            ".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.WriteThrough);
        try
        {
            using var timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeoutSource.CancelAfter(timeout);
            await pipe.ConnectAsync(timeoutSource.Token);
            var connection = new AgentIpcConnection(pipe);
            var processId = Environment.ProcessId;
            var correlation = Guid.NewGuid();
            await connection.SendAsync(
                AgentMessageType.WorkerHello,
                new WorkerHello(sessionId, processId, WorkerProof.Create(secret, pipeName, sessionId, processId)),
                correlation,
                cancellationToken);
            var response = await connection.ReceiveAsync(cancellationToken);
            if (response.Type != AgentMessageType.ServiceHello || response.CorrelationId != correlation)
                throw new AgentProtocolException("Service handshake response is invalid.");
            return connection;
        }
        catch
        {
            await pipe.DisposeAsync();
            throw;
        }
    }
}
