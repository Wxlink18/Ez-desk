# 本地部署

M5 开发栈包含 PostgreSQL 17、控制平面和 Coturn 4.14。控制平面启动时执行版本化 EF Core 迁移；Coturn 使用与控制平面共享的 TURN REST 密钥签发短期凭据。

    Copy-Item .env.example .env
    docker compose --env-file .env -f deploy/compose.dev.yml up -d

启动前必须替换 `.env` 中六个互不复用的安全密钥和 PostgreSQL 密码。容器内验收使用固定私网地址 `172.30.0.3`；跨主机时必须将 `EZDESK_TURN_EXTERNAL_IP`、`EZDESK_TURN_HOST` 设置为客户端可访问的公网或局域网地址：

```powershell
docker compose --env-file .env -f deploy/compose.dev.yml config
docker compose --env-file .env -f deploy/compose.dev.yml up --build -d
```

开发 Compose 为便于局域网测试关闭 TURN TLS/DTLS；媒体本身仍由 WebRTC DTLS-SRTP 加密。公网生产环境应在反向代理终止 HTTPS/WSS，并为 Coturn 开启 TLS、限制中继端口和设置真实 external IP。M8 已提供低基数 Prometheus 指标；多副本聚合由部署平台完成。
