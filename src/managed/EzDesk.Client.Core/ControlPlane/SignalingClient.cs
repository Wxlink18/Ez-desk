using System.Net.WebSockets;
using System.Text.Json;

namespace EzDesk.Client.Core.ControlPlane;

public sealed class SignalingClient(ClientWebSocket socket) : IAsyncDisposable
{
    private const int MaximumMessageBytes = 64 * 1024;
    private readonly SemaphoreSlim sendLock = new(1, 1);

    public async Task SendAsync<T>(string type, Guid sessionId, ulong sequence, T payload,
        CancellationToken cancellationToken = default)
    {
        if (sessionId == Guid.Empty || sequence == 0) throw new ArgumentException("会话 ID 和序列号必须有效。");
        var bytes = JsonSerializer.SerializeToUtf8Bytes(new { type, sessionId, sequence, payload },
            new JsonSerializerOptions(JsonSerializerDefaults.Web));
        if (bytes.Length > MaximumMessageBytes) throw new ArgumentOutOfRangeException(nameof(payload), "信令消息超过 64 KiB。 ");
        await sendLock.WaitAsync(cancellationToken);
        try { await socket.SendAsync(bytes, WebSocketMessageType.Text, true, cancellationToken); }
        finally { sendLock.Release(); }
    }

    public async Task<JsonDocument> ReceiveAsync(CancellationToken cancellationToken = default)
    {
        var buffer = new byte[MaximumMessageBytes];
        var count = 0;
        while (true)
        {
            var result = await socket.ReceiveAsync(buffer.AsMemory(count), cancellationToken);
            if (result.MessageType == WebSocketMessageType.Close)
                throw new WebSocketException("信令连接已关闭。");
            if (result.MessageType != WebSocketMessageType.Text)
                throw new WebSocketException("信令服务器返回了非文本消息。");
            count += result.Count;
            if (count == buffer.Length && !result.EndOfMessage)
                throw new WebSocketException("信令消息超过 64 KiB。");
            if (result.EndOfMessage) return JsonDocument.Parse(buffer.AsMemory(0, count));
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (socket.State == WebSocketState.Open)
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(2));
            try { await socket.CloseAsync(WebSocketCloseStatus.NormalClosure, "client shutdown", timeout.Token); }
            catch (OperationCanceledException) { socket.Abort(); }
            catch (WebSocketException) { }
        }
        socket.Dispose();
        sendLock.Dispose();
    }
}
