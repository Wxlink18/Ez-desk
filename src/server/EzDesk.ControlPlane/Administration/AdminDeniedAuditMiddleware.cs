using System.Security.Cryptography;
using System.Text;

namespace EzDesk.ControlPlane.Administration;

public sealed class AdminDeniedAuditMiddleware(RequestDelegate next, ILogger<AdminDeniedAuditMiddleware> logger)
{
    public async Task InvokeAsync(HttpContext context, AuditService audit)
    {
        await next(context);
        if (context.Response.StatusCode is not (StatusCodes.Status401Unauthorized or StatusCodes.Status403Forbidden) ||
            (!context.Request.Path.StartsWithSegments("/api/v1/admin") &&
             !context.Request.Path.StartsWithSegments("/api/v1/bootstrap/operators"))) return;

        // 只记录凭据摘要用于关联攻击尝试，绝不把 Authorization 原文写入数据库或日志。
        var authorization = context.Request.Headers.Authorization.ToString();
        var actorId = string.IsNullOrEmpty(authorization) ? "missing" :
            Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(authorization)))[..16];
        var path = context.Request.Path.Value ?? "unknown";
        var routeId = $"route-{Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(path)))[..16]}";
        try
        {
            await audit.AppendAsync(context, "unknown", actorId, "admin.authorization", "http-route",
                routeId, "denied", new { method = context.Request.Method, path }, context.RequestAborted);
        }
        catch (Exception error) when (error is not OperationCanceledException)
        {
            // 审计后端故障需要告警，但不能把已经确定的 401/403 改写成 500。
            logger.LogError(error, "Failed to persist denied admin request audit; correlation={CorrelationId}.",
                context.TraceIdentifier);
        }
    }
}
