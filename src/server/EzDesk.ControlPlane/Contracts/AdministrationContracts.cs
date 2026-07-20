namespace EzDesk.ControlPlane.Contracts;

public sealed record CreateOperatorRequest(string Name, string Role);
public sealed record CreateOperatorResponse(Guid OperatorId, string Name, string Role, string ApiKey);
public sealed record SetDeviceEnabledRequest(bool Enabled);
public sealed record OperatorResponse(Guid OperatorId, string Name, string Role, bool Enabled, DateTimeOffset CreatedAtUtc);
public sealed record AdminDeviceResponse(
    Guid DeviceId, string Name, bool Enabled, DateTimeOffset CreatedAtUtc, DateTimeOffset? LastAuthenticatedAtUtc);
public sealed record AdminSessionResponse(
    Guid SessionId, Guid ControllerDeviceId, Guid ControlledDeviceId, string Permission, string State,
    DateTimeOffset CreatedAtUtc, DateTimeOffset ExpiresAtUtc);
public sealed record AuditEventResponse(
    Guid EventId, DateTimeOffset OccurredAtUtc, string ActorType, string ActorId, string Action,
    string TargetType, string TargetId, string Outcome, string CorrelationId, string IntegrityTag,
    int IntegrityVersion, bool IntegrityValid);
