namespace EzDesk.ControlPlane.Contracts;

public sealed record SystemInfoResponse(
    string Service,
    string ProductVersion,
    int ProtocolVersion,
    DateTimeOffset ServerTimeUtc);

