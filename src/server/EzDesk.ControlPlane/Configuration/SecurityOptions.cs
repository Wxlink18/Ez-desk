namespace EzDesk.ControlPlane.Configuration;

public sealed class SecurityOptions
{
    public const string SectionName = "Security";

    public string TokenSigningKey { get; init; } = string.Empty;
    public string RegistrationPepper { get; init; } = string.Empty;
    public string TurnSharedSecret { get; init; } = string.Empty;
    public string BootstrapAdminKey { get; init; } = string.Empty;
    public string AdminApiKeyPepper { get; init; } = string.Empty;
    public string AuditSigningKey { get; init; } = string.Empty;
    public int DeviceTokenLifetimeMinutes { get; init; } = 15;
    public int ChallengeLifetimeSeconds { get; init; } = 60;
    public int TurnCredentialLifetimeMinutes { get; init; } = 10;
    public string[] TurnUrls { get; init; } = ["turn:127.0.0.1:3478?transport=udp", "turn:127.0.0.1:3478?transport=tcp"];

    public bool HasStrongSecrets()
    {
        string[] values = [TokenSigningKey, RegistrationPepper, TurnSharedSecret, BootstrapAdminKey,
            AdminApiKeyPepper, AuditSigningKey];
        return values.All(value => value.Length >= 32 &&
                !value.Contains("replace-with", StringComparison.OrdinalIgnoreCase)) &&
            values.Distinct(StringComparer.Ordinal).Count() == values.Length;
    }
}
