namespace EzDesk.Client.Core.Native;

public sealed record NativeRuntimeInfo(
    uint AbiVersion,
    uint VersionMajor,
    uint VersionMinor,
    uint VersionPatch,
    string BuildId)
{
    public string ProductVersion => $"{VersionMajor}.{VersionMinor}.{VersionPatch}";
}

