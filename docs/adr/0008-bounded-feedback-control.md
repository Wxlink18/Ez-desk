# ADR-0008：发送反馈必须有界并在编码线程执行

- 状态：已接受
- 日期：2026-07-19

## 决策

RTP 历史同时受包数量和时间限制；NACK 批量设硬上限并去重；PLI 设最小间隔。网络线程解析反馈后只产生控制意图，Media Foundation 属性更新由编码器所有者线程执行。

## 理由

- 防止恶意或异常反馈导致内存增长、重传放大和关键帧风暴。
- 保持 MFT 与 D3D11 Immediate Context 的线程亲和性。
- 允许硬件编码失败时把未消费的关键帧意图迁移到参考后端。

## 厂商兼容策略

强制 IDR 首选 `CODECAPI_AVEncVideoForceKeyFrame`。若厂商 MFT 拒绝该属性，则在下一输入样本附加 clean-point 数据扩展；最终仍以输出样本 `MFSampleExtension_CleanPoint` 验证请求是否兑现。
