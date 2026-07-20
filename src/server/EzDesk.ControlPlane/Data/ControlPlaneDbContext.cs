using Microsoft.EntityFrameworkCore;

namespace EzDesk.ControlPlane.Data;

public sealed class ControlPlaneDbContext(DbContextOptions<ControlPlaneDbContext> options) : DbContext(options)
{
    public DbSet<DeviceEntity> Devices => Set<DeviceEntity>();
    public DbSet<RegistrationTokenEntity> RegistrationTokens => Set<RegistrationTokenEntity>();
    public DbSet<DeviceChallengeEntity> DeviceChallenges => Set<DeviceChallengeEntity>();
    public DbSet<RemoteSessionEntity> RemoteSessions => Set<RemoteSessionEntity>();
    public DbSet<OperatorEntity> Operators => Set<OperatorEntity>();
    public DbSet<AuditEventEntity> AuditEvents => Set<AuditEventEntity>();

    protected override void OnModelCreating(ModelBuilder modelBuilder)
    {
        modelBuilder.Entity<DeviceEntity>(entity =>
        {
            entity.HasKey(value => value.Id);
            entity.HasIndex(value => value.PublicKeyThumbprint).IsUnique();
            entity.Property(value => value.Name).HasMaxLength(100);
            entity.Property(value => value.PublicKeySpki).HasMaxLength(2_048);
            entity.Property(value => value.PublicKeyThumbprint).HasMaxLength(64);
            entity.Property(value => value.Revision).IsConcurrencyToken();
        });
        modelBuilder.Entity<RegistrationTokenEntity>(entity =>
        {
            entity.HasKey(value => value.Id);
            entity.HasIndex(value => value.TokenHash).IsUnique();
            entity.Property(value => value.TokenHash).HasMaxLength(64);
            entity.Property(value => value.Revision).IsConcurrencyToken();
        });
        modelBuilder.Entity<DeviceChallengeEntity>(entity =>
        {
            entity.HasKey(value => value.Id);
            entity.HasIndex(value => new { value.DeviceId, value.ExpiresAtUtc });
            entity.Property(value => value.Nonce).HasMaxLength(64);
            entity.Property(value => value.Revision).IsConcurrencyToken();
            entity.HasOne<DeviceEntity>().WithMany().HasForeignKey(value => value.DeviceId).OnDelete(DeleteBehavior.Cascade);
        });
        modelBuilder.Entity<RemoteSessionEntity>(entity =>
        {
            entity.HasKey(value => value.Id);
            entity.HasIndex(value => new { value.ControllerDeviceId, value.State });
            entity.HasIndex(value => new { value.ControlledDeviceId, value.State });
            entity.Property(value => value.Permission).HasMaxLength(16);
            entity.Property(value => value.State).HasMaxLength(16);
            entity.Property(value => value.Revision).IsConcurrencyToken();
            entity.HasOne<DeviceEntity>().WithMany().HasForeignKey(value => value.ControllerDeviceId)
                .OnDelete(DeleteBehavior.Restrict);
            entity.HasOne<DeviceEntity>().WithMany().HasForeignKey(value => value.ControlledDeviceId)
                .OnDelete(DeleteBehavior.Restrict);
        });
        modelBuilder.Entity<OperatorEntity>(entity =>
        {
            entity.HasKey(value => value.Id);
            entity.HasIndex(value => value.ApiKeyHash).IsUnique();
            entity.Property(value => value.Name).HasMaxLength(100);
            entity.Property(value => value.Role).HasMaxLength(16);
            entity.Property(value => value.ApiKeyHash).HasMaxLength(64);
            entity.Property(value => value.Revision).IsConcurrencyToken();
        });
        modelBuilder.Entity<AuditEventEntity>(entity =>
        {
            entity.HasKey(value => value.Id);
            entity.HasIndex(value => value.OccurredAtUtc);
            entity.HasIndex(value => new { value.TargetType, value.TargetId });
            entity.Property(value => value.ActorType).HasMaxLength(16);
            entity.Property(value => value.ActorId).HasMaxLength(64);
            entity.Property(value => value.Action).HasMaxLength(80);
            entity.Property(value => value.TargetType).HasMaxLength(32);
            entity.Property(value => value.TargetId).HasMaxLength(64);
            entity.Property(value => value.Outcome).HasMaxLength(16);
            entity.Property(value => value.CorrelationId).HasMaxLength(64);
            entity.Property(value => value.RemoteAddress).HasMaxLength(64);
            entity.Property(value => value.DetailsJson).HasMaxLength(2_048);
            entity.Property(value => value.IntegrityTag).HasMaxLength(64);
        });
    }
}

public sealed class DeviceEntity
{
    public Guid Id { get; set; }
    public required string Name { get; set; }
    public required string PublicKeySpki { get; set; }
    public required string PublicKeyThumbprint { get; set; }
    public bool Enabled { get; set; } = true;
    public DateTimeOffset CreatedAtUtc { get; set; }
    public DateTimeOffset? LastAuthenticatedAtUtc { get; set; }
    public uint Revision { get; set; }
}

public sealed class RegistrationTokenEntity
{
    public Guid Id { get; set; }
    public required string TokenHash { get; set; }
    public DateTimeOffset ExpiresAtUtc { get; set; }
    public DateTimeOffset? UsedAtUtc { get; set; }
    public uint Revision { get; set; }
}

public sealed class DeviceChallengeEntity
{
    public Guid Id { get; set; }
    public Guid DeviceId { get; set; }
    public required string Nonce { get; set; }
    public DateTimeOffset ExpiresAtUtc { get; set; }
    public DateTimeOffset? UsedAtUtc { get; set; }
    public uint Revision { get; set; }
}

public sealed class RemoteSessionEntity
{
    public Guid Id { get; set; }
    public Guid ControllerDeviceId { get; set; }
    public Guid ControlledDeviceId { get; set; }
    public required string Permission { get; set; }
    public required string State { get; set; }
    public DateTimeOffset CreatedAtUtc { get; set; }
    public DateTimeOffset ExpiresAtUtc { get; set; }
    public DateTimeOffset? ApprovedAtUtc { get; set; }
    public DateTimeOffset? ClosedAtUtc { get; set; }
    public ulong ControllerSequence { get; set; }
    public ulong ControlledSequence { get; set; }
    public uint Revision { get; set; }
}

public sealed class OperatorEntity
{
    public Guid Id { get; set; }
    public required string Name { get; set; }
    public required string Role { get; set; }
    public required string ApiKeyHash { get; set; }
    public bool Enabled { get; set; } = true;
    public DateTimeOffset CreatedAtUtc { get; set; }
    public uint Revision { get; set; }
}

public sealed class AuditEventEntity
{
    public Guid Id { get; set; }
    public int IntegrityVersion { get; set; } = 2;
    public DateTimeOffset OccurredAtUtc { get; set; }
    public required string ActorType { get; set; }
    public required string ActorId { get; set; }
    public required string Action { get; set; }
    public required string TargetType { get; set; }
    public required string TargetId { get; set; }
    public required string Outcome { get; set; }
    public required string CorrelationId { get; set; }
    public required string RemoteAddress { get; set; }
    public required string DetailsJson { get; set; }
    public required string IntegrityTag { get; set; }
}
