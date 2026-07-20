using System.Security.Cryptography;
using System.Text.RegularExpressions;

namespace EzDesk.Client.Core.ControlPlane;

public interface IDeviceIdentity : IDisposable
{
    string PublicKeySpki { get; }
    byte[] Sign(ReadOnlySpan<byte> message);
}

public sealed class EphemeralDeviceIdentity : IDeviceIdentity
{
    private readonly ECDsa key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
    public string PublicKeySpki => Convert.ToBase64String(key.ExportSubjectPublicKeyInfo());
    public byte[] Sign(ReadOnlySpan<byte> message) => key.SignData(message, HashAlgorithmName.SHA256);
    public void Dispose() => key.Dispose();
}

public sealed class WindowsCngDeviceIdentity : IDeviceIdentity
{
    private static readonly Regex ValidKeyName = new("^[A-Za-z0-9._-]{1,80}$", RegexOptions.CultureInvariant);
    private readonly ECDsaCng key;

    private WindowsCngDeviceIdentity(ECDsaCng key) => this.key = key;

    public string PublicKeySpki => Convert.ToBase64String(key.ExportSubjectPublicKeyInfo());

    public static WindowsCngDeviceIdentity OpenOrCreate(string keyName, bool machineScope = false)
    {
        if (!OperatingSystem.IsWindows()) throw new PlatformNotSupportedException("Windows CNG identity requires Windows.");
        if (!ValidKeyName.IsMatch(keyName)) throw new ArgumentException("设备密钥名格式无效。", nameof(keyName));
        var options = machineScope ? CngKeyOpenOptions.MachineKey : CngKeyOpenOptions.None;
        CngKey cngKey;
        if (CngKey.Exists(keyName, CngProvider.MicrosoftSoftwareKeyStorageProvider, options))
        {
            cngKey = CngKey.Open(keyName, CngProvider.MicrosoftSoftwareKeyStorageProvider, options);
        }
        else
        {
            var creation = new CngKeyCreationParameters
            {
                Provider = CngProvider.MicrosoftSoftwareKeyStorageProvider,
                ExportPolicy = CngExportPolicies.None,
                KeyUsage = CngKeyUsages.Signing,
                KeyCreationOptions = machineScope ? CngKeyCreationOptions.MachineKey : CngKeyCreationOptions.None,
            };
            cngKey = CngKey.Create(CngAlgorithm.ECDsaP256, keyName, creation);
        }
        return new WindowsCngDeviceIdentity(new ECDsaCng(cngKey));
    }

    public byte[] Sign(ReadOnlySpan<byte> message) => key.SignData(message, HashAlgorithmName.SHA256);
    public void Dispose() => key.Dispose();
}
