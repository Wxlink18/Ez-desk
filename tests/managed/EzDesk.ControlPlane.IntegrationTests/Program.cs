using System.Net;
using System.Net.Http.Json;
using System.Net.WebSockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EzDesk.Client.Core.ControlPlane;

if (args.Length != 3 || !Uri.TryCreate(args[0], UriKind.Absolute, out var baseUri))
{
    Console.Error.WriteLine("Usage: EzDesk.ControlPlane.IntegrationTests <base-url> <bootstrap-key> <turn-secret>");
    return 2;
}

using var http = new HttpClient { BaseAddress = baseUri, Timeout = TimeSpan.FromSeconds(5) };
var bootstrapKey = args[1];
var turnSecret = args[2];
using (var unauthorizedBootstrap = await http.PostAsJsonAsync(
    "/api/v1/bootstrap/registration-tokens", new { lifetimeMinutes = 10 }))
    Require(unauthorizedBootstrap.StatusCode == HttpStatusCode.Unauthorized, "bootstrap endpoint accepted no key");
var viewer = await BootstrapOperatorAsync("M8 Viewer", "Viewer");
var operatorUser = await BootstrapOperatorAsync("M8 Operator", "Operator");
var administrator = await BootstrapOperatorAsync("M8 Administrator", "Admin");
using var controller = await RegisterAndAuthenticateAsync("M5 Controller");
using var controlled = await RegisterAndAuthenticateAsync("M5 Controlled");
var sdk = new ControlPlaneClient(http);
using var sdkIdentity = new EphemeralDeviceIdentity();
var sdkRegistrationToken = await IssueRegistrationTokenAsync();
var sdkDevice = await sdk.RegisterAsync(sdkRegistrationToken, "M5 Managed SDK", sdkIdentity);
var sdkAccess = await sdk.AuthenticateAsync(sdkDevice.DeviceId, sdkIdentity);
Require(!string.IsNullOrWhiteSpace(sdkAccess.AccessToken), "managed control-plane SDK authentication failed");

using (var tamperedRequest = new HttpRequestMessage(HttpMethod.Get, "/api/v1/sessions/pending"))
{
    Authorize(tamperedRequest, controller.Token + "x");
    Require((await http.SendAsync(tamperedRequest)).StatusCode == HttpStatusCode.Unauthorized,
        "tampered device token accepted");
}

var controllerAccess = new DeviceAccess(controller.Id, controller.Token, DateTimeOffset.UtcNow.AddMinutes(15));
var controlledAccess = new DeviceAccess(controlled.Id, controlled.Token, DateTimeOffset.UtcNow.AddMinutes(15));
var session = await sdk.CreateSessionAsync(controllerAccess, controlled.Id);

using (var forbiddenApprove = new HttpRequestMessage(HttpMethod.Post,
    $"/api/v1/sessions/{session.SessionId}/approve") { Content = JsonContent.Create(new { }) })
{
    Authorize(forbiddenApprove, controller.Token);
    Require((await http.SendAsync(forbiddenApprove)).StatusCode == HttpStatusCode.Forbidden,
        "controller approved its own request");
}

var pending = await sdk.GetPendingSessionsAsync(controlledAccess);
Require(pending.Count == 1 && pending[0].SessionId == session.SessionId, "pending session mismatch");

Require((await sdk.ApproveSessionAsync(controlledAccess, session.SessionId)).State == "active",
    "session was not activated");

var turn = await sdk.GetTurnCredentialsAsync(controllerAccess, session.SessionId);
Require(turn.Urls.Length >= 2 && !string.IsNullOrWhiteSpace(turn.Credential) &&
    turn.Username.EndsWith(controller.Id.ToString("N"), StringComparison.Ordinal), "TURN credential mismatch");
var expectedTurnCredential = HMACSHA1.HashData(
    Encoding.UTF8.GetBytes(turnSecret), Encoding.UTF8.GetBytes(turn.Username));
Require(CryptographicOperations.FixedTimeEquals(expectedTurnCredential,
    Convert.FromBase64String(turn.Credential)), "TURN REST HMAC mismatch");

await using var controllerSocket = await sdk.ConnectSignalingAsync(controllerAccess);
await using var controlledSocket = await sdk.ConnectSignalingAsync(controlledAccess);
await controllerSocket.SendAsync("session.offer", session.SessionId, 1, new { type = "offer", sdp = "v=0" });
using var routedOffer = await controlledSocket.ReceiveAsync();
Require(routedOffer.RootElement.GetProperty("type").GetString() == "session.offer" &&
    routedOffer.RootElement.GetProperty("fromDeviceId").GetGuid() == controller.Id,
    "authenticated offer was not routed");

await controllerSocket.SendAsync("session.offer", session.SessionId, 1, new { type = "offer", sdp = "v=0" });
using var replay = await controllerSocket.ReceiveAsync();
Require(replay.RootElement.GetProperty("code").GetString() == "replay-detected", "signaling replay accepted");

using (var unauthenticatedAdmin = await http.GetAsync("/api/v1/admin/devices"))
    Require(unauthenticatedAdmin.StatusCode == HttpStatusCode.Forbidden, "admin API accepted no operator key");
using (var viewerDevices = new HttpRequestMessage(HttpMethod.Get, "/api/v1/admin/devices"))
{
    AuthorizeOperator(viewerDevices, viewer.ApiKey);
    using var response = await http.SendAsync(viewerDevices);
    response.EnsureSuccessStatusCode();
    var inventory = await ReadAsync<AdminDeviceDto[]>(response);
    Require(inventory.Any(value => value.DeviceId == controller.Id) &&
            inventory.Any(value => value.DeviceId == controlled.Id) &&
            inventory.Any(value => value.DeviceId == sdkDevice.DeviceId),
        "viewer device inventory mismatch");
}
using (var forbiddenMutation = new HttpRequestMessage(HttpMethod.Patch,
    $"/api/v1/admin/devices/{sdkDevice.DeviceId}/enabled") { Content = JsonContent.Create(new { enabled = false }) })
{
    AuthorizeOperator(forbiddenMutation, viewer.ApiKey);
    var forbiddenStatus = (await http.SendAsync(forbiddenMutation)).StatusCode;
    Require(forbiddenStatus == HttpStatusCode.Forbidden,
        $"viewer mutation returned {(int)forbiddenStatus} instead of 403");
}
await SetDeviceEnabledAsync(operatorUser.ApiKey, sdkDevice.DeviceId, false);
using (var disabledDeviceRequest = new HttpRequestMessage(HttpMethod.Get, "/api/v1/sessions/pending"))
{
    Authorize(disabledDeviceRequest, sdkAccess.AccessToken);
    Require((await http.SendAsync(disabledDeviceRequest)).StatusCode == HttpStatusCode.Unauthorized,
        "disabled device token remained authorized");
}
await SetDeviceEnabledAsync(operatorUser.ApiKey, sdkDevice.DeviceId, true);

using (var createByAdmin = new HttpRequestMessage(HttpMethod.Post, "/api/v1/admin/operators")
    { Content = JsonContent.Create(new { name = "M8 Auditor", role = "Viewer" }) })
{
    AuthorizeOperator(createByAdmin, administrator.ApiKey);
    using var response = await http.SendAsync(createByAdmin);
    response.EnsureSuccessStatusCode();
    var auditor = await ReadAsync<OperatorDto>(response);
    Require(auditor.Role == "Viewer", "admin did not create viewer");
    using var disableAuditor = new HttpRequestMessage(HttpMethod.Patch,
        $"/api/v1/admin/operators/{auditor.OperatorId}/enabled") { Content = JsonContent.Create(new { enabled = false }) };
    AuthorizeOperator(disableAuditor, administrator.ApiKey);
    (await http.SendAsync(disableAuditor)).EnsureSuccessStatusCode();
    using var revokedRequest = new HttpRequestMessage(HttpMethod.Get, "/api/v1/admin/devices");
    AuthorizeOperator(revokedRequest, auditor.ApiKey);
    Require((await http.SendAsync(revokedRequest)).StatusCode == HttpStatusCode.Forbidden,
        "disabled operator key remained authorized");
}
using (var auditRequest = new HttpRequestMessage(HttpMethod.Get, "/api/v1/admin/audit?limit=20"))
{
    AuthorizeOperator(auditRequest, viewer.ApiKey);
    using var response = await http.SendAsync(auditRequest);
    response.EnsureSuccessStatusCode();
    var audit = await ReadAsync<AuditDto[]>(response);
    Require(audit.Length >= 8 && audit.All(value => value.IntegrityValid), "audit integrity verification failed");
}
var metrics = await http.GetStringAsync("/metrics");
Require(metrics.Contains("ezdesk_http_requests_total", StringComparison.Ordinal) &&
        metrics.Contains("ezdesk_audit_events_total", StringComparison.Ordinal),
    "Prometheus metrics are missing");

Console.WriteLine("M8 control-plane integration passed: RBAC=passed device-revoke=passed audit=verified metrics=exported");
Console.WriteLine(JsonSerializer.Serialize(new
{
    stage = "M8", status = "passed", devices = 3, managedSdk = true, session = session.SessionId,
    turnUrls = turn.Urls.Length, signalingReplayRejected = true, rbac = true, auditIntegrity = true,
}));
return 0;

async Task<TestDevice> RegisterAndAuthenticateAsync(string name)
{
    using var key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
    var registrationTokenValue = await IssueRegistrationTokenAsync();
    var registrationToken = new RegistrationTokenDto(registrationTokenValue);
    var publicKey = Convert.ToBase64String(key.ExportSubjectPublicKeyInfo());
    var registrationProof = Encoding.UTF8.GetBytes(
        $"ezdesk-register-v1\n{registrationToken.Token}\n{name}\n{publicKey}");
    var registrationRequest = new
    {
        token = registrationToken.Token, name, publicKeySpki = publicKey,
        signature = Convert.ToBase64String(key.SignData(registrationProof, HashAlgorithmName.SHA256)),
    };
    var invalidProofRequest = new
    {
        token = registrationToken.Token, name, publicKeySpki = publicKey,
        signature = Convert.ToBase64String(RandomNumberGenerator.GetBytes(64)),
    };
    var invalidProof = await http.PostAsJsonAsync("/api/v1/devices/register", invalidProofRequest);
    Require(invalidProof.StatusCode == HttpStatusCode.Unauthorized, "invalid device proof accepted");
    var registered = await http.PostAsJsonAsync("/api/v1/devices/register", registrationRequest);
    registered.EnsureSuccessStatusCode();
    var device = await ReadAsync<RegisteredDeviceDto>(registered);
    var replayedRegistration = await http.PostAsJsonAsync("/api/v1/devices/register", registrationRequest);
    Require(replayedRegistration.StatusCode == HttpStatusCode.Unauthorized, "registration token replay accepted");

    var challengeResponse = await http.PostAsJsonAsync($"/api/v1/devices/{device.DeviceId}/challenges", new { });
    challengeResponse.EnsureSuccessStatusCode();
    var challenge = await ReadAsync<ChallengeDto>(challengeResponse);
    var authenticationProof = Encoding.UTF8.GetBytes(
        $"ezdesk-auth-v1\n{device.DeviceId:N}\n{challenge.ChallengeId:N}\n{challenge.Nonce}");
    var authenticationRequest = new
    {
        challengeId = challenge.ChallengeId,
        signature = Convert.ToBase64String(key.SignData(authenticationProof, HashAlgorithmName.SHA256)),
    };
    var authenticated = await http.PostAsJsonAsync(
        $"/api/v1/devices/{device.DeviceId}/authenticate", authenticationRequest);
    authenticated.EnsureSuccessStatusCode();
    var token = await ReadAsync<AuthenticationDto>(authenticated);
    var replayedChallenge = await http.PostAsJsonAsync(
        $"/api/v1/devices/{device.DeviceId}/authenticate", authenticationRequest);
    Require(replayedChallenge.StatusCode == HttpStatusCode.Unauthorized, "device challenge replay accepted");

    // 将私钥复制进返回对象，模拟设备本地长期身份；服务端始终只保存 SPKI 公钥。
    var exportedPrivateKey = key.ExportPkcs8PrivateKey();
    var persistedKey = ECDsa.Create();
    persistedKey.ImportPkcs8PrivateKey(exportedPrivateKey, out _);
    CryptographicOperations.ZeroMemory(exportedPrivateKey);
    return new TestDevice(device.DeviceId, token.AccessToken, persistedKey);
}

async Task<string> IssueRegistrationTokenAsync()
{
    using var request = new HttpRequestMessage(HttpMethod.Post, "/api/v1/bootstrap/registration-tokens")
    { Content = JsonContent.Create(new { lifetimeMinutes = 10 }) };
    request.Headers.TryAddWithoutValidation("X-EzDesk-Bootstrap-Key", bootstrapKey);
    using var response = await http.SendAsync(request);
    response.EnsureSuccessStatusCode();
    return (await ReadAsync<RegistrationTokenDto>(response)).Token;
}

async Task<OperatorDto> BootstrapOperatorAsync(string name, string role)
{
    using var request = new HttpRequestMessage(HttpMethod.Post, "/api/v1/bootstrap/operators")
        { Content = JsonContent.Create(new { name, role }) };
    request.Headers.TryAddWithoutValidation("X-EzDesk-Bootstrap-Key", bootstrapKey);
    using var response = await http.SendAsync(request);
    response.EnsureSuccessStatusCode();
    return await ReadAsync<OperatorDto>(response);
}

async Task SetDeviceEnabledAsync(string apiKey, Guid deviceId, bool enabled)
{
    using var request = new HttpRequestMessage(HttpMethod.Patch, $"/api/v1/admin/devices/{deviceId}/enabled")
        { Content = JsonContent.Create(new { enabled }) };
    AuthorizeOperator(request, apiKey);
    using var response = await http.SendAsync(request);
    response.EnsureSuccessStatusCode();
}

static void Authorize(HttpRequestMessage request, string token) =>
    request.Headers.TryAddWithoutValidation("Authorization", $"EzDesk {token}");

static void AuthorizeOperator(HttpRequestMessage request, string apiKey) =>
    request.Headers.TryAddWithoutValidation("Authorization", $"EzDesk-Admin {apiKey}");

static async Task<T> ReadAsync<T>(HttpResponseMessage response) =>
    await response.Content.ReadFromJsonAsync<T>(new JsonSerializerOptions(JsonSerializerDefaults.Web)) ??
    throw new InvalidOperationException($"Missing {typeof(T).Name} response body.");

static void Require(bool condition, string message)
{
    if (!condition) throw new InvalidOperationException(message);
}

sealed record RegistrationTokenDto(string Token);
sealed record RegisteredDeviceDto(Guid DeviceId);
sealed record ChallengeDto(Guid ChallengeId, string Nonce);
sealed record AuthenticationDto(string AccessToken);
sealed record SessionDto(Guid SessionId, string State);
sealed record TurnDto(string[] Urls, string Username, string Credential);
sealed record TestDevice(Guid Id, string Token, ECDsa Key) : IDisposable
{
    public void Dispose() => Key.Dispose();
}
sealed record OperatorDto(Guid OperatorId, string Name, string Role, string ApiKey);
sealed record AdminDeviceDto(Guid DeviceId, string Name, bool Enabled);
sealed record AuditDto(Guid EventId, string Action, bool IntegrityValid);
