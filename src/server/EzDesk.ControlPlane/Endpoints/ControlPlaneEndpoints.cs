using EzDesk.ControlPlane.Contracts;
using EzDesk.ControlPlane.Data;
using EzDesk.ControlPlane.Security;
using EzDesk.ControlPlane.Sessions;
using EzDesk.ControlPlane.Signaling;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Endpoints;

public static class ControlPlaneEndpoints
{
    public static void MapM5Endpoints(this WebApplication app)
    {
        app.MapPost("/api/v1/bootstrap/registration-tokens", async (
            HttpContext context, IssueRegistrationTokenRequest request, BootstrapAuthorizationService bootstrap,
            DeviceIdentityService identities, CancellationToken cancellationToken) =>
            bootstrap.IsAuthorized(context)
                ? Results.Ok(await identities.IssueRegistrationTokenAsync(request.LifetimeMinutes, cancellationToken))
                : Results.Unauthorized())
            .RequireRateLimiting("identity");

        app.MapPost("/api/v1/devices/register", async (
            RegisterDeviceRequest request, DeviceIdentityService identities, CancellationToken cancellationToken) =>
            IdentityHttpResult(await identities.RegisterAsync(request, cancellationToken)))
            .RequireRateLimiting("identity");

        app.MapPost("/api/v1/devices/{deviceId:guid}/challenges", async (
            Guid deviceId, DeviceIdentityService identities, CancellationToken cancellationToken) =>
            IdentityHttpResult(await identities.IssueChallengeAsync(deviceId, cancellationToken)))
            .RequireRateLimiting("identity");

        app.MapPost("/api/v1/devices/{deviceId:guid}/authenticate", async (
            Guid deviceId, AuthenticateDeviceRequest request, DeviceIdentityService identities,
            CancellationToken cancellationToken) =>
            IdentityHttpResult(await identities.AuthenticateAsync(deviceId, request, cancellationToken)))
            .RequireRateLimiting("identity");

        app.MapPost("/api/v1/sessions", async (
            HttpContext context, CreateSessionRequest request, DeviceAuthenticationService authentication,
            RemoteSessionService sessions, CancellationToken cancellationToken) =>
        {
            var principal = await authentication.AuthenticateAsync(context, cancellationToken);
            return principal is null ? Results.Unauthorized() :
                SessionHttpResult(await sessions.CreateAsync(principal.DeviceId, request, cancellationToken));
        });

        app.MapGet("/api/v1/sessions/pending", async (
            HttpContext context, DeviceAuthenticationService authentication, ControlPlaneDbContext database,
            TimeProvider timeProvider, CancellationToken cancellationToken) =>
        {
            var principal = await authentication.AuthenticateAsync(context, cancellationToken);
            if (principal is null) return Results.Unauthorized();
            var now = timeProvider.GetUtcNow();
            var pending = await database.RemoteSessions.AsNoTracking()
                .Where(value => value.ControlledDeviceId == principal.DeviceId && value.State == "pending" &&
                    value.ExpiresAtUtc > now)
                .OrderBy(value => value.CreatedAtUtc)
                .Select(value => RemoteSessionService.ToResponse(value)).ToListAsync(cancellationToken);
            return Results.Ok(pending);
        });

        app.MapPost("/api/v1/sessions/{sessionId:guid}/approve", async (
            HttpContext context, Guid sessionId, DeviceAuthenticationService authentication,
            RemoteSessionService sessions, CancellationToken cancellationToken) =>
        {
            var principal = await authentication.AuthenticateAsync(context, cancellationToken);
            return principal is null ? Results.Unauthorized() :
                SessionHttpResult(await sessions.ApproveAsync(principal.DeviceId, sessionId, cancellationToken));
        });

        app.MapPost("/api/v1/sessions/{sessionId:guid}/close", async (
            HttpContext context, Guid sessionId, DeviceAuthenticationService authentication,
            RemoteSessionService sessions, CancellationToken cancellationToken) =>
        {
            var principal = await authentication.AuthenticateAsync(context, cancellationToken);
            return principal is null ? Results.Unauthorized() :
                SessionHttpResult(await sessions.CloseAsync(principal.DeviceId, sessionId, cancellationToken));
        });

        app.MapGet("/api/v1/sessions/{sessionId:guid}/turn-credentials", async (
            HttpContext context, Guid sessionId, DeviceAuthenticationService authentication,
            RemoteSessionService sessions, TurnCredentialService turn, CancellationToken cancellationToken) =>
        {
            var principal = await authentication.AuthenticateAsync(context, cancellationToken);
            if (principal is null) return Results.Unauthorized();
            var session = await sessions.FindActiveParticipantSessionAsync(
                principal.DeviceId, sessionId, cancellationToken);
            return session is null ? Results.NotFound() : Results.Ok(turn.Issue(principal.DeviceId));
        });

        app.Map("/ws/v1/signaling", async (
            HttpContext context, DeviceAuthenticationService authentication, SignalingBroker broker) =>
        {
            if (!context.WebSockets.IsWebSocketRequest)
            {
                context.Response.StatusCode = StatusCodes.Status400BadRequest;
                return;
            }
            var principal = await authentication.AuthenticateAsync(context, context.RequestAborted);
            if (principal is null)
            {
                context.Response.StatusCode = StatusCodes.Status401Unauthorized;
                return;
            }
            using var socket = await context.WebSockets.AcceptWebSocketAsync("ezdesk-signaling-v1");
            await broker.RunAsync(principal.DeviceId, socket, context.RequestAborted);
        });
    }

    private static IResult IdentityHttpResult<T>(IdentityResult<T> result) => result.Failure switch
    {
        IdentityFailure.None => Results.Ok(result.Value),
        IdentityFailure.InvalidRequest => Results.BadRequest(),
        IdentityFailure.InvalidOrExpiredToken or IdentityFailure.InvalidProof or
            IdentityFailure.InvalidOrExpiredChallenge => Results.Unauthorized(),
        IdentityFailure.DuplicateDevice => Results.Conflict(),
        IdentityFailure.DeviceNotFound => Results.NotFound(),
        IdentityFailure.DeviceDisabled => Results.StatusCode(StatusCodes.Status403Forbidden),
        _ => Results.StatusCode(StatusCodes.Status500InternalServerError),
    };

    private static IResult SessionHttpResult<T>(SessionResult<T> result) => result.Failure switch
    {
        SessionFailure.None => Results.Ok(result.Value),
        SessionFailure.InvalidRequest => Results.BadRequest(),
        SessionFailure.DeviceNotFound or SessionFailure.SessionNotFound => Results.NotFound(),
        SessionFailure.AccessDenied => Results.StatusCode(StatusCodes.Status403Forbidden),
        SessionFailure.InvalidState => Results.Conflict(),
        _ => Results.StatusCode(StatusCodes.Status500InternalServerError),
    };
}
