using EzDesk.ControlPlane;
using EzDesk.ControlPlane.Configuration;
using EzDesk.ControlPlane.Contracts;
using EzDesk.ControlPlane.Data;
using EzDesk.ControlPlane.Endpoints;
using EzDesk.ControlPlane.Health;
using EzDesk.ControlPlane.Security;
using EzDesk.ControlPlane.Sessions;
using EzDesk.ControlPlane.Signaling;
using EzDesk.ControlPlane.Administration;
using EzDesk.ControlPlane.Observability;
using Microsoft.AspNetCore.Diagnostics.HealthChecks;
using Microsoft.AspNetCore.RateLimiting;
using Microsoft.EntityFrameworkCore;
using System.Threading.RateLimiting;

var builder = WebApplication.CreateBuilder(args);

builder.Services
    .AddOptions<ControlPlaneOptions>()
    .Bind(builder.Configuration.GetSection(ControlPlaneOptions.SectionName))
    .Validate(
        options => options.ProtocolVersion == ControlPlaneOptions.SupportedProtocolVersion,
        "ControlPlane:ProtocolVersion 与当前服务不兼容。")
    .ValidateOnStart();

builder.Services.AddOptions<SecurityOptions>()
    .Bind(builder.Configuration.GetSection(SecurityOptions.SectionName))
    .Validate(options => options.HasStrongSecrets(), "六个安全密钥都必须至少包含 32 个字符。")
    .Validate(options => options.DeviceTokenLifetimeMinutes is >= 1 and <= 60 &&
                         options.ChallengeLifetimeSeconds is >= 10 and <= 300 &&
                         options.TurnCredentialLifetimeMinutes is >= 1 and <= 60,
        "安全凭据有效期超出允许范围。")
    .ValidateOnStart();
builder.Services.AddOptions<StorageOptions>()
    .Bind(builder.Configuration.GetSection(StorageOptions.SectionName))
    .Validate(options => options.Provider is "PostgreSql" or "InMemory", "Storage:Provider 不受支持。")
    .Validate(options => options.Provider == "InMemory" || !string.IsNullOrWhiteSpace(options.ConnectionString),
        "PostgreSql 存储必须提供连接字符串。")
    .ValidateOnStart();

var storage = builder.Configuration.GetSection(StorageOptions.SectionName).Get<StorageOptions>() ?? new();
builder.Services.AddDbContextFactory<ControlPlaneDbContext>(options =>
{
    if (storage.Provider == "InMemory") options.UseInMemoryDatabase("ezdesk-control-plane");
    else options.UseNpgsql(storage.ConnectionString, postgres => postgres.EnableRetryOnFailure(3));
});
builder.Services.AddSingleton(TimeProvider.System);
builder.Services.AddScoped<DeviceTokenService>();
builder.Services.AddSingleton<BootstrapAuthorizationService>();
builder.Services.AddScoped<DeviceIdentityService>();
builder.Services.AddScoped<DeviceAuthenticationService>();
builder.Services.AddScoped<RemoteSessionService>();
builder.Services.AddScoped<TurnCredentialService>();
builder.Services.AddScoped<OperatorAuthorizationService>();
builder.Services.AddScoped<AuditService>();
builder.Services.AddScoped<AdministrationService>();
builder.Services.AddSingleton<SignalingBroker>();
builder.Services.AddSingleton<ControlPlaneMetrics>();
builder.Services.AddRateLimiter(options =>
{
    options.RejectionStatusCode = StatusCodes.Status429TooManyRequests;
    options.AddPolicy("identity", context => RateLimitPartition.GetFixedWindowLimiter(
        context.Connection.RemoteIpAddress?.ToString() ?? "unknown",
        _ => new FixedWindowRateLimiterOptions
        {
            PermitLimit = 30, Window = TimeSpan.FromMinutes(1), QueueLimit = 0,
            AutoReplenishment = true,
        }));
    options.AddPolicy("admin", context => RateLimitPartition.GetFixedWindowLimiter(
        context.Connection.RemoteIpAddress?.ToString() ?? "unknown",
        _ => new FixedWindowRateLimiterOptions
        {
            PermitLimit = 120, Window = TimeSpan.FromMinutes(1), QueueLimit = 0,
            AutoReplenishment = true,
        }));
});

builder.Services.AddProblemDetails();
builder.Services.AddHealthChecks()
    .AddCheck<ControlPlaneReadinessHealthCheck>(
        "control-plane-readiness",
        tags: ["ready"]);

var app = builder.Build();

await using (var scope = app.Services.CreateAsyncScope())
{
    var database = scope.ServiceProvider.GetRequiredService<ControlPlaneDbContext>();
    if (storage.Provider == "InMemory") await database.Database.EnsureCreatedAsync();
    else await database.Database.MigrateAsync();
}

app.UseExceptionHandler();
app.UseMiddleware<CorrelationIdMiddleware>();
app.UseMiddleware<RequestMetricsMiddleware>();
app.UseMiddleware<AdminDeniedAuditMiddleware>();
app.UseRateLimiter();
app.UseWebSockets(new WebSocketOptions { KeepAliveInterval = TimeSpan.FromSeconds(20) });

app.MapGet(
        "/api/v1/system/info",
        () => Results.Ok(new SystemInfoResponse(
            Service: "EzDesk.ControlPlane",
            ProductVersion: ControlPlaneMetadata.ProductVersion,
            ProtocolVersion: ControlPlaneOptions.SupportedProtocolVersion,
            ServerTimeUtc: DateTimeOffset.UtcNow)))
    .WithName("GetSystemInfo");

app.MapM5Endpoints();
app.MapM8Endpoints();

// Liveness 只回答进程能否处理请求，不探测数据库等外部依赖，避免依赖抖动引发重启风暴。
app.MapHealthChecks(
    "/health/live",
    new HealthCheckOptions
    {
        Predicate = _ => false,
        ResponseWriter = HealthResponseWriter.WriteAsync,
    });

app.MapHealthChecks(
    "/health/ready",
    new HealthCheckOptions
    {
        Predicate = registration => registration.Tags.Contains("ready"),
        ResponseWriter = HealthResponseWriter.WriteAsync,
    });

app.Run();

public partial class Program;
