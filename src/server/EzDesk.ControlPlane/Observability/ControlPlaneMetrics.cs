using System.Diagnostics;
using System.Threading;

namespace EzDesk.ControlPlane.Observability;

public sealed class ControlPlaneMetrics
{
    private long requests;
    private long failures;
    private long authorizationDenied;
    private long auditEvents;
    private long totalDurationTicks;

    public void RecordRequest(TimeSpan duration, int statusCode)
    {
        Interlocked.Increment(ref requests);
        Interlocked.Add(ref totalDurationTicks, duration.Ticks);
        if (statusCode >= 500) Interlocked.Increment(ref failures);
        if (statusCode is 401 or 403) Interlocked.Increment(ref authorizationDenied);
    }

    public void RecordAuditEvent() => Interlocked.Increment(ref auditEvents);

    public string ExportPrometheus()
    {
        var requestCount = Interlocked.Read(ref requests);
        var seconds = TimeSpan.FromTicks(Interlocked.Read(ref totalDurationTicks)).TotalSeconds;
        return $"# TYPE ezdesk_http_requests_total counter\n" +
            $"ezdesk_http_requests_total {requestCount}\n" +
            $"# TYPE ezdesk_http_failures_total counter\n" +
            $"ezdesk_http_failures_total {Interlocked.Read(ref failures)}\n" +
            $"# TYPE ezdesk_authorization_denied_total counter\n" +
            $"ezdesk_authorization_denied_total {Interlocked.Read(ref authorizationDenied)}\n" +
            $"# TYPE ezdesk_audit_events_total counter\n" +
            $"ezdesk_audit_events_total {Interlocked.Read(ref auditEvents)}\n" +
            $"# TYPE ezdesk_http_request_duration_seconds_total counter\n" +
            $"ezdesk_http_request_duration_seconds_total {seconds.ToString(System.Globalization.CultureInfo.InvariantCulture)}\n";
    }
}

public sealed class RequestMetricsMiddleware(RequestDelegate next)
{
    public async Task InvokeAsync(HttpContext context, ControlPlaneMetrics metrics)
    {
        var started = Stopwatch.GetTimestamp();
        try { await next(context); }
        finally { metrics.RecordRequest(Stopwatch.GetElapsedTime(started), context.Response.StatusCode); }
    }
}
