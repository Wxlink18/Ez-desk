using System.Security.Cryptography;
using System.Text;
using EzDesk.ControlPlane.Configuration;
using Microsoft.Extensions.Options;

namespace EzDesk.ControlPlane.Security;

public sealed class BootstrapAuthorizationService(IOptions<SecurityOptions> options)
{
    private readonly byte[] expected = SHA256.HashData(Encoding.UTF8.GetBytes(options.Value.BootstrapAdminKey));

    public bool IsAuthorized(HttpContext context)
    {
        var supplied = context.Request.Headers["X-EzDesk-Bootstrap-Key"].ToString();
        if (string.IsNullOrEmpty(supplied)) return false;
        var actual = SHA256.HashData(Encoding.UTF8.GetBytes(supplied));
        return CryptographicOperations.FixedTimeEquals(expected, actual);
    }
}
