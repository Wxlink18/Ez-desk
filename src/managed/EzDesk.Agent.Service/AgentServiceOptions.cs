using System.ComponentModel.DataAnnotations;

namespace EzDesk.Agent.Service;

public sealed class AgentServiceOptions
{
    [Required]
    public string WorkerPath { get; set; } = Path.Combine(AppContext.BaseDirectory, "EzDesk.Agent.Session.exe");

    [Range(1, 30)]
    public int PollIntervalSeconds { get; set; } = 3;

    [Range(5, 120)]
    public int HeartbeatTimeoutSeconds { get; set; } = 20;

    public bool LaunchWorker { get; set; } = true;
}
