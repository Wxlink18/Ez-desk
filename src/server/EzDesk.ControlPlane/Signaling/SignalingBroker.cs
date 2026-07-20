using System.Buffers;
using System.Collections.Concurrent;
using System.Net.WebSockets;
using System.Text.Json;
using EzDesk.ControlPlane.Data;
using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Signaling;

public sealed record SignalingEnvelope(string Type, Guid SessionId, ulong Sequence, JsonElement Payload);

public sealed class SignalingBroker(IServiceScopeFactory scopeFactory, ILogger<SignalingBroker> logger)
{
    private const int MaximumMessageBytes = 64 * 1024;
    private static readonly HashSet<string> AllowedTypes =
        ["session.offer", "session.answer", "session.candidate", "session.hangup"];
    private readonly ConcurrentDictionary<Guid, Connection> connections = new();

    public async Task RunAsync(Guid deviceId, WebSocket socket, CancellationToken cancellationToken)
    {
        var connection = new Connection(socket);
        if (connections.TryGetValue(deviceId, out var previous))
            await previous.CloseAsync(WebSocketCloseStatus.PolicyViolation, "replaced by a newer connection",
                cancellationToken);
        connections[deviceId] = connection;
        logger.LogInformation("Signaling connected for device {DeviceId}", deviceId);
        try
        {
            while (!cancellationToken.IsCancellationRequested && socket.State == WebSocketState.Open)
            {
                var bytes = await ReceiveMessageAsync(socket, cancellationToken);
                if (bytes is null) break;
                SignalingEnvelope? envelope;
                try
                {
                    envelope = JsonSerializer.Deserialize<SignalingEnvelope>(bytes,
                        new JsonSerializerOptions(JsonSerializerDefaults.Web));
                }
                catch (JsonException)
                {
                    await connection.SendErrorAsync("malformed-message", cancellationToken);
                    continue;
                }
                if (envelope is null || envelope.SessionId == Guid.Empty || envelope.Sequence == 0 ||
                    !AllowedTypes.Contains(envelope.Type) || envelope.Payload.ValueKind is JsonValueKind.Undefined)
                {
                    await connection.SendErrorAsync("invalid-message", cancellationToken);
                    continue;
                }
                await RouteAsync(deviceId, connection, envelope, cancellationToken);
            }
        }
        catch (WebSocketException exception)
        {
            logger.LogWarning(exception, "Signaling transport failed for device {DeviceId}", deviceId);
        }
        finally
        {
            if (connections.TryGetValue(deviceId, out var current) && ReferenceEquals(current, connection))
                connections.TryRemove(deviceId, out _);
            await connection.CloseAsync(WebSocketCloseStatus.NormalClosure, "session ended", CancellationToken.None);
            logger.LogInformation("Signaling disconnected for device {DeviceId}", deviceId);
        }
    }

    private async Task RouteAsync(Guid deviceId, Connection sender, SignalingEnvelope envelope,
        CancellationToken cancellationToken)
    {
        await using var scope = scopeFactory.CreateAsyncScope();
        var database = scope.ServiceProvider.GetRequiredService<ControlPlaneDbContext>();
        var now = scope.ServiceProvider.GetRequiredService<TimeProvider>().GetUtcNow();
        var session = await database.RemoteSessions.SingleOrDefaultAsync(value => value.Id == envelope.SessionId &&
            value.State == "active" && value.ExpiresAtUtc > now &&
            (value.ControllerDeviceId == deviceId || value.ControlledDeviceId == deviceId), cancellationToken);
        if (session is null)
        {
            await sender.SendErrorAsync("session-not-active", cancellationToken);
            return;
        }
        var fromController = session.ControllerDeviceId == deviceId;
        var lastSequence = fromController ? session.ControllerSequence : session.ControlledSequence;
        if (envelope.Sequence <= lastSequence)
        {
            await sender.SendErrorAsync("replay-detected", cancellationToken);
            return;
        }
        if (fromController) session.ControllerSequence = envelope.Sequence;
        else session.ControlledSequence = envelope.Sequence;
        if (envelope.Type == "session.hangup")
        {
            session.State = "closed";
            session.ClosedAtUtc = now;
        }
        ++session.Revision;
        try { await database.SaveChangesAsync(cancellationToken); }
        catch (DbUpdateConcurrencyException)
        {
            await sender.SendErrorAsync("concurrent-message", cancellationToken);
            return;
        }

        var peerId = fromController ? session.ControlledDeviceId : session.ControllerDeviceId;
        if (!connections.TryGetValue(peerId, out var peer))
        {
            await sender.SendErrorAsync("peer-offline", cancellationToken);
            return;
        }
        var routed = JsonSerializer.SerializeToUtf8Bytes(new
        {
            envelope.Type, envelope.SessionId, envelope.Sequence, FromDeviceId = deviceId, envelope.Payload,
        }, new JsonSerializerOptions(JsonSerializerDefaults.Web));
        await peer.SendAsync(routed, cancellationToken);
    }

    private static async Task<byte[]?> ReceiveMessageAsync(WebSocket socket, CancellationToken cancellationToken)
    {
        var rented = ArrayPool<byte>.Shared.Rent(MaximumMessageBytes);
        try
        {
            var count = 0;
            while (true)
            {
                var result = await socket.ReceiveAsync(rented.AsMemory(count, MaximumMessageBytes - count),
                    cancellationToken);
                if (result.MessageType == WebSocketMessageType.Close) return null;
                if (result.MessageType != WebSocketMessageType.Text)
                {
                    await socket.CloseAsync(WebSocketCloseStatus.InvalidMessageType, "text messages required",
                        cancellationToken);
                    return null;
                }
                count += result.Count;
                if (count == MaximumMessageBytes && !result.EndOfMessage)
                {
                    await socket.CloseAsync(WebSocketCloseStatus.MessageTooBig, "message too large", cancellationToken);
                    return null;
                }
                if (result.EndOfMessage) return rented[..count];
            }
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(rented, clearArray: true);
        }
    }

    private sealed class Connection(WebSocket socket)
    {
        private readonly SemaphoreSlim sendLock = new(1, 1);

        internal async Task SendAsync(byte[] message, CancellationToken cancellationToken)
        {
            await sendLock.WaitAsync(cancellationToken);
            try
            {
                if (socket.State == WebSocketState.Open)
                    await socket.SendAsync(message, WebSocketMessageType.Text, true, cancellationToken);
            }
            finally { sendLock.Release(); }
        }

        internal Task SendErrorAsync(string code, CancellationToken cancellationToken) =>
            SendAsync(JsonSerializer.SerializeToUtf8Bytes(new { type = "error", code }), cancellationToken);

        internal async Task CloseAsync(WebSocketCloseStatus status, string description,
            CancellationToken cancellationToken)
        {
            if (socket.State is WebSocketState.Open or WebSocketState.CloseReceived)
            {
                try { await socket.CloseAsync(status, description, cancellationToken); }
                catch (WebSocketException) { }
            }
        }
    }
}
