using System.Security.Cryptography;
using System.Text;
using EzDesk.ControlPlane.Configuration;
using EzDesk.ControlPlane.Contracts;
using Microsoft.Extensions.Options;

namespace EzDesk.ControlPlane.Sessions;

public sealed class TurnCredentialService(IOptions<SecurityOptions> options, TimeProvider timeProvider)
{
    private readonly SecurityOptions options = options.Value;

    public TurnCredentialsResponse Issue(Guid deviceId)
    {
        var expires = timeProvider.GetUtcNow().AddMinutes(options.TurnCredentialLifetimeMinutes);
        var username = $"{expires.ToUnixTimeSeconds()}:{deviceId:N}";
        // Coturn TURN REST API 规定使用 HMAC-SHA1；这是协议互操作认证，不用于内容加密。
        var credential = Convert.ToBase64String(HMACSHA1.HashData(
            Encoding.UTF8.GetBytes(options.TurnSharedSecret), Encoding.UTF8.GetBytes(username)));
        return new(options.TurnUrls, username, credential, expires);
    }
}
