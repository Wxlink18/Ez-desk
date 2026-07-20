using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Net.WebSockets;
using System.Text;
using System.Text.Json;

namespace EzDesk.Client.Core.ControlPlane;

public sealed record RegisteredDevice(Guid DeviceId, string PublicKeyThumbprint);
public sealed record DeviceAccess(Guid DeviceId, string AccessToken, DateTimeOffset ExpiresAtUtc);
public sealed record RemoteSessionInfo(
    Guid SessionId, Guid ControllerDeviceId, Guid ControlledDeviceId, string Permission,
    string State, DateTimeOffset CreatedAtUtc, DateTimeOffset ExpiresAtUtc);
public sealed record TurnCredentials(string[] Urls, string Username, string Credential, DateTimeOffset ExpiresAtUtc);

public sealed class ControlPlaneClient(HttpClient http)
{
    public async Task<RegisteredDevice> RegisterAsync(
        string registrationToken, string name, IDeviceIdentity identity,
        CancellationToken cancellationToken = default)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(registrationToken);
        ArgumentException.ThrowIfNullOrWhiteSpace(name);
        ArgumentNullException.ThrowIfNull(identity);
        var publicKey = identity.PublicKeySpki;
        var proof = Encoding.UTF8.GetBytes($"ezdesk-register-v1\n{registrationToken}\n{name}\n{publicKey}");
        using var response = await http.PostAsJsonAsync("/api/v1/devices/register", new
        {
            token = registrationToken, name, publicKeySpki = publicKey,
            signature = Convert.ToBase64String(identity.Sign(proof)),
        }, cancellationToken);
        await EnsureSuccessAsync(response, cancellationToken);
        return await ReadAsync<RegisteredDevice>(response, cancellationToken);
    }

    public async Task<DeviceAccess> AuthenticateAsync(
        Guid deviceId, IDeviceIdentity identity, CancellationToken cancellationToken = default)
    {
        using var challengeResponse = await http.PostAsJsonAsync(
            $"/api/v1/devices/{deviceId}/challenges", new { }, cancellationToken);
        await EnsureSuccessAsync(challengeResponse, cancellationToken);
        var challenge = await ReadAsync<DeviceChallenge>(challengeResponse, cancellationToken);
        var proof = Encoding.UTF8.GetBytes(
            $"ezdesk-auth-v1\n{deviceId:N}\n{challenge.ChallengeId:N}\n{challenge.Nonce}");
        using var response = await http.PostAsJsonAsync($"/api/v1/devices/{deviceId}/authenticate", new
        {
            challengeId = challenge.ChallengeId,
            signature = Convert.ToBase64String(identity.Sign(proof)),
        }, cancellationToken);
        await EnsureSuccessAsync(response, cancellationToken);
        var access = await ReadAsync<AccessTokenResponse>(response, cancellationToken);
        return new(deviceId, access.AccessToken, access.ExpiresAtUtc);
    }

    public async Task<RemoteSessionInfo> CreateSessionAsync(
        DeviceAccess access, Guid controlledDeviceId, string permission = "control",
        int lifetimeMinutes = 30, CancellationToken cancellationToken = default)
    {
        using var request = Authorized(HttpMethod.Post, "/api/v1/sessions", access.AccessToken,
            JsonContent.Create(new { controlledDeviceId, permission, lifetimeMinutes }));
        using var response = await http.SendAsync(request, cancellationToken);
        await EnsureSuccessAsync(response, cancellationToken);
        return await ReadAsync<RemoteSessionInfo>(response, cancellationToken);
    }

    public async Task<IReadOnlyList<RemoteSessionInfo>> GetPendingSessionsAsync(
        DeviceAccess access, CancellationToken cancellationToken = default)
    {
        using var request = Authorized(HttpMethod.Get, "/api/v1/sessions/pending", access.AccessToken);
        using var response = await http.SendAsync(request, cancellationToken);
        await EnsureSuccessAsync(response, cancellationToken);
        return await ReadAsync<RemoteSessionInfo[]>(response, cancellationToken);
    }

    public async Task<RemoteSessionInfo> ApproveSessionAsync(
        DeviceAccess access, Guid sessionId, CancellationToken cancellationToken = default)
    {
        using var request = Authorized(HttpMethod.Post, $"/api/v1/sessions/{sessionId}/approve",
            access.AccessToken, JsonContent.Create(new { }));
        using var response = await http.SendAsync(request, cancellationToken);
        await EnsureSuccessAsync(response, cancellationToken);
        return await ReadAsync<RemoteSessionInfo>(response, cancellationToken);
    }

    public async Task<TurnCredentials> GetTurnCredentialsAsync(
        DeviceAccess access, Guid sessionId, CancellationToken cancellationToken = default)
    {
        using var request = Authorized(HttpMethod.Get, $"/api/v1/sessions/{sessionId}/turn-credentials",
            access.AccessToken);
        using var response = await http.SendAsync(request, cancellationToken);
        await EnsureSuccessAsync(response, cancellationToken);
        return await ReadAsync<TurnCredentials>(response, cancellationToken);
    }

    public async Task<SignalingClient> ConnectSignalingAsync(
        DeviceAccess access, CancellationToken cancellationToken = default)
    {
        var socket = new ClientWebSocket();
        socket.Options.AddSubProtocol("ezdesk-signaling-v1");
        socket.Options.SetRequestHeader("Authorization", $"EzDesk {access.AccessToken}");
        var baseUri = http.BaseAddress ?? throw new InvalidOperationException("HttpClient.BaseAddress is required.");
        var uri = new UriBuilder(baseUri)
        {
            Scheme = baseUri.Scheme == "https" ? "wss" : "ws", Path = "/ws/v1/signaling",
        }.Uri;
        try
        {
            await socket.ConnectAsync(uri, cancellationToken);
            return new SignalingClient(socket);
        }
        catch
        {
            socket.Dispose();
            throw;
        }
    }

    private static HttpRequestMessage Authorized(HttpMethod method, string path, string token,
        HttpContent? content = null)
    {
        var request = new HttpRequestMessage(method, path) { Content = content };
        request.Headers.Authorization = new AuthenticationHeaderValue("EzDesk", token);
        return request;
    }

    private static async Task<T> ReadAsync<T>(HttpResponseMessage response, CancellationToken cancellationToken) =>
        await response.Content.ReadFromJsonAsync<T>(new JsonSerializerOptions(JsonSerializerDefaults.Web), cancellationToken) ??
        throw new ControlPlaneException(response.StatusCode, "控制平面响应缺少正文。");

    private static async Task EnsureSuccessAsync(HttpResponseMessage response, CancellationToken cancellationToken)
    {
        if (response.IsSuccessStatusCode) return;
        var detail = await response.Content.ReadAsStringAsync(cancellationToken);
        throw new ControlPlaneException(response.StatusCode,
            $"控制平面请求失败：{(int)response.StatusCode} {response.ReasonPhrase} {detail}".Trim());
    }

    private sealed record DeviceChallenge(Guid ChallengeId, string Nonce, DateTimeOffset ExpiresAtUtc);
    private sealed record AccessTokenResponse(string AccessToken, DateTimeOffset ExpiresAtUtc);
}

public sealed class ControlPlaneException(System.Net.HttpStatusCode statusCode, string message) : Exception(message)
{
    public System.Net.HttpStatusCode StatusCode { get; } = statusCode;
}
