using Microsoft.EntityFrameworkCore.Migrations;

#nullable disable

namespace EzDesk.ControlPlane.Data.Migrations
{
    /// <inheritdoc />
    public partial class M8AuditIntegrityVersion : Migration
    {
        /// <inheritdoc />
        protected override void Up(MigrationBuilder migrationBuilder)
        {
            migrationBuilder.AddColumn<int>(
                name: "IntegrityVersion",
                table: "AuditEvents",
                type: "integer",
                nullable: false,
                // M8 预发布测试期间已写入的事件使用不含 EventId 的 v1 规范；新代码显式写入 v2。
                defaultValue: 1);
        }

        /// <inheritdoc />
        protected override void Down(MigrationBuilder migrationBuilder)
        {
            migrationBuilder.DropColumn(
                name: "IntegrityVersion",
                table: "AuditEvents");
        }
    }
}
