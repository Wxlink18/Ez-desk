namespace EzDesk.ControlPlane.Configuration;

public sealed class StorageOptions
{
    public const string SectionName = "Storage";

    public string Provider { get; init; } = "PostgreSql";
    public string ConnectionString { get; init; } = string.Empty;
}
