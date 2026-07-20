using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EzDesk.ControlPlane.Configuration;
using Microsoft.Extensions.Options;

namespace EzDesk.ControlPlane.Security;

public sealed record DevicePrincipal(Guid DeviceId, DateTimeOffset ExpiresAtUtc, string TokenId);

public sealed class DeviceTokenService(IOptions<SecurityOptions> options, TimeProvider timeProvider)
{
    private static readonly byte[] Header = Encoding.UTF8.GetBytes("{\"alg\":\"HS256\",\"typ\":\"EZD\"}");
    private readonly SecurityOptions options = options.Value;

    public string Issue(Guid deviceId)
    {
        var now = timeProvider.GetUtcNow();
        var payload = JsonSerializer.SerializeToUtf8Bytes(new DeviceTokenPayload(
            "ezdesk-control-plane", "ezdesk-device", deviceId, now.ToUnixTimeSeconds(),
            now.AddMinutes(options.DeviceTokenLifetimeMinutes).ToUnixTimeSeconds(), Guid.NewGuid().ToString("N")));
        var header = Base64Url.Encode(Header);
        var body = Base64Url.Encode(payload);
        var signed = Encoding.ASCII.GetBytes($"{header}.{body}");
        var signature = HMACSHA256.HashData(Encoding.UTF8.GetBytes(options.TokenSigningKey), signed);
        return $"{header}.{body}.{Base64Url.Encode(signature)}";
    }

    public bool TryValidate(string token, out DevicePrincipal? principal)
    {
        principal = null;
        try
        {
            var parts = token.Split('.');
            if (parts.Length != 3 || parts[0] != Base64Url.Encode(Header)) return false;
            var signed = Encoding.ASCII.GetBytes($"{parts[0]}.{parts[1]}");
            var expected = HMACSHA256.HashData(Encoding.UTF8.GetBytes(options.TokenSigningKey), signed);
            var actual = Base64Url.Decode(parts[2]);
            if (!CryptographicOperations.FixedTimeEquals(expected, actual)) return false;
            var payload = JsonSerializer.Deserialize<DeviceTokenPayload>(Base64Url.Decode(parts[1]));
            var now = timeProvider.GetUtcNow().ToUnixTimeSeconds();
            if (payload is null || payload.Issuer != "ezdesk-control-plane" || payload.Audience != "ezdesk-device" ||
                payload.DeviceId == Guid.Empty || payload.ExpiresAt <= now || payload.IssuedAt > now + 30 ||
                string.IsNullOrWhiteSpace(payload.TokenId)) return false;
            principal = new DevicePrincipal(payload.DeviceId,
                DateTimeOffset.FromUnixTimeSeconds(payload.ExpiresAt), payload.TokenId);
            return true;
        }
        catch (Exception exception) when (exception is FormatException or JsonException or ArgumentException)
        {
            return false;
        }
    }

    private sealed record DeviceTokenPayload(
        [property: System.Text.Json.Serialization.JsonPropertyName("iss")] string Issuer,
        [property: System.Text.Json.Serialization.JsonPropertyName("aud")] string Audience,
        [property: System.Text.Json.Serialization.JsonPropertyName("sub")] Guid DeviceId,
        [property: System.Text.Json.Serialization.JsonPropertyName("iat")] long IssuedAt,
        [property: System.Text.Json.Serialization.JsonPropertyName("exp")] long ExpiresAt,
        [property: System.Text.Json.Serialization.JsonPropertyName("jti")] string TokenId);
}
