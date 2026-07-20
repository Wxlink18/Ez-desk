using EzDesk.ControlPlane.Data;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Security;

public sealed class DeviceAuthenticationService(DeviceTokenService tokens, ControlPlaneDbContext database)
{
    public async Task<DevicePrincipal?> AuthenticateAsync(HttpContext context, CancellationToken cancellationToken)
    {
        var authorization = context.Request.Headers.Authorization.ToString();
        const string scheme = "EzDesk ";
        if (!authorization.StartsWith(scheme, StringComparison.OrdinalIgnoreCase) ||
            !tokens.TryValidate(authorization[scheme.Length..], out var principal) || principal is null)
            return null;
        var enabled = await database.Devices.AsNoTracking().AnyAsync(
            value => value.Id == principal.DeviceId && value.Enabled, cancellationToken);
        return enabled ? principal : null;
    }

    public async Task<DevicePrincipal?> AuthenticateTokenAsync(string token, CancellationToken cancellationToken)
    {
        if (!tokens.TryValidate(token, out var principal) || principal is null) return null;
        var enabled = await database.Devices.AsNoTracking().AnyAsync(
            value => value.Id == principal.DeviceId && value.Enabled, cancellationToken);
        return enabled ? principal : null;
    }
}
