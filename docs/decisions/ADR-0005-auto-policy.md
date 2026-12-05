# ADR-0005：可解释的确定性自动策略

- 状态：Refined / Partially Superseded by [`ADR-0010`](ADR-0010-deterministic-policy-engine.md) (v1.0.1, `DECIDED` 基线保留 / 评分部分 `DEFERRED`)
- 日期：2026-12-04

## 决策（历史基线）

首版自动策略使用确定性规则和经过记录的能力/基准数据，不使用在线黑箱模型。显式格式和参数始终优先。

## 初始 profile

- `portable`：优先常见桌面环境可读取的方案。
- `balanced`：平衡兼容性、速度和体积；目录/多文件可考虑 TAR+Zstandard，前提是后端能力与目标约束允许。
- `fast`：优先实测吞吐较高的候选。
- `small`：优先压缩体积，但受时间/内存预算约束。
- `explicit`：严格使用用户指定方案。

## 约束

策略必须解释选择理由、假设和备选方案。无法掌握接收方环境时，不能声称保证兼容。无数据的估算必须标为未知。

> **v1.0.1 修订说明：** v1.0.0 文档 `DECISION_ENGINE.md` 中配套的“五维线性加权评分公式”已在 [`ADR-0010`](ADR-0010-deterministic-policy-engine.md) 中于首版取消，改为纯粹的硬约束过滤与确定性规则决策树。
