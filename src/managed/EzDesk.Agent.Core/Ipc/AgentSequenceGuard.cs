namespace EzDesk.Agent.Ipc;

public sealed class AgentSequenceGuard
{
    private ulong lastAccepted;

    public ulong LastAccepted => lastAccepted;

    public void Accept(ulong sequence)
    {
        if (sequence == 0 || sequence <= lastAccepted)
            throw new AgentProtocolException("IPC sequence is zero, duplicated, or out of order.");
        lastAccepted = sequence;
    }
}
