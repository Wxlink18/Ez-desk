using EzDesk.ControlPlane.Administration;
using EzDesk.ControlPlane.Contracts;
using EzDesk.ControlPlane.Data;
using EzDesk.ControlPlane.Observability;
using EzDesk.ControlPlane.Security;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Endpoints;

public static class AdministrationEndpoints
{
    public static void MapM8Endpoints(this WebApplication app)
    {
        app.MapPost("/api/v1/bootstrap/operators", async (
            HttpContext context, CreateOperatorRequest request, BootstrapAuthorizationService bootstrap,
            AdministrationService administration, CancellationToken cancellationToken) =>
        {
            if (!bootstrap.IsAuthorized(context)) return Results.Unauthorized();
            var created = await administration.CreateOperatorAsync(
                context, request, "bootstrap", "bootstrap-key", cancellationToken);
            return created is null ? Results.BadRequest() : Results.Ok(created);
        }).RequireRateLimiting("admin");

        app.MapPatch("/api/v1/admin/operators/{operatorId:guid}/enabled", async (
            HttpContext context, Guid operatorId, SetDeviceEnabledRequest request,
            OperatorAuthorizationService authorization, AdministrationService administration,
            CancellationToken cancellationToken) =>
        {
            var actor = await authorization.AuthenticateAsync(context, OperatorRole.Admin, cancellationToken);
            if (actor is null) return Results.StatusCode(StatusCodes.Status403Forbidden);
            try
            {
                var changed = await administration.SetOperatorEnabledAsync(
                    context, actor, operatorId, request.Enabled, cancellationToken);
                return changed is null ? Results.NotFound() : Results.Ok(new { changed, enabled = request.Enabled });
            }
            catch (InvalidOperationException) { return Results.Conflict(); }
        }).RequireRateLimiting("admin");

        app.MapPost("/api/v1/admin/operators", async (
            HttpContext context, CreateOperatorRequest request, OperatorAuthorizationService authorization,
            AdministrationService administration, CancellationToken cancellationToken) =>
        {
            var actor = await authorization.AuthenticateAsync(context, OperatorRole.Admin, cancellationToken);
            if (actor is null) return Results.StatusCode(StatusCodes.Status403Forbidden);
            var created = await administration.CreateOperatorAsync(
                context, request, "operator", actor.OperatorId.ToString("N"), cancellationToken);
            return created is null ? Results.BadRequest() : Results.Ok(created);
        }).RequireRateLimiting("admin");

        app.MapGet("/api/v1/admin/operators", async (
            HttpContext context, OperatorAuthorizationService authorization, ControlPlaneDbContext database,
            CancellationToken cancellationToken) =>
        {
            if (await authorization.AuthenticateAsync(context, OperatorRole.Admin, cancellationToken) is null)
                return Results.StatusCode(StatusCodes.Status403Forbidden);
            var values = await database.Operators.AsNoTracking().OrderBy(value => value.Name)
                .Select(value => new OperatorResponse(
                    value.Id, value.Name, value.Role, value.Enabled, value.CreatedAtUtc))
                .ToListAsync(cancellationToken);
            return Results.Ok(values);
        }).RequireRateLimiting("admin");

        app.MapGet("/api/v1/admin/devices", async (
            HttpContext context, OperatorAuthorizationService authorization, ControlPlaneDbContext database,
            CancellationToken cancellationToken) =>
        {
            if (await authorization.AuthenticateAsync(context, OperatorRole.Viewer, cancellationToken) is null)
                return Results.StatusCode(StatusCodes.Status403Forbidden);
            var values = await database.Devices.AsNoTracking().OrderBy(value => value.Name)
                .Select(value => new AdminDeviceResponse(
                    value.Id, value.Name, value.Enabled, value.CreatedAtUtc, value.LastAuthenticatedAtUtc))
                .ToListAsync(cancellationToken);
            return Results.Ok(values);
        }).RequireRateLimiting("admin");

        app.MapPatch("/api/v1/admin/devices/{deviceId:guid}/enabled", async (
            HttpContext context, Guid deviceId, SetDeviceEnabledRequest request,
            OperatorAuthorizationService authorization, AdministrationService administration,
            CancellationToken cancellationToken) =>
        {
            var actor = await authorization.AuthenticateAsync(context, OperatorRole.Operator, cancellationToken);
            if (actor is null) return Results.StatusCode(StatusCodes.Status403Forbidden);
            var changed = await administration.SetDeviceEnabledAsync(
                context, actor, deviceId, request.Enabled, cancellationToken);
            return changed is null ? Results.NotFound() : Results.Ok(new { changed, enabled = request.Enabled });
        }).RequireRateLimiting("admin");

        app.MapGet("/api/v1/admin/sessions", async (
            HttpContext context, OperatorAuthorizationService authorization, ControlPlaneDbContext database,
            CancellationToken cancellationToken) =>
        {
            if (await authorization.AuthenticateAsync(context, OperatorRole.Viewer, cancellationToken) is null)
                return Results.StatusCode(StatusCodes.Status403Forbidden);
            var values = await database.RemoteSessions.AsNoTracking().OrderByDescending(value => value.CreatedAtUtc)
                .Take(500).Select(value => new AdminSessionResponse(
                    value.Id, value.ControllerDeviceId, value.ControlledDeviceId, value.Permission, value.State,
                    value.CreatedAtUtc, value.ExpiresAtUtc)).ToListAsync(cancellationToken);
            return Results.Ok(values);
        }).RequireRateLimiting("admin");

        app.MapPost("/api/v1/admin/sessions/{sessionId:guid}/close", async (
            HttpContext context, Guid sessionId, OperatorAuthorizationService authorization,
            AdministrationService administration, CancellationToken cancellationToken) =>
        {
            var actor = await authorization.AuthenticateAsync(context, OperatorRole.Operator, cancellationToken);
            if (actor is null) return Results.StatusCode(StatusCodes.Status403Forbidden);
            var changed = await administration.CloseSessionAsync(context, actor, sessionId, cancellationToken);
            return changed is null ? Results.NotFound() : Results.Ok(new { changed, state = "closed" });
        }).RequireRateLimiting("admin");

        app.MapGet("/api/v1/admin/audit", async (
            HttpContext context, int? limit, OperatorAuthorizationService authorization,
            ControlPlaneDbContext database, AuditService audit, CancellationToken cancellationToken) =>
        {
            if (await authorization.AuthenticateAsync(context, OperatorRole.Viewer, cancellationToken) is null)
                return Results.StatusCode(StatusCodes.Status403Forbidden);
            var bounded = Math.Clamp(limit ?? 100, 1, 500);
            var events = await database.AuditEvents.AsNoTracking().OrderByDescending(value => value.OccurredAtUtc)
                .Take(bounded).ToListAsync(cancellationToken);
            return Results.Ok(events.Select(value => new AuditEventResponse(
                value.Id, value.OccurredAtUtc, value.ActorType, value.ActorId, value.Action,
                value.TargetType, value.TargetId, value.Outcome, value.CorrelationId,
                value.IntegrityTag, value.IntegrityVersion, audit.Verify(value))));
        }).RequireRateLimiting("admin");

        app.MapGet("/metrics", (ControlPlaneMetrics metrics) =>
            Results.Text(metrics.ExportPrometheus(), "text/plain; version=0.0.4"));
    }
}
