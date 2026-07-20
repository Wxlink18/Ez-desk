namespace EzDesk.Agent.Security;

public sealed record UnattendedAccessPolicy(
    bool Enabled = false,
    IReadOnlySet<string>? AllowedUserSids = null,
    bool RequireEnrolledDevice = true)
{
    public PolicyDecision Evaluate(string userSid, bool deviceEnrolled, bool interactiveApproval)
    {
        if (interactiveApproval) return PolicyDecision.Allow("interactive-approval");
        if (!Enabled) return PolicyDecision.Deny("unattended-disabled");
        if (RequireEnrolledDevice && !deviceEnrolled) return PolicyDecision.Deny("device-not-enrolled");
        if (AllowedUserSids is null || !AllowedUserSids.Contains(userSid))
            return PolicyDecision.Deny("user-not-allowlisted");
        return PolicyDecision.Allow("unattended-policy");
    }
}

public sealed record PolicyDecision(bool Allowed, string Reason)
{
    public static PolicyDecision Allow(string reason) => new(true, reason);
    public static PolicyDecision Deny(string reason) => new(false, reason);
}
