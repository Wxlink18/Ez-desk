using System.Buffers.Binary;
using System.IO.Pipes;
using System.Security.Principal;
using EzDesk.Agent.Ipc;
using EzDesk.Agent.Collaboration;
using EzDesk.Agent.Security;
using EzDesk.Agent.Supervision;
using EzDesk.Agent.Windows;

if (args.Length > 0 && args[0] == "--worker-child")
{
    var childPipeName = args[1];
    var childSessionId = int.Parse(args[2], System.Globalization.CultureInfo.InvariantCulture);
    var secretText = Environment.GetEnvironmentVariable("EZDESK_TEST_WORKER_SECRET") ??
        throw new InvalidOperationException("Child worker secret is missing.");
    Environment.SetEnvironmentVariable("EZDESK_TEST_WORKER_SECRET", null);
    var childSecret = Convert.FromBase64String(secretText);
    await using var childConnection = await AgentPipeEndpoint.ConnectWorkerAsync(
        childPipeName, childSecret, childSessionId, TimeSpan.FromSeconds(5), CancellationToken.None);
    await childConnection.SendAsync(
        AgentMessageType.Heartbeat,
        new WorkerHeartbeat(childSessionId, Environment.ProcessId, DateTimeOffset.UtcNow, UserVisible: true),
        Guid.NewGuid(),
        CancellationToken.None);
    var start = await childConnection.ReceiveAsync(CancellationToken.None);
    if (start.Type != AgentMessageType.StartRemoteSession) throw new AgentProtocolException("Child did not receive start command.");
    var startCommand = AgentProtocol.DeserializePayload<StartRemoteSession>(start);
    await childConnection.SendAsync(
        AgentMessageType.SessionStatus,
        new SessionStatus(startCommand.SessionId, "active"),
        start.CorrelationId,
        CancellationToken.None);
    return;
}

static void Require(bool condition, string message)
{
    if (!condition) throw new InvalidOperationException(message);
}

var payload = new WorkerHeartbeat(1, Environment.ProcessId, DateTimeOffset.UtcNow, UserVisible: true);
await using var wire = new MemoryStream();
await AgentProtocol.WriteAsync(
    wire,
    new AgentFrame(AgentMessageType.Heartbeat, 7, Guid.Parse("11111111-2222-3333-4444-555555555555"),
        AgentProtocol.SerializePayload(payload)),
    CancellationToken.None);
wire.Position = 0;
var parsed = await AgentProtocol.ReadAsync(wire, CancellationToken.None);
Require(parsed.Type == AgentMessageType.Heartbeat && parsed.Sequence == 7, "IPC frame roundtrip failed.");
Require(AgentProtocol.DeserializePayload<WorkerHeartbeat>(parsed).ProcessId == Environment.ProcessId,
    "IPC JSON payload roundtrip failed.");

var sequence = new AgentSequenceGuard();
sequence.Accept(1);
try { sequence.Accept(1); throw new InvalidOperationException("IPC replay was accepted."); }
catch (AgentProtocolException) { }

var header = new byte[AgentProtocol.HeaderSize];
await using var oversized = new MemoryStream(header);
BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(0, 4), AgentProtocol.Magic);
BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(4, 2), AgentProtocol.Version);
BinaryPrimitives.WriteUInt16LittleEndian(header.AsSpan(6, 2), (ushort)AgentMessageType.Heartbeat);
BinaryPrimitives.WriteInt32LittleEndian(header.AsSpan(8, 4), AgentProtocol.MaximumPayloadSize + 1);
try { await AgentProtocol.ReadAsync(oversized, CancellationToken.None); throw new InvalidOperationException("Oversized IPC frame was accepted."); }
catch (AgentProtocolException) { }

var secret = WorkerProof.CreateSecret();
var proof = WorkerProof.Create(secret, "ezdesk.test", 1, Environment.ProcessId);
Require(WorkerProof.Verify(secret, "ezdesk.test", 1, Environment.ProcessId, proof), "Worker proof failed.");
proof = proof[..^2] + "AA";
Require(!WorkerProof.Verify(secret, "ezdesk.test", 1, Environment.ProcessId, proof), "Tampered proof passed.");

var policy = new UnattendedAccessPolicy();
Require(!policy.Evaluate("S-1-5-21-test", deviceEnrolled: true, interactiveApproval: false).Allowed,
    "Unattended access was not default-deny.");
var allowlisted = new UnattendedAccessPolicy(true, new HashSet<string> { "S-1-5-21-test" });
Require(allowlisted.Evaluate("S-1-5-21-test", deviceEnrolled: true, interactiveApproval: false).Allowed,
    "Allowlisted unattended access was denied.");
Require(!allowlisted.Evaluate("S-1-5-21-other", deviceEnrolled: true, interactiveApproval: false).Allowed,
    "Non-allowlisted unattended access was allowed.");
Require(allowlisted.Evaluate("S-1-5-21-other", deviceEnrolled: false, interactiveApproval: true).Allowed,
    "Interactive approval was denied.");

var restart = new WorkerRestartPolicy(maximumFailures: 3, failureWindow: TimeSpan.FromMinutes(10));
var failureTime = DateTimeOffset.Parse("2026-07-19T00:00:00Z", System.Globalization.CultureInfo.InvariantCulture);
Require(restart.RecordFailure(failureTime) == TimeSpan.FromSeconds(1), "First restart delay mismatch.");
Require(restart.RecordFailure(failureTime.AddSeconds(1)) == TimeSpan.FromSeconds(2), "Second restart delay mismatch.");
Require(restart.RecordFailure(failureTime.AddSeconds(2)) == TimeSpan.FromMinutes(10) - TimeSpan.FromSeconds(2),
    "Crash-loop cooldown mismatch.");
restart.RecordStableRun();
Require(restart.RecentFailures == 0, "Stable Worker did not clear restart failures.");

var clipboardSession = Guid.NewGuid();
var clipboardA = new ClipboardSynchronizer(clipboardSession, Guid.NewGuid());
var clipboardB = new ClipboardSynchronizer(clipboardSession, Guid.NewGuid());
var clipboardMessage = clipboardA.CreateLocal("EzDesk 剪贴板\r\nUTF-8", failureTime);
var clipboardAccepted = clipboardB.AcceptRemote(clipboardMessage, failureTime);
Require(clipboardAccepted.Accepted, "Valid clipboard message was rejected.");
Require(clipboardB.ShouldSuppressLocalEcho(clipboardMessage.Text) &&
        !clipboardB.ShouldSuppressLocalEcho(clipboardMessage.Text),
    "Clipboard echo suppression was not one-shot.");
Require(clipboardB.AcceptRemote(clipboardMessage, failureTime).Reason == "replay", "Clipboard replay was accepted.");
Require(!clipboardB.AcceptRemote(clipboardMessage with { Sequence = 2, Text = "tampered" }, failureTime).Accepted,
    "Clipboard hash mismatch was accepted.");
var clipboardWire = CollaborationWireCodec.Encode(
    new ClipboardWireMessage(clipboardSession, clipboardMessage.Sequence, clipboardMessage));
var decodedClipboard = CollaborationWireCodec.Decode(clipboardWire) as ClipboardWireMessage;
Require(decodedClipboard?.Envelope.Text == clipboardMessage.Text &&
        decodedClipboard.Envelope.Sha256 == clipboardMessage.Sha256,
    "Clipboard binary wire roundtrip failed.");
try
{
    CollaborationWireCodec.Encode(
        new ClipboardWireMessage(Guid.NewGuid(), clipboardMessage.Sequence, clipboardMessage));
    throw new InvalidOperationException("Clipboard header/envelope session mismatch was accepted.");
}
catch (ArgumentException) { }
var collaborationSequence = new CollaborationSequenceGuard();
collaborationSequence.Accept(decodedClipboard!, clipboardSession);
try
{
    collaborationSequence.Accept(decodedClipboard!, clipboardSession);
    throw new InvalidOperationException("Collaboration wire replay was accepted.");
}
catch (InvalidDataException) { }
var malformedCollaborationWire = clipboardWire.ToArray();
BinaryPrimitives.WriteInt32LittleEndian(
    malformedCollaborationWire.AsSpan(32, 4), malformedCollaborationWire.Length);
try
{
    CollaborationWireCodec.Decode(malformedCollaborationWire);
    throw new InvalidOperationException("Malformed collaboration payload length was accepted.");
}
catch (InvalidDataException) { }

var transferRoot = Path.Combine(Path.GetTempPath(), $"ezdesk-m7-{Guid.NewGuid():N}");
Directory.CreateDirectory(transferRoot);
try
{
    var fileBytes = new byte[100_123];
    Random.Shared.NextBytes(fileBytes);
    const int chunkSize = 16 * 1024;
    var sourceDirectory = Path.Combine(transferRoot, "source");
    var receiveDirectory = Path.Combine(transferRoot, "received");
    Directory.CreateDirectory(sourceDirectory);
    var sourcePath = Path.Combine(sourceDirectory, "resume-test.bin");
    await File.WriteAllBytesAsync(sourcePath, fileBytes);
    await using var sender = await FileTransferSender.OpenAsync(sourcePath, chunkSize);
    var manifest = sender.Manifest;
    var manifestWire = CollaborationWireCodec.Encode(
        new FileManifestWireMessage(clipboardSession, 2, manifest));
    Require((CollaborationWireCodec.Decode(manifestWire) as FileManifestWireMessage)?.Manifest == manifest,
        "File manifest binary wire roundtrip failed.");
    try
    {
        await FileTransferReceiver.OpenAsync(transferRoot, manifest with { FileName = "..\\escape.bin" }, false);
        throw new InvalidOperationException("File path traversal was accepted.");
    }
    catch (UnauthorizedAccessException) { }

    var receiver = await FileTransferReceiver.OpenAsync(receiveDirectory, manifest, resume: true);
    var firstChunk = await sender.ReadChunkAsync(0);
    var chunkWire = CollaborationWireCodec.Encode(new FileChunkWireMessage(clipboardSession, 3, firstChunk));
    var decodedChunk = (CollaborationWireCodec.Decode(chunkWire) as FileChunkWireMessage)?.Chunk;
    Require(decodedChunk is not null && decodedChunk.Data.AsSpan().SequenceEqual(firstChunk.Data) &&
            decodedChunk.Sha256 == firstChunk.Sha256,
        "File chunk binary wire roundtrip failed.");
    await receiver.AppendAsync(decodedChunk!);
    try
    {
        await receiver.AppendAsync(await sender.ReadChunkAsync(2));
        throw new InvalidOperationException("Out-of-order file chunk was accepted.");
    }
    catch (InvalidDataException) { }
    await receiver.AppendAsync(await sender.ReadChunkAsync(1));
    await receiver.DisposeAsync();

    receiver = await FileTransferReceiver.OpenAsync(receiveDirectory, manifest, resume: true);
    Require(receiver.BytesReceived == chunkSize * 2 && receiver.NextChunkIndex == 2,
        "File transfer resume offset mismatch.");
    for (var index = 2; index < sender.ChunkCount; index++)
        await receiver.AppendAsync(await sender.ReadChunkAsync(index));
    var completedPath = await receiver.CompleteAsync();
    await receiver.DisposeAsync();
    Require(File.ReadAllBytes(completedPath).AsSpan().SequenceEqual(fileBytes),
        "Resumed file differs from source.");
}
finally
{
    if (Directory.Exists(transferRoot)) Directory.Delete(transferRoot, recursive: true);
}

var identity = WindowsIdentity.GetCurrent();
var currentSid = identity.User ?? throw new InvalidOperationException("Current user has no Windows SID.");
var sessionId = System.Diagnostics.Process.GetCurrentProcess().SessionId;
var pipeName = $"ezdesk.agent.test.{Guid.NewGuid():N}";
await using var server = WindowsPipeSecurity.CreateServer(pipeName, currentSid);
var serverTask = AgentPipeEndpoint.AcceptAuthenticatedAsync(server, pipeName, secret, sessionId, CancellationToken.None);
var childStart = new System.Diagnostics.ProcessStartInfo(Environment.ProcessPath!,
    $"\"{typeof(AgentProtocol).Assembly.Location.Replace("EzDesk.Agent.Core.dll", "EzDesk.Agent.Core.Tests.dll", StringComparison.Ordinal)}\" --worker-child {pipeName} {sessionId}")
{
    UseShellExecute = false,
};
childStart.Environment["EZDESK_TEST_WORKER_SECRET"] = Convert.ToBase64String(secret);
using var child = System.Diagnostics.Process.Start(childStart) ?? throw new InvalidOperationException("Unable to start child Worker test process.");
await using var accepted = await serverTask;
var heartbeat = await accepted.ReceiveAsync(CancellationToken.None);
Require(heartbeat.Type == AgentMessageType.Heartbeat, "Authenticated Named Pipe message was not delivered.");
var childHeartbeat = AgentProtocol.DeserializePayload<WorkerHeartbeat>(heartbeat);
Require(child.Id != Environment.ProcessId && childHeartbeat.ProcessId == child.Id,
    "Named Pipe peer was not the expected child Worker process.");
var remoteSessionId = Guid.NewGuid();
var commandCorrelation = Guid.NewGuid();
await accepted.SendAsync(
    AgentMessageType.StartRemoteSession,
    new StartRemoteSession(remoteSessionId, "control", UnattendedApproved: false),
    commandCorrelation,
    CancellationToken.None);
var status = await accepted.ReceiveAsync(CancellationToken.None);
Require(status.Type == AgentMessageType.SessionStatus && status.CorrelationId == commandCorrelation &&
        AgentProtocol.DeserializePayload<SessionStatus>(status).State == "active",
    "Bidirectional Service-to-Worker command failed.");
await child.WaitForExitAsync();
Require(child.ExitCode == 0, "Child Worker test process failed.");

Console.WriteLine("Agent core tests passed: M6-ipc=passed M7-clipboard=passed M7-file-resume=passed");
