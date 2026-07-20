using System.Security.Cryptography;
using EzDesk.ControlPlane.Contracts;
using EzDesk.ControlPlane.Data;
using EzDesk.ControlPlane.Security;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Administration;

public sealed class AdministrationService(
    ControlPlaneDbContext database,
    OperatorAuthorizationService authorization,
    AuditService audit,
    TimeProvider timeProvider)
{
    public async Task<CreateOperatorResponse?> CreateOperatorAsync(
        HttpContext context, CreateOperatorRequest request, string actorType, string actorId,
        CancellationToken cancellationToken)
    {
        var name = request.Name?.Trim();
        if (string.IsNullOrWhiteSpace(name) || name.Length > 100 ||
            !Enum.TryParse<OperatorRole>(request.Role, true, out var role)) return null;
        var raw = $"eza_{Convert.ToHexStringLower(RandomNumberGenerator.GetBytes(32))}";
        var entity = new OperatorEntity
        {
            Id = Guid.NewGuid(), Name = name, Role = role.ToString(), ApiKeyHash = authorization.Hash(raw),
            CreatedAtUtc = timeProvider.GetUtcNow(),
        };
        database.Operators.Add(entity);
        await database.SaveChangesAsync(cancellationToken);
        await audit.AppendAsync(context, actorType, actorId, "operator.create", "operator",
            entity.Id.ToString("N"), "success", new { entity.Name, entity.Role }, cancellationToken);
        return new(entity.Id, entity.Name, entity.Role, raw);
    }

    public async Task<bool?> SetDeviceEnabledAsync(
        HttpContext context, OperatorPrincipal actor, Guid deviceId, bool enabled,
        CancellationToken cancellationToken)
    {
        var device = await database.Devices.FindAsync([deviceId], cancellationToken);
        if (device is null) return null;
        if (device.Enabled == enabled) return false;
        device.Enabled = enabled;
        ++device.Revision;
        await database.SaveChangesAsync(cancellationToken);
        await audit.AppendAsync(context, "operator", actor.OperatorId.ToString("N"),
            enabled ? "device.enable" : "device.disable", "device", deviceId.ToString("N"),
            "success", new { device.Name }, cancellationToken);
        return true;
    }

    public async Task<bool?> SetOperatorEnabledAsync(
        HttpContext context, OperatorPrincipal actor, Guid operatorId, bool enabled,
        CancellationToken cancellationToken)
    {
        if (actor.OperatorId == operatorId && !enabled)
            throw new InvalidOperationException("An administrator cannot disable its own active credential.");
        var target = await database.Operators.FindAsync([operatorId], cancellationToken);
        if (target is null) return null;
        if (target.Enabled == enabled) return false;
        target.Enabled = enabled;
        ++target.Revision;
        await database.SaveChangesAsync(cancellationToken);
        await audit.AppendAsync(context, "operator", actor.OperatorId.ToString("N"),
            enabled ? "operator.enable" : "operator.disable", "operator", operatorId.ToString("N"),
            "success", new { target.Name, target.Role }, cancellationToken);
        return true;
    }

    public async Task<bool?> CloseSessionAsync(
        HttpContext context, OperatorPrincipal actor, Guid sessionId, CancellationToken cancellationToken)
    {
        var session = await database.RemoteSessions.FindAsync([sessionId], cancellationToken);
        if (session is null) return null;
        if (session.State == "closed") return false;
        session.State = "closed";
        session.ClosedAtUtc = timeProvider.GetUtcNow();
        ++session.Revision;
        await database.SaveChangesAsync(cancellationToken);
        await audit.AppendAsync(context, "operator", actor.OperatorId.ToString("N"), "session.close",
            "session", sessionId.ToString("N"), "success", new { previousState = "active-or-pending" },
            cancellationToken);
        return true;
    }
}
