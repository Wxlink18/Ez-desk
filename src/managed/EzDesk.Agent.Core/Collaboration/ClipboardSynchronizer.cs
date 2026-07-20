using System.Security.Cryptography;
using System.Text;

namespace EzDesk.Agent.Collaboration;

public sealed record ClipboardPolicy(
    bool SendEnabled = true,
    bool ReceiveEnabled = true,
    int MaximumUtf8Bytes = 256 * 1024,
    TimeSpan? MaximumClockSkew = null)
{
    public TimeSpan ClockSkew => MaximumClockSkew ?? TimeSpan.FromSeconds(30);
}

public sealed record ClipboardEnvelope(
    int Version,
    Guid SessionId,
    Guid OriginId,
    ulong Sequence,
    DateTimeOffset CreatedAt,
    string Text,
    string Sha256);

public sealed record ClipboardDecision(bool Accepted, bool SuppressEcho, string Reason);

public sealed class ClipboardSynchronizer(Guid sessionId, Guid localOriginId, ClipboardPolicy? policy = null)
{
    private static readonly UTF8Encoding StrictUtf8 = new(false, true);
    private readonly ClipboardPolicy policy = policy ?? new ClipboardPolicy();
    private readonly Dictionary<Guid, ulong> lastSequences = [];
    private readonly object syncRoot = new();
    private ulong localSequence;
    private byte[]? lastRemoteHash;

    public ClipboardEnvelope CreateLocal(string text, DateTimeOffset now)
    {
        lock (syncRoot)
        {
            if (!this.policy.SendEnabled) throw new UnauthorizedAccessException("Clipboard sending is disabled.");
            var bytes = EncodeAndValidate(text);
            return new ClipboardEnvelope(
                1, sessionId, localOriginId, ++localSequence, now, text,
                Convert.ToHexStringLower(SHA256.HashData(bytes)));
        }
    }

    public ClipboardDecision AcceptRemote(ClipboardEnvelope envelope, DateTimeOffset now)
    {
        lock (syncRoot)
        {
            if (!policy.ReceiveEnabled) return new(false, false, "receive-disabled");
            if (envelope.Version != 1 || envelope.SessionId != sessionId || envelope.OriginId == localOriginId ||
                envelope.Sequence == 0) return new(false, false, "invalid-context");
            if ((now - envelope.CreatedAt).Duration() > policy.ClockSkew) return new(false, false, "expired");
            if (lastSequences.TryGetValue(envelope.OriginId, out var last) && envelope.Sequence <= last)
                return new(false, false, "replay");

            byte[] textBytes;
            byte[] suppliedHash;
            try
            {
                textBytes = EncodeAndValidate(envelope.Text);
                suppliedHash = Convert.FromHexString(envelope.Sha256);
            }
            catch (Exception error) when (error is EncoderFallbackException or FormatException or ArgumentException)
            {
                return new(false, false, "invalid-payload");
            }
            var expectedHash = SHA256.HashData(textBytes);
            if (!CryptographicOperations.FixedTimeEquals(expectedHash, suppliedHash))
                return new(false, false, "hash-mismatch");

            lastSequences[envelope.OriginId] = envelope.Sequence;
            lastRemoteHash = expectedHash;
            return new(true, false, "accepted");
        }
    }

    public bool ShouldSuppressLocalEcho(string text)
    {
        lock (syncRoot)
        {
            if (lastRemoteHash is null) return false;
            byte[] current;
            try { current = SHA256.HashData(EncodeAndValidate(text)); }
            catch (Exception error) when (error is EncoderFallbackException or ArgumentException) { return false; }
            if (!CryptographicOperations.FixedTimeEquals(current, lastRemoteHash)) return false;
            lastRemoteHash = null;
            return true;
        }
    }

    private byte[] EncodeAndValidate(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        var bytes = StrictUtf8.GetBytes(text);
        if (bytes.Length > policy.MaximumUtf8Bytes)
            throw new ArgumentException("Clipboard text exceeds the configured UTF-8 limit.", nameof(text));
        return bytes;
    }
}
