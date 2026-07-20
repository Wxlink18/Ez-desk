using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EzDesk.ControlPlane.Configuration;
using EzDesk.ControlPlane.Data;
using Microsoft.Extensions.Options;
using EzDesk.ControlPlane.Observability;

namespace EzDesk.ControlPlane.Administration;

public sealed class AuditService(
    ControlPlaneDbContext database,
    IOptions<SecurityOptions> securityOptions,
    TimeProvider timeProvider,
    ControlPlaneMetrics metrics)
{
    private readonly byte[] signingKey = Encoding.UTF8.GetBytes(securityOptions.Value.AuditSigningKey);

    public async Task AppendAsync(
        HttpContext context, string actorType, string actorId, string action,
        string targetType, string targetId, string outcome, object? details,
        CancellationToken cancellationToken)
    {
        var eventId = Guid.NewGuid();
        var timestamp = timeProvider.GetUtcNow();
        var detailsJson = details is null ? "{}" : JsonSerializer.Serialize(details);
        if (detailsJson.Length > 2_048) throw new ArgumentException("Audit details exceed the bounded field.", nameof(details));
        var remoteAddress = context.Connection.RemoteIpAddress?.ToString() ?? "unknown";
        var canonical = string.Join('\n', eventId.ToString("N"), timestamp.ToUnixTimeMilliseconds(), actorType, actorId, action,
            targetType, targetId, outcome, context.TraceIdentifier, remoteAddress, detailsJson);
        var tag = Convert.ToHexString(HMACSHA256.HashData(signingKey, Encoding.UTF8.GetBytes(canonical)));
        database.AuditEvents.Add(new AuditEventEntity
        {
            Id = eventId, IntegrityVersion = 2, OccurredAtUtc = timestamp, ActorType = actorType, ActorId = actorId,
            Action = action, TargetType = targetType, TargetId = targetId, Outcome = outcome,
            CorrelationId = context.TraceIdentifier, RemoteAddress = remoteAddress,
            DetailsJson = detailsJson, IntegrityTag = tag,
        });
        await database.SaveChangesAsync(cancellationToken);
        metrics.RecordAuditEvent();
    }

    public bool Verify(AuditEventEntity value)
    {
        byte[] actual;
        try { actual = Convert.FromHexString(value.IntegrityTag); }
        catch (FormatException) { return false; }
        var v1 = string.Join('\n', value.OccurredAtUtc.ToUnixTimeMilliseconds(), value.ActorType,
            value.ActorId, value.Action, value.TargetType, value.TargetId, value.Outcome,
            value.CorrelationId, value.RemoteAddress, value.DetailsJson);
        var v2 = string.Join('\n', value.Id.ToString("N"), v1);
        if (value.IntegrityVersion == 2) return Matches(v2, actual);
        // 预发布数据库在增加版本列前短暂写过覆盖 EventId 的事件；v1 兼容验证只用于迁移存量。
        return value.IntegrityVersion == 1 && (Matches(v1, actual) || Matches(v2, actual));
    }

    private bool Matches(string canonical, byte[] actual) => CryptographicOperations.FixedTimeEquals(
        HMACSHA256.HashData(signingKey, Encoding.UTF8.GetBytes(canonical)), actual);
}
