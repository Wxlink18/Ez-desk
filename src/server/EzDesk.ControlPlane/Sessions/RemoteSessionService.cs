using EzDesk.ControlPlane.Contracts;
using EzDesk.ControlPlane.Data;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Sessions;

public enum SessionFailure { None, InvalidRequest, DeviceNotFound, SessionNotFound, AccessDenied, InvalidState }
public sealed record SessionResult<T>(T? Value, SessionFailure Failure)
{
    public bool Succeeded => Failure == SessionFailure.None;
    public static SessionResult<T> Success(T value) => new(value, SessionFailure.None);
    public static SessionResult<T> Fail(SessionFailure failure) => new(default, failure);
}

public sealed class RemoteSessionService(ControlPlaneDbContext database, TimeProvider timeProvider)
{
    public async Task<SessionResult<SessionResponse>> CreateAsync(
        Guid controllerDeviceId, CreateSessionRequest request, CancellationToken cancellationToken)
    {
        var permission = request.Permission.Trim().ToLowerInvariant();
        if (controllerDeviceId == request.ControlledDeviceId || permission is not ("view" or "control") ||
            request.LifetimeMinutes is < 1 or > 120)
            return SessionResult<SessionResponse>.Fail(SessionFailure.InvalidRequest);
        if (!await database.Devices.AnyAsync(
                value => value.Id == request.ControlledDeviceId && value.Enabled, cancellationToken))
            return SessionResult<SessionResponse>.Fail(SessionFailure.DeviceNotFound);
        var now = timeProvider.GetUtcNow();
        var session = new RemoteSessionEntity
        {
            Id = Guid.NewGuid(), ControllerDeviceId = controllerDeviceId,
            ControlledDeviceId = request.ControlledDeviceId, Permission = permission, State = "pending",
            CreatedAtUtc = now, ExpiresAtUtc = now.AddMinutes(request.LifetimeMinutes),
        };
        database.RemoteSessions.Add(session);
        await database.SaveChangesAsync(cancellationToken);
        return SessionResult<SessionResponse>.Success(ToResponse(session));
    }

    public async Task<SessionResult<SessionResponse>> ApproveAsync(
        Guid controlledDeviceId, Guid sessionId, CancellationToken cancellationToken)
    {
        var session = await database.RemoteSessions.FindAsync([sessionId], cancellationToken);
        if (session is null) return SessionResult<SessionResponse>.Fail(SessionFailure.SessionNotFound);
        if (session.ControlledDeviceId != controlledDeviceId)
            return SessionResult<SessionResponse>.Fail(SessionFailure.AccessDenied);
        var now = timeProvider.GetUtcNow();
        if (session.State != "pending" || session.ExpiresAtUtc <= now)
            return SessionResult<SessionResponse>.Fail(SessionFailure.InvalidState);
        session.State = "active";
        session.ApprovedAtUtc = now;
        ++session.Revision;
        try { await database.SaveChangesAsync(cancellationToken); }
        catch (DbUpdateConcurrencyException)
        {
            return SessionResult<SessionResponse>.Fail(SessionFailure.InvalidState);
        }
        return SessionResult<SessionResponse>.Success(ToResponse(session));
    }

    public async Task<SessionResult<SessionResponse>> CloseAsync(
        Guid deviceId, Guid sessionId, CancellationToken cancellationToken)
    {
        var session = await database.RemoteSessions.FindAsync([sessionId], cancellationToken);
        if (session is null) return SessionResult<SessionResponse>.Fail(SessionFailure.SessionNotFound);
        if (session.ControllerDeviceId != deviceId && session.ControlledDeviceId != deviceId)
            return SessionResult<SessionResponse>.Fail(SessionFailure.AccessDenied);
        if (session.State == "closed") return SessionResult<SessionResponse>.Success(ToResponse(session));
        session.State = "closed";
        session.ClosedAtUtc = timeProvider.GetUtcNow();
        ++session.Revision;
        try { await database.SaveChangesAsync(cancellationToken); }
        catch (DbUpdateConcurrencyException)
        {
            return SessionResult<SessionResponse>.Fail(SessionFailure.InvalidState);
        }
        return SessionResult<SessionResponse>.Success(ToResponse(session));
    }

    public async Task<RemoteSessionEntity?> FindActiveParticipantSessionAsync(
        Guid deviceId, Guid sessionId, CancellationToken cancellationToken)
    {
        var now = timeProvider.GetUtcNow();
        return await database.RemoteSessions.SingleOrDefaultAsync(value => value.Id == sessionId &&
            value.State == "active" && value.ExpiresAtUtc > now &&
            (value.ControllerDeviceId == deviceId || value.ControlledDeviceId == deviceId), cancellationToken);
    }

    public static SessionResponse ToResponse(RemoteSessionEntity session) => new(
        session.Id, session.ControllerDeviceId, session.ControlledDeviceId, session.Permission,
        session.State, session.CreatedAtUtc, session.ExpiresAtUtc);
}
