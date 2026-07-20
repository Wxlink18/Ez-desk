# M5 控制平面与外网连接

M5 把设备身份、会话授权和 WebRTC 信令从演示接口收敛为可部署的最小控制平面。服务端是 ASP.NET Core 模块化单体，持久化使用 PostgreSQL；本机自动测试可切换到 InMemory，但生产配置禁止依赖内存数据库。

## 身份生命周期

1. 管理员使用 `X-EzDesk-Bootstrap-Key` 创建一次性注册令牌。
2. 终端生成不可导出的 P-256 私钥，只上传 SPKI 公钥和注册证明。
3. 服务端消费注册令牌并保存公钥指纹；令牌只保存 HMAC 摘要。
4. 终端请求 60 秒一次性 challenge，用私钥签名规范化消息。
5. 服务端验签后签发 15 分钟 HMAC-SHA256 设备票据。

Windows 客户端使用 `WindowsCngDeviceIdentity` 把私钥放入 CNG Key Storage Provider。开发和集成测试可使用 `EphemeralDeviceIdentity`，但它不会跨进程保存身份。

规范化注册消息：

```text
ezdesk-register-v1\n{registrationToken}\n{deviceName}\n{publicKeySpkiBase64Url}
```

规范化认证消息：

```text
ezdesk-auth-v1\n{deviceId:N}\n{challengeId:N}\n{nonce}
```

## 会话与信令

- 主控端创建 `view` 或 `control` 会话，被控端必须显式批准。
- WSS 端点为 `/ws/v1/signaling`，请求头使用 `Authorization: EzDesk <ticket>`，子协议固定为 `ezdesk-signaling-v1`。
- 服务端只转发已批准、未过期会话参与者的 `offer`、`answer`、`candidate`、`hangup`。
- 每个发送方序列号必须严格递增；单条文本消息最大 64 KiB。
- SDP、ICE、视频、音频和输入内容不落库。媒体与输入不经过控制平面。

## TURN

控制平面签发 Coturn REST 临时凭据：用户名为 `{UnixExpiry}:{deviceId}`，密码为共享密钥上的 HMAC-SHA1/Base64。这里的 SHA-1 是 Coturn REST 互操作格式，不承担媒体保密；媒体仍由 WebRTC DTLS-SRTP 加密。

原生 `WebRtcVideoConfig` 接受 STUN/TURN 列表和 `relay_only` 策略。TURN credential 只传给 ICE 栈，不进入统计或日志。`relay_only` 没有 TURN Server、STUN 携带凭据、超过 8 个 Server 或字段越界都会被拒绝。

## 本地运行与验收

复制 `.env.example` 并替换六个互不复用的 32 字节以上密钥，然后启动：

```powershell
docker compose --env-file .env -f deploy/compose.dev.yml up -d postgres coturn
.scripts\test-control-plane.ps1 -Configuration Release -StorageProvider PostgreSql
```

一键 M5 验收会测试 PostgreSQL migration、设备证明、WSS 防重放、Coturn packet relay，以及原生 WebRTC `relay→relay` 媒体闭环：

```powershell
.\probe-control-plane.cmd -Configuration Release
```

`coturn-host-probe` 只为 Docker Desktop 上的宿主机回环验收映射 `127.0.0.1`，不能直接复制到真实部署。部署时 `external-ip` 必须是客户端可达地址，密钥必须来自 Secret Manager。

## M8 扩展

M8 已补齐运营 API Key、Viewer/Operator/Admin RBAC、设备与运营账号即时撤销、版本化完整性审计和 Prometheus 指标。端点与运维说明见 [ADMINISTRATION](ADMINISTRATION.md)。

## 已知边界

- 当前运营身份适合轻量自托管和自动化；OIDC/企业 SSO 尚未接入。
- 自定义设备票据只服务 EzDesk 设备，不冒充通用 OAuth/OIDC；企业 SSO 属于后续扩展。
- M9 发布目录已包含 Dockerfile、Compose、SPDX SBOM 和哈希清单；组织级容器仓库签名仍需部署方的签名身份。
