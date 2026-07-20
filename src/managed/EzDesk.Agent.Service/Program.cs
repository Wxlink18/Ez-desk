using EzDesk.Agent.Service;

var builder = Host.CreateApplicationBuilder(args);
builder.Services.AddWindowsService(options => options.ServiceName = "EzDesk Agent");
builder.Services.AddOptions<AgentServiceOptions>()
    .Bind(builder.Configuration.GetSection("Agent"))
    .Validate(
        static options => !string.IsNullOrWhiteSpace(options.WorkerPath) &&
                          options.PollIntervalSeconds is >= 1 and <= 30 &&
                          options.HeartbeatTimeoutSeconds is >= 5 and <= 120,
        "Agent service options are outside their supported bounds.")
    .ValidateOnStart();
builder.Services.AddSingleton<InteractiveSessionProvider>();
builder.Services.AddSingleton<WorkerProcessLauncher>();
builder.Services.AddHostedService<AgentServiceWorker>();

await builder.Build().RunAsync();
