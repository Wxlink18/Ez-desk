using System.Security.Cryptography;
using System.Text;

namespace EzDesk.Agent.Collaboration;

public sealed record FileTransferPolicy(
    long MaximumFileBytes = 4L * 1024 * 1024 * 1024,
    int MinimumChunkBytes = 16 * 1024,
    // DataChannel 单消息上限为 256 KiB；为协议头、哈希和未来扩展预留空间。
    int MaximumChunkBytes = 192 * 1024);

public sealed record FileTransferManifest(
    int Version,
    Guid TransferId,
    string FileName,
    long Length,
    int ChunkSize,
    string Sha256);

public sealed record FileChunk(
    Guid TransferId,
    int Index,
    long Offset,
    byte[] Data,
    string Sha256);

public sealed class FileTransferSender : IAsyncDisposable
{
    private readonly FileStream stream;

    private FileTransferSender(FileStream stream, FileTransferManifest manifest)
    {
        this.stream = stream;
        Manifest = manifest;
    }

    public FileTransferManifest Manifest { get; }
    public int ChunkCount => checked((int)((Manifest.Length + Manifest.ChunkSize - 1) / Manifest.ChunkSize));

    public static async Task<FileTransferSender> OpenAsync(
        string sourcePath,
        int chunkSize = 64 * 1024,
        FileTransferPolicy? policy = null,
        CancellationToken cancellationToken = default)
    {
        policy ??= new FileTransferPolicy();
        if (policy.MaximumFileBytes < 0 || chunkSize < policy.MinimumChunkBytes ||
            chunkSize > policy.MaximumChunkBytes)
            throw new ArgumentException("File sender policy or chunk size is invalid.");
        var fullPath = Path.GetFullPath(sourcePath);
        var attributes = File.GetAttributes(fullPath);
        if ((attributes & (FileAttributes.Directory | FileAttributes.ReparsePoint)) != 0)
            throw new UnauthorizedAccessException("Directories and reparse points cannot be transferred.");
        var stream = new FileStream(
            fullPath, FileMode.Open, FileAccess.Read, FileShare.Read, chunkSize,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        try
        {
            if (stream.Length > policy.MaximumFileBytes)
                throw new IOException("Source file exceeds the configured transfer limit.");
            using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            var buffer = new byte[chunkSize];
            int read;
            while ((read = await stream.ReadAsync(buffer, cancellationToken)) != 0)
                hash.AppendData(buffer.AsSpan(0, read));
            var manifest = new FileTransferManifest(
                1,
                Guid.NewGuid(),
                Path.GetFileName(fullPath),
                stream.Length,
                chunkSize,
                Convert.ToHexStringLower(hash.GetHashAndReset()));
            stream.Position = 0;
            return new FileTransferSender(stream, manifest);
        }
        catch
        {
            await stream.DisposeAsync();
            throw;
        }
    }

    public async Task<FileChunk> ReadChunkAsync(int index, CancellationToken cancellationToken = default)
    {
        if (index < 0 || index >= ChunkCount) throw new ArgumentOutOfRangeException(nameof(index));
        var offset = checked((long)index * Manifest.ChunkSize);
        var length = checked((int)Math.Min(Manifest.ChunkSize, Manifest.Length - offset));
        var data = new byte[length];
        var totalRead = 0;
        while (totalRead < length)
        {
            var read = await RandomAccess.ReadAsync(
                stream.SafeFileHandle,
                data.AsMemory(totalRead),
                offset + totalRead,
                cancellationToken);
            if (read == 0) throw new EndOfStreamException("Source file changed during transfer.");
            totalRead += read;
        }
        return new FileChunk(
            Manifest.TransferId,
            index,
            offset,
            data,
            Convert.ToHexStringLower(SHA256.HashData(data)));
    }

    public ValueTask DisposeAsync() => stream.DisposeAsync();
}

public sealed class FileTransferReceiver : IAsyncDisposable
{
    private readonly FileTransferManifest manifest;
    private readonly string temporaryPath;
    private readonly string destinationPath;
    private readonly FileStream stream;
    private readonly IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
    private bool completed;
    private bool disposed;

    private FileTransferReceiver(
        FileTransferManifest manifest,
        string temporaryPath,
        string destinationPath,
        FileStream stream)
    {
        this.manifest = manifest;
        this.temporaryPath = temporaryPath;
        this.destinationPath = destinationPath;
        this.stream = stream;
    }

    public long BytesReceived => stream.Position;
    public int NextChunkIndex => checked((int)((stream.Position + manifest.ChunkSize - 1) / manifest.ChunkSize));

    public static async Task<FileTransferReceiver> OpenAsync(
        string destinationRoot,
        FileTransferManifest manifest,
        bool resume,
        FileTransferPolicy? policy = null,
        CancellationToken cancellationToken = default)
    {
        policy ??= new FileTransferPolicy();
        if (policy.MaximumFileBytes < 0 || policy.MinimumChunkBytes <= 0 ||
            policy.MaximumChunkBytes < policy.MinimumChunkBytes)
            throw new ArgumentException("File transfer policy bounds are invalid.", nameof(policy));
        ValidateManifest(manifest, policy);
        var root = Path.GetFullPath(destinationRoot);
        Directory.CreateDirectory(root);
        var destination = Path.GetFullPath(Path.Combine(root, manifest.FileName));
        if (!string.Equals(Path.GetFileName(manifest.FileName), manifest.FileName, StringComparison.Ordinal) ||
            !string.Equals(Path.GetDirectoryName(destination)?.TrimEnd(Path.DirectorySeparatorChar),
                root.TrimEnd(Path.DirectorySeparatorChar), StringComparison.OrdinalIgnoreCase))
            throw new UnauthorizedAccessException("File name escapes the configured destination root.");
        if (File.Exists(destination)) throw new IOException("Destination file already exists; overwrite is not implicit.");

        var fingerprint = Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(
            $"{manifest.Version}\n{manifest.TransferId:N}\n{manifest.FileName}\n{manifest.Length}\n{manifest.ChunkSize}\n{manifest.Sha256}")))[..16];
        var temporary = Path.Combine(root, $".ezdesk-{manifest.TransferId:N}-{fingerprint}.part");
        var mode = resume ? FileMode.OpenOrCreate : FileMode.CreateNew;
        var stream = new FileStream(
            temporary, mode, FileAccess.ReadWrite, FileShare.None, manifest.ChunkSize,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        var receiver = new FileTransferReceiver(manifest, temporary, destination, stream);
        try
        {
            if (stream.Length > manifest.Length ||
                (stream.Length != manifest.Length && stream.Length % manifest.ChunkSize != 0))
                throw new InvalidDataException("Partial file is not aligned to a resumable chunk boundary.");
            if (stream.Length != 0)
            {
                stream.Position = 0;
                var buffer = new byte[manifest.ChunkSize];
                int read;
                while ((read = await stream.ReadAsync(buffer, cancellationToken)) != 0)
                    receiver.hash.AppendData(buffer.AsSpan(0, read));
            }
            stream.Position = stream.Length;
            return receiver;
        }
        catch
        {
            await receiver.DisposeAsync();
            throw;
        }
    }

    public async Task AppendAsync(FileChunk chunk, CancellationToken cancellationToken = default)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        if (completed) throw new InvalidOperationException("File transfer is already complete.");
        if (chunk.TransferId != manifest.TransferId || chunk.Index != NextChunkIndex || chunk.Offset != stream.Position ||
            chunk.Data.Length == 0 || chunk.Data.Length > manifest.ChunkSize ||
            stream.Position + chunk.Data.Length > manifest.Length ||
            (stream.Position + chunk.Data.Length < manifest.Length && chunk.Data.Length != manifest.ChunkSize))
            throw new InvalidDataException("File chunk identity, order, offset, or size is invalid.");
        byte[] supplied;
        try { supplied = Convert.FromHexString(chunk.Sha256); }
        catch (FormatException error) { throw new InvalidDataException("File chunk hash format is invalid.", error); }
        var expected = SHA256.HashData(chunk.Data);
        if (!CryptographicOperations.FixedTimeEquals(expected, supplied))
            throw new InvalidDataException("File chunk hash mismatch.");

        await stream.WriteAsync(chunk.Data, cancellationToken);
        await stream.FlushAsync(cancellationToken);
        hash.AppendData(chunk.Data);
    }

    public async Task<string> CompleteAsync(CancellationToken cancellationToken = default)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        if (completed || stream.Position != manifest.Length)
            throw new InvalidOperationException("File transfer has not received the declared length.");
        byte[] supplied;
        try { supplied = Convert.FromHexString(manifest.Sha256); }
        catch (FormatException error) { throw new InvalidDataException("Manifest hash format is invalid.", error); }
        var actual = hash.GetHashAndReset();
        if (!CryptographicOperations.FixedTimeEquals(actual, supplied))
            throw new InvalidDataException("Completed file SHA-256 mismatch.");

        await stream.FlushAsync(cancellationToken);
        await stream.DisposeAsync();
        File.Move(temporaryPath, destinationPath, overwrite: false);
        completed = true;
        disposed = true;
        hash.Dispose();
        return destinationPath;
    }

    public async Task CancelAsync()
    {
        await DisposeAsync();
        if (File.Exists(temporaryPath)) File.Delete(temporaryPath);
    }

    public ValueTask DisposeAsync()
    {
        if (disposed) return ValueTask.CompletedTask;
        disposed = true;
        hash.Dispose();
        return stream.DisposeAsync();
    }

    private static void ValidateManifest(FileTransferManifest manifest, FileTransferPolicy policy)
    {
        if (manifest.Version != 1 || manifest.TransferId == Guid.Empty || string.IsNullOrWhiteSpace(manifest.FileName) ||
            manifest.FileName.Length > 255 || manifest.Length < 0 || manifest.Length > policy.MaximumFileBytes ||
            manifest.ChunkSize < policy.MinimumChunkBytes || manifest.ChunkSize > policy.MaximumChunkBytes)
            throw new ArgumentException("File transfer manifest is outside policy bounds.", nameof(manifest));
        try
        {
            if (Convert.FromHexString(manifest.Sha256).Length != SHA256.HashSizeInBytes)
                throw new ArgumentException("Manifest SHA-256 length is invalid.", nameof(manifest));
        }
        catch (FormatException error) { throw new ArgumentException("Manifest SHA-256 format is invalid.", nameof(manifest), error); }
    }
}
