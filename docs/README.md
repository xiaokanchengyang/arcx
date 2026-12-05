# 文档索引与规范（v1.0.5）

## 文档状态标签规范（必读）

自 v1.0.1 起，所有设计文档中的架构决策、接口形态与能力条目均须标注以下五种状态之一：

| 状态标签 | 含义 | 工程约束 |
|---|---|---|
| `DECIDED` | 已经确定的设计决策 | 可作为结构与规范基线遵守，变更需更新文档或 ADR |
| `PLANNED` | 已经规划，但尚未实现 | 描述目标行为，不代表当前已有代码 |
| `TO_VALIDATE` | 需要通过实验或原型确认 | **不得视为已确认可行方案**；必须通过 Phase 0 或专项验证 |
| `DEFERRED` | 暂缓实现 | 首版及当前阶段明确推迟，不得提前引入复杂性 |
| `NON_GOAL` | 当前项目明确不考虑 | 明确超出产品边界，拒绝范围蔓延 |

## 推荐阅读顺序

1. `README.md` 与 `AGENTS.md`：项目定位、工程红线与工作约定。
2. `CHANGELOG.md`、`REVIEW_RESOLUTION.md`、`PHASE0_CLOSURE_V1_0_5.md`（历史快照 `PHASE0_CLOSURE_V1_0_4.md`）、`PHASE0_OPEN_ISSUES.md` 与 `PHASE1_IMPLEMENTATION_PLAN.md`：版本演进、`v1.0.5` 收口状态、Phase 0 未解决事项清单及 `0.1` 开工任务拆分。
3. `docs/00-overview/`：`PROJECT_BACKGROUND.md`、`PRODUCT_VISION.md`、`REQUIREMENTS.md`、`USE_CASES.md`。
4. `docs/01-architecture/`：`ARCHITECTURE.md`、`CORE_SKELETON_DESIGN.md`（`0.1` 骨架预设计，未实现）、`DATA_FLOW.md`、`API_DESIGN.md`、`ERROR_MODEL.md`、`ABI_STABILITY.md`、`BUILD_AND_ABI_EXPORTS.md`。
5. `docs/02-engine/`：`BACKEND_SYSTEM.md`、`CAPABILITY_MODEL.md`、`FORMAT_SUPPORT.md`、`DECISION_ENGINE.md`。
6. `docs/03-security/`：`THREAT_MODEL.md`、`SECURITY_DESIGN.md`、`STAGING_AND_RECOVERY.md`、`COMPRESSION_SECURITY.md`、`UNICODE_AND_PATHS.md`、`ENCRYPTION_DESIGN.md`、`RESOURCE_AND_CONCURRENCY.md`。
7. `docs/04-platform/`：`CROSS_PLATFORM.md`、`DEPENDENCY_POLICY.md`、`COMPATIBILITY_MATRIX.md`。
8. `docs/05-quality/`：`PHASE0_VALIDATION.md`、`PHASE0_RESULTS.md`（当前唯一权威状态矩阵）、`TESTING.md`、`BENCHMARK_METHODOLOGY.md`。
9. `docs/06-interface/`：`CLI_SPEC.md`、`JSON_OUTPUT_SPEC.md`。
10. `docs/PROJECT_STATUS.md`、`docs/ROADMAP.md` 与 `docs/decisions/ADR-0001`..`ADR-0010`（当前状态一律与 `PHASE0_CLOSURE_V1_0_5.md` / `PHASE0_OPEN_ISSUES.md` 对齐）。

## 规范用语

- **MUST / 必须**：发布或合并前不可违反的要求。
- **SHOULD / 应当**：默认应遵守，偏离需说明理由。
- **MAY / 可以**：可选能力。

## 重要提醒

文档中的格式列表与能力表是规划候选或待验证假设，不是支持承诺。只有通过 Phase 0 验证及 CI 自动化测试，且在运行时 `arcx formats --capabilities` 中由实际探测与可信度标记背书的能力，才可声明支持。
