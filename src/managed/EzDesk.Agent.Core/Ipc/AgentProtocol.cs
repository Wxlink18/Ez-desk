using System.Buffers.Binary;
using System.Text.Json;

namespace EzDesk.Agent.Ipc;

public static class AgentProtocol
{
    public const uint Magic = 0x50495A45; // Little-endian bytes: EZIP (EzDesk IPC).
    public const ushort Version = 1;
    public const int HeaderSize = 36;
    public const int MaximumPayloadSize = 64 * 1024;

    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web)
    {
        MaxDepth = 16,
        PropertyNameCaseInsensitive = false,
    };

    public static byte[] SerializePayload<T>(T value) => JsonSerializer.SerializeToUtf8Bytes(value, JsonOptions);

    public static T DeserializePayload<T>(AgentFrame frame) where T : class =>
        JsonSerializer.Deserialize<T>(frame.Payload, JsonOptions) ??
        throw new AgentProtocolException("IPC JSON payload is empty.");

    public static async ValueTask WriteAsync(Stream stream, AgentFrame frame, CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(stream);
        if (!Enum.IsDefined(frame.Type) || frame.Payload.Length > MaximumPayloadSize)
            throw new AgentProtocolException("IPC message type or payload length is invalid.");

        var header = new byte[HeaderSize];
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(0, 4), Magic);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(4, 2), Version);
        BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(6, 2), (ushort)frame.Type);
        BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(8, 4), frame.Payload.Length);
        BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(12, 8), frame.Sequence);
        frame.CorrelationId.TryWriteBytes(header.AsSpan(20, 16));

        await stream.WriteAsync(header, cancellationToken);
        if (frame.Payload.Length != 0) await stream.WriteAsync(frame.Payload, cancellationToken);
        await stream.FlushAsync(cancellationToken);
    }

    public static async ValueTask<AgentFrame> ReadAsync(Stream stream, CancellationToken cancellationToken)
    {
        ArgumentNullException.ThrowIfNull(stream);
        var header = new byte[HeaderSize];
        await ReadExactlyAsync(stream, header, cancellationToken);

        if (BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(0, 4)) != Magic)
            throw new AgentProtocolException("IPC magic is invalid.");
        if (BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(4, 2)) != Version)
            throw new AgentProtocolException("IPC version is unsupported.");

        var rawType = BinaryPrimitives.ReadUInt16LittleEndian(header.AsSpan(6, 2));
        if (!Enum.IsDefined(typeof(AgentMessageType), rawType))
            throw new AgentProtocolException("IPC message type is unknown.");
        var payloadLength = BinaryPrimitives.ReadInt32LittleEndian(header.AsSpan(8, 4));
        if (payloadLength is < 0 or > MaximumPayloadSize)
            throw new AgentProtocolException("IPC payload exceeds the configured bound.");

        var payload = new byte[payloadLength];
        if (payloadLength != 0) await ReadExactlyAsync(stream, payload, cancellationToken);
        return new AgentFrame(
            (AgentMessageType)rawType,
            BinaryPrimitives.ReadUInt64LittleEndian(header.AsSpan(12, 8)),
            new Guid(header.AsSpan(20, 16)),
            payload);
    }

    private static async ValueTask ReadExactlyAsync(
        Stream stream,
        Memory<byte> destination,
        CancellationToken cancellationToken)
    {
        var offset = 0;
        while (offset < destination.Length)
        {
            var read = await stream.ReadAsync(destination[offset..], cancellationToken);
            if (read == 0) throw new EndOfStreamException("IPC peer closed a partial frame.");
            offset += read;
        }
    }
}
