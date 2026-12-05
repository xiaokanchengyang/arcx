# Contributing (v1.0.1)

感谢参与 ARCX。项目仍处于设计基线与 Phase 0 待验证阶段，欢迎指出设计漏洞、参与 Phase 0 原型验证、补充测试样本和提出实现建议。

## 贡献类型

- 设计评审与 ADR 完善：API、流式/预扫描边界、后端能力探测、安全模型、跨平台。
- Phase 0 实验验证：按 `docs/05-quality/PHASE0_VALIDATION.md` 提交可复现验证记录。
- 测试数据：合法归档、损坏归档、编码边界样本（非 UTF-8 / NFC / NFD）与安全回归样本。
- 实现（Phase 0 门禁通过后）：必须先确认模块边界、状态标签和测试策略。
- 文档：严格标注 `DECIDED` / `PLANNED` / `TO_VALIDATE` / `DEFERRED` / `NON_GOAL`，不得把计划或待验证项写成已实现能力。

## Pull Request 要求

1. 一个 PR 尽量聚焦一个主题。
2. 描述问题、方案、替代方案、状态标签变化与风险。
3. 同步更新所有受影响文档（含一致性检查表）与能力矩阵。
4. 附上真实执行的测试命令与完整输出；未执行的平台测试必须明确注明。
5. ABI、安全默认值、依赖许可证、路径语义或后端职责变更必须关联 ADR（`docs/decisions/`）。

## 代码质量红线

- 遵循 `AGENTS.md` 与 `.agents/skills/arcx-development/SKILL.md`。
- 公共 API 变更需要 API/ABI 评审；Phase 0 完成前不冻结公共 ABI。
- 不能以“本机可用”代替跨平台测试。
- 不接受只根据文件扩展名判定归档格式的实现。
- 不接受使用 `archive_write_disk` 或绕过安全层直接写盘的解压实现。
- 不接受依赖全局 `setlocale()` 行为且无并发隔离证明的编码路径。

## 设计决策记录

重要技术决定记录在 `docs/decisions/`。ADR 采用追加式记录：若后续推翻或细化旧决定，新增 ADR 说明原因并互相交叉引用，不删除历史决策。
