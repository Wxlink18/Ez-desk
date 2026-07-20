using System.Security.Cryptography;
using System.Text;
using EzDesk.ControlPlane.Configuration;
using EzDesk.ControlPlane.Contracts;
using EzDesk.ControlPlane.Data;
using Microsoft.EntityFrameworkCore;
using Microsoft.Extensions.Options;

namespace EzDesk.ControlPlane.Security;

public enum IdentityFailure
{
    None,
    InvalidRequest,
    InvalidOrExpiredToken,
    InvalidProof,
    DuplicateDevice,
    DeviceNotFound,
    DeviceDisabled,
    InvalidOrExpiredChallenge,
}

public sealed record IdentityResult<T>(T? Value, IdentityFailure Failure)
{
    public bool Succeeded => Failure == IdentityFailure.None;
    public static IdentityResult<T> Success(T value) => new(value, IdentityFailure.None);
    public static IdentityResult<T> Fail(IdentityFailure failure) => new(default, failure);
}

public sealed class DeviceIdentityService(
    ControlPlaneDbContext database,
    IOptions<SecurityOptions> securityOptions,
    DeviceTokenService tokens,
    TimeProvider timeProvider)
{
    private readonly SecurityOptions options = securityOptions.Value;

    public async Task<IssueRegistrationTokenResponse> IssueRegistrationTokenAsync(
        int lifetimeMinutes, CancellationToken cancellationToken)
    {
        lifetimeMinutes = Math.Clamp(lifetimeMinutes, 1, 60);
        var now = timeProvider.GetUtcNow();
        var raw = $"ezr_{Base64Url.Encode(RandomNumberGenerator.GetBytes(32))}";
        database.RegistrationTokens.Add(new RegistrationTokenEntity
        {
            Id = Guid.NewGuid(), TokenHash = HashRegistrationToken(raw),
            ExpiresAtUtc = now.AddMinutes(lifetimeMinutes),
        });
        await database.SaveChangesAsync(cancellationToken);
        return new IssueRegistrationTokenResponse(raw, now.AddMinutes(lifetimeMinutes));
    }

    public async Task<IdentityResult<RegisterDeviceResponse>> RegisterAsync(
        RegisterDeviceRequest request, CancellationToken cancellationToken)
    {
        if (string.IsNullOrWhiteSpace(request.Token) || string.IsNullOrWhiteSpace(request.Name) ||
            request.Name.Trim().Length is < 1 or > 100 || request.PublicKeySpki.Length > 2_048)
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.InvalidRequest);
        byte[] publicKey;
        byte[] signature;
        try
        {
            publicKey = Convert.FromBase64String(request.PublicKeySpki);
            signature = Convert.FromBase64String(request.Signature);
        }
        catch (FormatException)
        {
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.InvalidRequest);
        }
        if (publicKey.Length is < 64 or > 1_024 || signature.Length is < 32 or > 256)
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.InvalidRequest);

        var now = timeProvider.GetUtcNow();
        var tokenHash = HashRegistrationToken(request.Token);
        var registration = await database.RegistrationTokens.SingleOrDefaultAsync(
            value => value.TokenHash == tokenHash, cancellationToken);
        if (registration is null || registration.UsedAtUtc is not null || registration.ExpiresAtUtc <= now)
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.InvalidOrExpiredToken);

        var canonical = RegistrationProof(request.Token, request.Name.Trim(), request.PublicKeySpki);
        if (!VerifySignature(publicKey, canonical, signature))
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.InvalidProof);

        var thumbprint = Convert.ToHexString(SHA256.HashData(publicKey));
        if (await database.Devices.AnyAsync(value => value.PublicKeyThumbprint == thumbprint, cancellationToken))
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.DuplicateDevice);

        var device = new DeviceEntity
        {
            Id = Guid.NewGuid(), Name = request.Name.Trim(), PublicKeySpki = request.PublicKeySpki,
            PublicKeyThumbprint = thumbprint, CreatedAtUtc = now,
        };
        registration.UsedAtUtc = now;
        ++registration.Revision;
        database.Devices.Add(device);
        try { await database.SaveChangesAsync(cancellationToken); }
        catch (DbUpdateConcurrencyException)
        {
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.InvalidOrExpiredToken);
        }
        catch (DbUpdateException)
        {
            return IdentityResult<RegisterDeviceResponse>.Fail(IdentityFailure.DuplicateDevice);
        }
        return IdentityResult<RegisterDeviceResponse>.Success(new(device.Id, thumbprint));
    }

    public async Task<IdentityResult<DeviceChallengeResponse>> IssueChallengeAsync(
        Guid deviceId, CancellationToken cancellationToken)
    {
        var device = await database.Devices.FindAsync([deviceId], cancellationToken);
        if (device is null) return IdentityResult<DeviceChallengeResponse>.Fail(IdentityFailure.DeviceNotFound);
        if (!device.Enabled) return IdentityResult<DeviceChallengeResponse>.Fail(IdentityFailure.DeviceDisabled);
        var now = timeProvider.GetUtcNow();
        var challenge = new DeviceChallengeEntity
        {
            Id = Guid.NewGuid(), DeviceId = deviceId, Nonce = Base64Url.Encode(RandomNumberGenerator.GetBytes(32)),
            ExpiresAtUtc = now.AddSeconds(options.ChallengeLifetimeSeconds),
        };
        database.DeviceChallenges.Add(challenge);
        await database.SaveChangesAsync(cancellationToken);
        return IdentityResult<DeviceChallengeResponse>.Success(
            new(challenge.Id, challenge.Nonce, challenge.ExpiresAtUtc));
    }

    public async Task<IdentityResult<AuthenticateDeviceResponse>> AuthenticateAsync(
        Guid deviceId, AuthenticateDeviceRequest request, CancellationToken cancellationToken)
    {
        var now = timeProvider.GetUtcNow();
        var device = await database.Devices.FindAsync([deviceId], cancellationToken);
        if (device is null) return IdentityResult<AuthenticateDeviceResponse>.Fail(IdentityFailure.DeviceNotFound);
        if (!device.Enabled) return IdentityResult<AuthenticateDeviceResponse>.Fail(IdentityFailure.DeviceDisabled);
        var challenge = await database.DeviceChallenges.SingleOrDefaultAsync(
            value => value.Id == request.ChallengeId && value.DeviceId == deviceId, cancellationToken);
        if (challenge is null || challenge.UsedAtUtc is not null || challenge.ExpiresAtUtc <= now)
            return IdentityResult<AuthenticateDeviceResponse>.Fail(IdentityFailure.InvalidOrExpiredChallenge);
        byte[] signature;
        byte[] publicKey;
        try
        {
            signature = Convert.FromBase64String(request.Signature);
            publicKey = Convert.FromBase64String(device.PublicKeySpki);
        }
        catch (FormatException)
        {
            return IdentityResult<AuthenticateDeviceResponse>.Fail(IdentityFailure.InvalidProof);
        }
        if (!VerifySignature(publicKey, AuthenticationProof(deviceId, challenge.Id, challenge.Nonce), signature))
            return IdentityResult<AuthenticateDeviceResponse>.Fail(IdentityFailure.InvalidProof);

        challenge.UsedAtUtc = now;
        device.LastAuthenticatedAtUtc = now;
        ++challenge.Revision;
        ++device.Revision;
        try { await database.SaveChangesAsync(cancellationToken); }
        catch (DbUpdateConcurrencyException)
        {
            return IdentityResult<AuthenticateDeviceResponse>.Fail(IdentityFailure.InvalidOrExpiredChallenge);
        }
        var token = tokens.Issue(deviceId);
        return IdentityResult<AuthenticateDeviceResponse>.Success(new(token,
            now.AddMinutes(options.DeviceTokenLifetimeMinutes)));
    }

    public static byte[] RegistrationProof(string token, string name, string publicKeySpki) =>
        Encoding.UTF8.GetBytes($"ezdesk-register-v1\n{token}\n{name}\n{publicKeySpki}");

    public static byte[] AuthenticationProof(Guid deviceId, Guid challengeId, string nonce) =>
        Encoding.UTF8.GetBytes($"ezdesk-auth-v1\n{deviceId:N}\n{challengeId:N}\n{nonce}");

    private string HashRegistrationToken(string token) => Convert.ToHexString(
        HMACSHA256.HashData(Encoding.UTF8.GetBytes(options.RegistrationPepper), Encoding.UTF8.GetBytes(token)));

    private static bool VerifySignature(byte[] publicKey, byte[] message, byte[] signature)
    {
        try
        {
            using var ecdsa = ECDsa.Create();
            ecdsa.ImportSubjectPublicKeyInfo(publicKey, out var bytesRead);
            return bytesRead == publicKey.Length && ecdsa.KeySize == 256 &&
                ecdsa.VerifyData(message, signature, HashAlgorithmName.SHA256);
        }
        catch (CryptographicException)
        {
            return false;
        }
    }
}
