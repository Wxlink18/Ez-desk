using System.Security.Cryptography;
using System.Text;

namespace EzDesk.Agent.Ipc;

public static class WorkerProof
{
    public const int SecretSize = 32;

    public static byte[] CreateSecret() => RandomNumberGenerator.GetBytes(SecretSize);

    public static string Create(byte[] secret, string pipeName, int sessionId, int processId)
    {
        Validate(secret, pipeName, sessionId, processId);
        var message = Encoding.UTF8.GetBytes($"ezdesk-worker-v1\n{pipeName}\n{sessionId}\n{processId}");
        return Convert.ToBase64String(HMACSHA256.HashData(secret, message));
    }

    public static bool Verify(byte[] secret, string pipeName, int sessionId, int processId, string proof)
    {
        Validate(secret, pipeName, sessionId, processId);
        byte[] supplied;
        try { supplied = Convert.FromBase64String(proof); }
        catch (FormatException) { return false; }
        var expected = Convert.FromBase64String(Create(secret, pipeName, sessionId, processId));
        return CryptographicOperations.FixedTimeEquals(expected, supplied);
    }

    private static void Validate(byte[] secret, string pipeName, int sessionId, int processId)
    {
        if (secret.Length != SecretSize) throw new ArgumentException("Worker secret must be 256 bits.", nameof(secret));
        if (string.IsNullOrWhiteSpace(pipeName) || pipeName.Length > 128 || sessionId < 0 || processId <= 0)
            throw new ArgumentException("Worker proof context is invalid.");
    }
}
