using System.Security.Principal;
using System.Security.Cryptography;
using EzDesk.Agent.Ipc;
using EzDesk.Agent.Supervision;
using EzDesk.Agent.Windows;
using Microsoft.Extensions.Options;

namespace EzDesk.Agent.Service;

public sealed class AgentServiceWorker(
    InteractiveSessionProvider sessions,
    WorkerProcessLauncher launcher,
    IOptions<AgentServiceOptions> options,
    ILogger<AgentServiceWorker> logger) : BackgroundService
{
    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        logger.LogInformation("EzDesk Agent Service 1.0.0 started; worker launch={LaunchWorker}.", options.Value.LaunchWorker);
        var restartPolicy = new WorkerRestartPolicy();
        while (!stoppingToken.IsCancellationRequested)
        {
            var delay = TimeSpan.FromSeconds(options.Value.PollIntervalSeconds);
            try
            {
                if (options.Value.LaunchWorker) await RunActiveSessionWorkerAsync(restartPolicy, stoppingToken);
            }
            catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested) { break; }
            catch (Exception error)
            {
                delay = restartPolicy.RecordFailure(DateTimeOffset.UtcNow);
                logger.LogError(error, "Session Worker supervision cycle failed; retrying in {Delay}.", delay);
            }
            await Task.Delay(delay, stoppingToken);
        }
    }

    private async Task RunActiveSessionWorkerAsync(
        WorkerRestartPolicy restartPolicy,
        CancellationToken cancellationToken)
    {
        var session = sessions.GetActiveConsoleSession();
        if (session is null) return;

        var pipeName = $"ezdesk.agent.v1.{session.SessionId}.{Convert.ToHexString(RandomNumberGenerator.GetBytes(8)).ToLowerInvariant()}";
        var secret = WorkerProof.CreateSecret();
        var sid = new SecurityIdentifier(session.UserSid);
        await using var pipe = WindowsPipeSecurity.CreateServer(pipeName, sid);
        AgentIpcConnection connection;
        int launchedProcessId;
        try
        {
            var workerPath = Path.GetFullPath(options.Value.WorkerPath, AppContext.BaseDirectory);
            launchedProcessId = launcher.Launch(session.SessionId, workerPath, pipeName, secret);
            logger.LogInformation("Started visible Session Worker {ProcessId} in Windows session {SessionId}.", launchedProcessId, session.SessionId);
            connection = await AgentPipeEndpoint.AcceptAuthenticatedAsync(
                pipe, pipeName, secret, session.SessionId, cancellationToken);
        }
        finally { CryptographicOperations.ZeroMemory(secret); }
        await using (connection)
        {
            var connectedAt = DateTimeOffset.UtcNow;
            var stableRecorded = false;

            while (!cancellationToken.IsCancellationRequested)
            {
                using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
                timeout.CancelAfter(TimeSpan.FromSeconds(options.Value.HeartbeatTimeoutSeconds));
                var frame = await connection.ReceiveAsync(timeout.Token);
                if (frame.Type != AgentMessageType.Heartbeat)
                    throw new AgentProtocolException("Session Worker sent an unexpected message.");
                var heartbeat = AgentProtocol.DeserializePayload<WorkerHeartbeat>(frame);
                if (heartbeat.SessionId != session.SessionId || heartbeat.ProcessId != launchedProcessId || !heartbeat.UserVisible)
                    throw new UnauthorizedAccessException("Session Worker heartbeat identity or visibility is invalid.");
                if (!stableRecorded && DateTimeOffset.UtcNow - connectedAt >= TimeSpan.FromMinutes(1))
                {
                    stableRecorded = true;
                    restartPolicy.RecordStableRun();
                    logger.LogInformation("Session Worker {ProcessId} passed the stable-run interval.", launchedProcessId);
                }
            }
        }
    }
}
