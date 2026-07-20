using System.IO.Pipes;
using System.Security.AccessControl;
using System.Security.Principal;

namespace EzDesk.Agent.Windows;

public static class WindowsPipeSecurity
{
    public static NamedPipeServerStream CreateServer(string pipeName, SecurityIdentifier workerSid)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(pipeName);
        ArgumentNullException.ThrowIfNull(workerSid);

        var security = new PipeSecurity();
        // 禁止继承宽泛 ACL：只有 LocalSystem、管理员和本次 Worker 用户可以打开 Pipe。
        security.SetAccessRuleProtection(isProtected: true, preserveInheritance: false);
        security.AddAccessRule(new PipeAccessRule(
            new SecurityIdentifier(WellKnownSidType.LocalSystemSid, null),
            PipeAccessRights.FullControl,
            AccessControlType.Allow));
        security.AddAccessRule(new PipeAccessRule(
            new SecurityIdentifier(WellKnownSidType.BuiltinAdministratorsSid, null),
            PipeAccessRights.FullControl,
            AccessControlType.Allow));
        security.AddAccessRule(new PipeAccessRule(
            workerSid,
            PipeAccessRights.ReadWrite,
            AccessControlType.Allow));

        return NamedPipeServerStreamAcl.Create(
            pipeName,
            PipeDirection.InOut,
            1,
            PipeTransmissionMode.Byte,
            PipeOptions.Asynchronous | PipeOptions.WriteThrough | PipeOptions.FirstPipeInstance,
            Agent.Ipc.AgentProtocol.MaximumPayloadSize,
            Agent.Ipc.AgentProtocol.MaximumPayloadSize,
            security);
    }
}
