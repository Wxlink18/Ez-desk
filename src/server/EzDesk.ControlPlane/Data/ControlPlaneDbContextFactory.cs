using Microsoft.EntityFrameworkCore;
using Microsoft.EntityFrameworkCore.Design;

namespace EzDesk.ControlPlane.Data;

public sealed class ControlPlaneDbContextFactory : IDesignTimeDbContextFactory<ControlPlaneDbContext>
{
    public ControlPlaneDbContext CreateDbContext(string[] args)
    {
        var options = new DbContextOptionsBuilder<ControlPlaneDbContext>()
            .UseNpgsql("Host=127.0.0.1;Database=ezdesk_design;Username=ezdesk;Password=design-time-only")
            .Options;
        return new ControlPlaneDbContext(options);
    }
}
