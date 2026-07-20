# M8 企业管理、审计与可观测性

## 管理身份与 RBAC

`X-EzDesk-Bootstrap-Key` 只用于签发首个管理员或灾备恢复，不作为日常管理凭据。运营 API 使用 `Authorization: EzDesk-Admin <api-key>`；API Key 含 256 位随机值，只在创建时返回一次，数据库仅保存独立 pepper 上的 HMAC-SHA256。

| 角色 | 权限 |
|---|---|
| Viewer | 查看设备、会话、运营账号和审计事件 |
| Operator | Viewer 权限 + 启用/禁用设备、强制关闭会话 |
| Admin | Operator 权限 + 创建和撤销运营账号 |

Admin 不能禁用自己当前使用的凭据，避免单请求把管理面永久锁死。设备被禁用后，已签发但尚未过期的设备票据也会在下一次 API/WSS 认证时立即失效。

主要端点：

- `POST /api/v1/bootstrap/operators`
- `POST/GET /api/v1/admin/operators`
- `PATCH /api/v1/admin/operators/{id}/enabled`
- `GET /api/v1/admin/devices`
- `PATCH /api/v1/admin/devices/{id}/enabled`
- `GET /api/v1/admin/sessions`
- `POST /api/v1/admin/sessions/{id}/close`
- `GET /api/v1/admin/audit?limit=100`

所有管理端点均有独立的 IP 固定窗口限流。接口返回 403 时，拒绝事件也会进入审计；Authorization 原文不会落库，只保存不可逆的短摘要用于关联重复尝试。

## 审计完整性

管理变更和拒绝事件包含：事件 ID、UTC 时间、actor、action、target、outcome、correlation ID、远端地址及有界 JSON details。v2 完整性标签为独立审计密钥上的 HMAC-SHA256，并覆盖事件 ID 和所有上述字段。查询 API 会逐条返回 `integrityValid`，未知算法版本一律视为无效。

`IntegrityVersion=1` 只用于兼容 M8 预发布数据库；当前新事件全部写入 v2。生产环境必须把 `AuditSigningKey` 放在外部 Secret Manager，限制数据库账号对审计表的 UPDATE/DELETE 权限，并由外部日志平台定期导出归档。

## 可观测性

`GET /metrics` 输出 Prometheus 0.0.4 文本，当前只使用固定名称的低基数指标：

- `ezdesk_http_requests_total`
- `ezdesk_http_failures_total`
- `ezdesk_authorization_denied_total`
- `ezdesk_audit_events_total`
- `ezdesk_http_request_duration_seconds_total`

所有 HTTP 响应继续携带 `X-Correlation-ID`；不安全或超长的外来 correlation ID 会被替换。指标不包含设备 ID、会话 ID、IP 或异常消息，避免标签爆炸和敏感信息泄露。

## 配置与复现

M8 新增两个至少 32 字符且不得复用的密钥：

```text
Security:AdminApiKeyPepper
Security:AuditSigningKey
```

完整验收：

```powershell
.\build.cmd -Configuration Release
.\probe-m8.cmd -Configuration Release
```

探针会启动本地 PostgreSQL、自动应用 migration，并验证 Viewer/Operator/Admin 权限矩阵、运营账号撤销、设备撤销、旧设备票据失效、审计完整性和 Prometheus 输出。
