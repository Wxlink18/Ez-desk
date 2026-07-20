namespace EzDesk.ControlPlane.Contracts;

public sealed record IssueRegistrationTokenRequest(int LifetimeMinutes = 10);
public sealed record IssueRegistrationTokenResponse(string Token, DateTimeOffset ExpiresAtUtc);
public sealed record RegisterDeviceRequest(string Token, string Name, string PublicKeySpki, string Signature);
public sealed record RegisterDeviceResponse(Guid DeviceId, string PublicKeyThumbprint);
public sealed record DeviceChallengeResponse(Guid ChallengeId, string Nonce, DateTimeOffset ExpiresAtUtc);
public sealed record AuthenticateDeviceRequest(Guid ChallengeId, string Signature);
public sealed record AuthenticateDeviceResponse(string AccessToken, DateTimeOffset ExpiresAtUtc);
