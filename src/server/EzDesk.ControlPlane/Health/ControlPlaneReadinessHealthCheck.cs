using EzDesk.ControlPlane.Configuration;
using EzDesk.ControlPlane.Data;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using Microsoft.Extensions.Options;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Health;

public sealed class ControlPlaneReadinessHealthCheck(
    IOptions<ControlPlaneOptions> options,
    IDbContextFactory<ControlPlaneDbContext> databaseFactory) : IHealthCheck
{
    public async Task<HealthCheckResult> CheckHealthAsync(
        HealthCheckContext context,
        CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();

        if (options.Value.ProtocolVersion != ControlPlaneOptions.SupportedProtocolVersion)
        {
            return HealthCheckResult.Unhealthy("Unsupported protocol version.");
        }
        try
        {
            await using var database = await databaseFactory.CreateDbContextAsync(cancellationToken);
            return await database.Database.CanConnectAsync(cancellationToken)
                ? HealthCheckResult.Healthy()
                : HealthCheckResult.Unhealthy("Control-plane database is unavailable.");
        }
        catch (Exception exception)
        {
            return HealthCheckResult.Unhealthy("Control-plane database is unavailable.", exception);
        }
    }
}
