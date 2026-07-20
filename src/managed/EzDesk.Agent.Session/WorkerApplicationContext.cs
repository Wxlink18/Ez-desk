using System.Security.Cryptography;
using EzDesk.Agent.Ipc;

namespace EzDesk.Agent.Session;

public sealed class WorkerApplicationContext : ApplicationContext
{
    private readonly WorkerArguments arguments;
    private readonly NotifyIcon trayIcon;
    private readonly Control dispatcher = new();
    private readonly CancellationTokenSource shutdown = new();
    private AgentIpcConnection? connection;

    public WorkerApplicationContext(WorkerArguments arguments)
    {
        this.arguments = arguments;
        var menu = new ContextMenuStrip();
        menu.Items.Add("当前无远程会话").Enabled = false;
        menu.Items.Add(new ToolStripSeparator());
        menu.Items.Add("退出会话进程", null, (_, _) => RequestExit());
        trayIcon = new NotifyIcon
        {
            Icon = SystemIcons.Shield,
            Text = "EzDesk 远程访问状态：在线",
            ContextMenuStrip = menu,
            Visible = true,
        };
        dispatcher.CreateControl();
        trayIcon.ShowBalloonTip(2500, "EzDesk Agent", "会话进程已启动；远程连接时此图标始终可见。", ToolTipIcon.Info);
        _ = RunAsync();
    }

    private async Task RunAsync()
    {
        try
        {
            connection = await AgentPipeEndpoint.ConnectWorkerAsync(
                arguments.PipeName,
                arguments.Secret,
                arguments.SessionId,
                TimeSpan.FromSeconds(15),
                shutdown.Token);
            CryptographicOperations.ZeroMemory(arguments.Secret);

            var receiveTask = ReceiveCommandsAsync(connection, shutdown.Token);

            while (!shutdown.IsCancellationRequested)
            {
                await connection.SendAsync(
                    AgentMessageType.Heartbeat,
                    new WorkerHeartbeat(arguments.SessionId, Environment.ProcessId, DateTimeOffset.UtcNow, UserVisible: true),
                    Guid.NewGuid(),
                    shutdown.Token);
                await Task.Delay(TimeSpan.FromSeconds(5), shutdown.Token);
            }
            await receiveTask;
        }
        catch (OperationCanceledException) when (shutdown.IsCancellationRequested) { }
        catch (Exception error)
        {
            trayIcon.ShowBalloonTip(5000, "EzDesk Agent 已断开", error.Message, ToolTipIcon.Error);
            await Task.Delay(TimeSpan.FromSeconds(2));
            RequestExit();
        }
    }

    private async Task ReceiveCommandsAsync(AgentIpcConnection activeConnection, CancellationToken cancellationToken)
    {
        Guid? activeSession = null;
        while (!cancellationToken.IsCancellationRequested)
        {
            var frame = await activeConnection.ReceiveAsync(cancellationToken);
            switch (frame.Type)
            {
                case AgentMessageType.StartRemoteSession:
                {
                    var command = AgentProtocol.DeserializePayload<StartRemoteSession>(frame);
                    if (command.Mode is not ("view" or "control") || activeSession is not null)
                    {
                        await activeConnection.SendAsync(
                            AgentMessageType.Error,
                            new AgentError("invalid-session-state", "Worker cannot start the requested session."),
                            frame.CorrelationId,
                            cancellationToken);
                        break;
                    }
                    activeSession = command.SessionId;
                    UpdateVisibleState($"EzDesk 远程访问：{(command.Mode == "control" ? "控制中" : "查看中")}",
                        $"远程{(command.Mode == "control" ? "控制" : "查看")}会话已开始，可随时从托盘退出。");
                    await activeConnection.SendAsync(
                        AgentMessageType.SessionStatus,
                        new SessionStatus(command.SessionId, "active"),
                        frame.CorrelationId,
                        cancellationToken);
                    break;
                }
                case AgentMessageType.StopRemoteSession:
                {
                    var command = AgentProtocol.DeserializePayload<StopRemoteSession>(frame);
                    if (activeSession != command.SessionId)
                    {
                        await activeConnection.SendAsync(
                            AgentMessageType.Error,
                            new AgentError("session-not-active", "Worker does not own this session."),
                            frame.CorrelationId,
                            cancellationToken);
                        break;
                    }
                    activeSession = null;
                    UpdateVisibleState("EzDesk 远程访问状态：在线", "远程会话已结束。");
                    await activeConnection.SendAsync(
                        AgentMessageType.SessionStatus,
                        new SessionStatus(command.SessionId, "closed", command.Reason),
                        frame.CorrelationId,
                        cancellationToken);
                    break;
                }
                case AgentMessageType.Shutdown:
                    RequestExit();
                    return;
                default:
                    throw new AgentProtocolException("Service sent an unsupported Worker command.");
            }
        }
    }

    private void UpdateVisibleState(string tooltip, string balloon)
    {
        void Update()
        {
            trayIcon.Text = tooltip;
            trayIcon.ShowBalloonTip(3000, "EzDesk Agent", balloon, ToolTipIcon.Info);
        }
        if (dispatcher.InvokeRequired) dispatcher.BeginInvoke(Update);
        else Update();
    }

    private void RequestExit()
    {
        if (shutdown.IsCancellationRequested) return;
        shutdown.Cancel();
        void ExitOnUiThread()
        {
            trayIcon.Visible = false;
            ExitThread();
        }
        if (dispatcher.InvokeRequired) dispatcher.BeginInvoke(ExitOnUiThread);
        else ExitOnUiThread();
    }

    protected override void Dispose(bool disposing)
    {
        if (disposing)
        {
            shutdown.Cancel();
            if (connection is not null) connection.DisposeAsync().AsTask().GetAwaiter().GetResult();
            trayIcon.Dispose();
            dispatcher.Dispose();
            shutdown.Dispose();
            CryptographicOperations.ZeroMemory(arguments.Secret);
        }
        base.Dispose(disposing);
    }
}
