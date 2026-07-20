using System.Security.Cryptography;
using System.Text;
using EzDesk.ControlPlane.Configuration;
using EzDesk.ControlPlane.Data;
using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Options;

namespace EzDesk.ControlPlane.Security;

public enum OperatorRole { Viewer = 1, Operator = 2, Admin = 3 }
public sealed record OperatorPrincipal(Guid OperatorId, string Name, OperatorRole Role);

public sealed class OperatorAuthorizationService(
    ControlPlaneDbContext database,
    IOptions<SecurityOptions> securityOptions)
{
    private readonly byte[] pepper = Encoding.UTF8.GetBytes(securityOptions.Value.AdminApiKeyPepper);

    public async Task<OperatorPrincipal?> AuthenticateAsync(
        HttpContext context, OperatorRole requiredRole, CancellationToken cancellationToken)
    {
        var authorization = context.Request.Headers.Authorization.ToString();
        const string scheme = "EzDesk-Admin ";
        if (!authorization.StartsWith(scheme, StringComparison.OrdinalIgnoreCase)) return null;
        var raw = authorization[scheme.Length..];
        if (!raw.StartsWith("eza_", StringComparison.Ordinal) || raw.Length > 256) return null;
        var hash = Hash(raw);
        var entity = await database.Operators.AsNoTracking().SingleOrDefaultAsync(
            value => value.ApiKeyHash == hash && value.Enabled, cancellationToken);
        if (entity is null || !Enum.TryParse<OperatorRole>(entity.Role, true, out var role) || role < requiredRole)
            return null;
        return new(entity.Id, entity.Name, role);
    }

    public string Hash(string raw) => Convert.ToHexString(
        HMACSHA256.HashData(pepper, Encoding.UTF8.GetBytes(raw)));
}
