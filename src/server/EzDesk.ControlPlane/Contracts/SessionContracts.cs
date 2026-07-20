namespace EzDesk.ControlPlane.Contracts;

public sealed record CreateSessionRequest(Guid ControlledDeviceId, string Permission, int LifetimeMinutes = 30);
public sealed record SessionResponse(
    Guid SessionId, Guid ControllerDeviceId, Guid ControlledDeviceId, string Permission,
    string State, DateTimeOffset CreatedAtUtc, DateTimeOffset ExpiresAtUtc);
public sealed record TurnCredentialsResponse(string[] Urls, string Username, string Credential, DateTimeOffset ExpiresAtUtc);
