namespace EzDesk.ControlPlane.Configuration;

public sealed class ControlPlaneOptions
{
    public const string SectionName = "ControlPlane";
    public const int SupportedProtocolVersion = 1;

    public int ProtocolVersion { get; init; } = SupportedProtocolVersion;
}

