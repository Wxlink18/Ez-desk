using System.Buffers.Binary;
using System.Text;

namespace EzDesk.Agent.Collaboration;

public enum CollaborationMessageType : ushort
{
    ClipboardText = 1,
    FileManifest = 10,
    FileChunk = 11,
    FileComplete = 12,
    FileCancel = 13,
}

public abstract record CollaborationWireMessage(Guid SessionId, ulong Sequence, CollaborationMessageType Type);
public sealed record ClipboardWireMessage(Guid SessionId, ulong Sequence, ClipboardEnvelope Envelope)
    : CollaborationWireMessage(SessionId, Sequence, CollaborationMessageType.ClipboardText);
public sealed record FileManifestWireMessage(Guid SessionId, ulong Sequence, FileTransferManifest Manifest)
    : CollaborationWireMessage(SessionId, Sequence, CollaborationMessageType.FileManifest);
public sealed record FileChunkWireMessage(Guid SessionId, ulong Sequence, FileChunk Chunk)
    : CollaborationWireMessage(SessionId, Sequence, CollaborationMessageType.FileChunk);
public sealed record FileCompleteWireMessage(Guid SessionId, ulong Sequence, Guid TransferId)
    : CollaborationWireMessage(SessionId, Sequence, CollaborationMessageType.FileComplete);
public sealed record FileCancelWireMessage(Guid SessionId, ulong Sequence, Guid TransferId, string Reason)
    : CollaborationWireMessage(SessionId, Sequence, CollaborationMessageType.FileCancel);

public static class CollaborationWireCodec
{
    public const uint Magic = 0x4C435A45; // Little-endian bytes: EZCL.
    public const ushort Version = 1;
    public const int HeaderSize = 36;
    public const int MaximumMessageSize = 256 * 1024;
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);

    public static byte[] Encode(CollaborationWireMessage message)
    {
        if (message.SessionId == Guid.Empty || message.Sequence == 0)
            throw new ArgumentException("Collaboration message context is invalid.", nameof(message));
        if (message is ClipboardWireMessage clipboardContext &&
            (clipboardContext.Envelope.SessionId != message.SessionId ||
             clipboardContext.Envelope.Sequence != message.Sequence))
            throw new ArgumentException("Clipboard envelope does not match its authenticated session header.", nameof(message));
        using var payloadStream = new MemoryStream();
        using (var writer = new BinaryWriter(payloadStream, StrictUtf8, leaveOpen: true))
        {
            switch (message)
            {
                case ClipboardWireMessage clipboard:
                    WriteGuid(writer, clipboard.Envelope.OriginId);
                    writer.Write(clipboard.Envelope.CreatedAt.ToUnixTimeMilliseconds());
                    WriteBytes(writer, StrictUtf8.GetBytes(clipboard.Envelope.Text), MaximumMessageSize);
                    WriteHash(writer, clipboard.Envelope.Sha256);
                    break;
                case FileManifestWireMessage file:
                    WriteGuid(writer, file.Manifest.TransferId);
                    writer.Write(file.Manifest.Length);
                    writer.Write(file.Manifest.ChunkSize);
                    WriteBytes(writer, StrictUtf8.GetBytes(file.Manifest.FileName), ushort.MaxValue);
                    WriteHash(writer, file.Manifest.Sha256);
                    break;
                case FileChunkWireMessage chunk:
                    WriteGuid(writer, chunk.Chunk.TransferId);
                    writer.Write(chunk.Chunk.Index);
                    writer.Write(chunk.Chunk.Offset);
                    WriteBytes(writer, chunk.Chunk.Data, MaximumMessageSize);
                    WriteHash(writer, chunk.Chunk.Sha256);
                    break;
                case FileCompleteWireMessage complete:
                    WriteGuid(writer, complete.TransferId);
                    break;
                case FileCancelWireMessage cancel:
                    WriteGuid(writer, cancel.TransferId);
                    WriteBytes(writer, StrictUtf8.GetBytes(cancel.Reason), 4096);
                    break;
                default:
                    throw new ArgumentException("Collaboration message type is unsupported.", nameof(message));
            }
        }
        if (payloadStream.Length > MaximumMessageSize - HeaderSize)
            throw new ArgumentException("Collaboration message exceeds the configured bound.", nameof(message));

        var payload = payloadStream.ToArray();
        var wire = new byte[HeaderSize + payload.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(wire.AsSpan(0, 4), Magic);
        BinaryPrimitives.WriteUInt16LittleEndian(wire.AsSpan(4, 2), Version);
        BinaryPrimitives.WriteUInt16LittleEndian(wire.AsSpan(6, 2), (ushort)message.Type);
        message.SessionId.TryWriteBytes(wire.AsSpan(8, 16), bigEndian: true, out _);
        BinaryPrimitives.WriteUInt64LittleEndian(wire.AsSpan(24, 8), message.Sequence);
        BinaryPrimitives.WriteInt32LittleEndian(wire.AsSpan(32, 4), payload.Length);
        payload.CopyTo(wire.AsSpan(HeaderSize));
        return wire;
    }

    public static CollaborationWireMessage Decode(ReadOnlySpan<byte> wire)
    {
        if (wire.Length < HeaderSize || wire.Length > MaximumMessageSize ||
            BinaryPrimitives.ReadUInt32LittleEndian(wire[..4]) != Magic)
            throw new InvalidDataException("Collaboration frame magic or length is invalid.");
        if (BinaryPrimitives.ReadUInt16LittleEndian(wire.Slice(4, 2)) != Version)
            throw new InvalidDataException("Collaboration frame version is unsupported.");
        var rawType = BinaryPrimitives.ReadUInt16LittleEndian(wire.Slice(6, 2));
        if (!Enum.IsDefined(typeof(CollaborationMessageType), rawType))
            throw new InvalidDataException("Collaboration frame type is unknown.");
        var sessionId = new Guid(wire.Slice(8, 16), bigEndian: true);
        var sequence = BinaryPrimitives.ReadUInt64LittleEndian(wire.Slice(24, 8));
        var payloadLength = BinaryPrimitives.ReadInt32LittleEndian(wire.Slice(32, 4));
        if (sessionId == Guid.Empty || sequence == 0 || payloadLength < 0 ||
            payloadLength != wire.Length - HeaderSize)
            throw new InvalidDataException("Collaboration frame context or payload length is invalid.");

        using var payload = new MemoryStream(wire[HeaderSize..].ToArray(), writable: false);
        using var reader = new BinaryReader(payload, StrictUtf8, leaveOpen: true);
        CollaborationWireMessage message = (CollaborationMessageType)rawType switch
        {
            CollaborationMessageType.ClipboardText => DecodeClipboard(reader, sessionId, sequence),
            CollaborationMessageType.FileManifest => DecodeManifest(reader, sessionId, sequence),
            CollaborationMessageType.FileChunk => DecodeChunk(reader, sessionId, sequence),
            CollaborationMessageType.FileComplete => new FileCompleteWireMessage(sessionId, sequence, ReadGuid(reader)),
            CollaborationMessageType.FileCancel => new FileCancelWireMessage(
                sessionId, sequence, ReadGuid(reader), StrictUtf8.GetString(ReadBytes(reader, 4096))),
            _ => throw new InvalidDataException("Collaboration frame type is unsupported."),
        };
        if (payload.Position != payload.Length)
            throw new InvalidDataException("Collaboration payload contains trailing bytes.");
        return message;
    }

    private static ClipboardWireMessage DecodeClipboard(BinaryReader reader, Guid sessionId, ulong sequence)
    {
        var origin = ReadGuid(reader);
        var createdAt = DateTimeOffset.FromUnixTimeMilliseconds(reader.ReadInt64());
        var text = StrictUtf8.GetString(ReadBytes(reader, MaximumMessageSize));
        var hash = ReadHash(reader);
        return new ClipboardWireMessage(
            sessionId, sequence,
            new ClipboardEnvelope(1, sessionId, origin, sequence, createdAt, text, hash));
    }

    private static FileManifestWireMessage DecodeManifest(BinaryReader reader, Guid sessionId, ulong sequence)
    {
        var transferId = ReadGuid(reader);
        var length = reader.ReadInt64();
        var chunkSize = reader.ReadInt32();
        var fileName = StrictUtf8.GetString(ReadBytes(reader, ushort.MaxValue));
        var hash = ReadHash(reader);
        return new FileManifestWireMessage(
            sessionId, sequence,
            new FileTransferManifest(1, transferId, fileName, length, chunkSize, hash));
    }

    private static FileChunkWireMessage DecodeChunk(BinaryReader reader, Guid sessionId, ulong sequence)
    {
        var transferId = ReadGuid(reader);
        var index = reader.ReadInt32();
        var offset = reader.ReadInt64();
        var data = ReadBytes(reader, MaximumMessageSize);
        var hash = ReadHash(reader);
        return new FileChunkWireMessage(sessionId, sequence, new FileChunk(transferId, index, offset, data, hash));
    }

    private static void WriteGuid(BinaryWriter writer, Guid value)
    {
        if (value == Guid.Empty) throw new ArgumentException("Collaboration identifier cannot be empty.");
        writer.Write(value.ToByteArray(bigEndian: true));
    }

    private static Guid ReadGuid(BinaryReader reader)
    {
        var value = new Guid(ReadExact(reader, 16), bigEndian: true);
        return value == Guid.Empty ? throw new InvalidDataException("Collaboration identifier is empty.") : value;
    }

    private static void WriteBytes(BinaryWriter writer, byte[] value, int maximum)
    {
        if (value.Length > maximum) throw new ArgumentException("Collaboration field exceeds its size bound.");
        writer.Write(value.Length);
        writer.Write(value);
    }

    private static byte[] ReadBytes(BinaryReader reader, int maximum)
    {
        var length = reader.ReadInt32();
        if (length < 0 || length > maximum || length > reader.BaseStream.Length - reader.BaseStream.Position)
            throw new InvalidDataException("Collaboration field length is invalid.");
        return ReadExact(reader, length);
    }

    private static void WriteHash(BinaryWriter writer, string hash)
    {
        byte[] bytes;
        try { bytes = Convert.FromHexString(hash); }
        catch (FormatException error) { throw new ArgumentException("SHA-256 format is invalid.", nameof(hash), error); }
        if (bytes.Length != 32) throw new ArgumentException("SHA-256 length is invalid.", nameof(hash));
        writer.Write(bytes);
    }

    private static string ReadHash(BinaryReader reader) => Convert.ToHexStringLower(ReadExact(reader, 32));

    private static byte[] ReadExact(BinaryReader reader, int length)
    {
        var value = reader.ReadBytes(length);
        return value.Length == length ? value : throw new EndOfStreamException("Collaboration payload is truncated.");
    }
}

public sealed class CollaborationSequenceGuard
{
    private readonly object syncRoot = new();
    private ulong lastAccepted;

    public void Accept(CollaborationWireMessage message, Guid expectedSessionId)
    {
        lock (syncRoot)
        {
            if (message.SessionId != expectedSessionId || message.Sequence == 0 || message.Sequence <= lastAccepted)
                throw new InvalidDataException("Collaboration message session or sequence is invalid.");
            lastAccepted = message.Sequence;
        }
    }
}
