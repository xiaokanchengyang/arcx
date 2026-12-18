# ARCX — Universal Archive Engine

> 一个面向开发者与自动化系统的跨平台归档处理引擎。C 核心库优先，CLI 是参考客户端。

**设计基线与当前阶段：** 设计包基线 **1.0.5** + **Phase 1 (`0.1 Core Skeleton`) 进行中**（主开发分支 `phase1-p1-02b-path-engine` · 当前前置审查分支 `phase1-p1-03-02-prerequisites` · **`ARCX_API_FROZEN == 0`** · 当前精确导出 **30/30** 个公共符号）  
**已验收模块（`ACCEPTED / PASS`）：** `P1-01A`（CMake/Ninja/导出骨架）、`P1-02A`（`arcx_context` / `arcx_error` / 取消与 `platform/` 原语）、`P1-02B`（`utf8proc 2.12.0` + 13 步 Path Engine）、`P1-03-01`（`libarchive 3.8.11` 与传递依赖静态集成、`OPEN-CI-01` 与 `OPEN-P103-01` 已关闭）、`P1-05`（零第三方依赖流式 RFC 8259 JSON Writer）  
**当前待批准门禁：** **`P1-03-02`（Backend Manager API 与 L1–L4 能力探测设计）处于 `READY_FOR_INDEPENDENT_REVIEW` / `API APPROVAL = PENDING_APPROVAL`**，且正进行 **`P1-03-02` 前置条件审查（Context Checkpoint `ACCEPTED WITH CONDITIONS`、跨平台 `Platform Sync` 设计与 `T-CTX-*`/`T-SYNC-*` 计划）**（尚未创建 `include/arcx/capability.h`、`src/libarcx/backend/` 或 `src/libarcx/capability/`，尚未实现新增同步原语或 Backend Manager C 代码，`P1-04`/`P1-06` 与真实压缩/解压/写盘 `0.2+` 尚未启动）  
**主要验证环境：** Linux x86_64（`GCC` + 官方 `LLVM Clang 23.1.7` + `CMake` + `Ninja` + `ASan/UBSan` + 零 suppression `TSan` + `LibFuzzer`）与 Windows x64（`MSVC` + 官方 `LLVM Clang 23.1.7`）；macOS APFS / `.dylib` 继续保持 `DEFERRED`  
**核心语言：** C11（允许在经过评审的 `platform/` 模块中使用平台适配代码）

## 快速独立复现（Phase 1 已验收通道与 Phase 0 历史流水线）

```bash
# 1. Phase 1 Linux 全量校验（P1-01A / P1-02A / P1-02B / P1-03-01 / P1-05）
./scripts/verify_p1_02b_linux.sh
./scripts/verify_p1_03_01_linux.sh

# 2. Phase 0 历史质量流水线（保留历史验证：TSan 如实保留 P0-07 ZIP mktime() 对 libc 的已知告警）
cd tests/phase0/p0_12_quality_pipeline
./run.sh base       # 5 项基础门禁全过返回 exit 0
./run.sh selftest   # 7/7 退出码与故障注入自检返回 exit 0
./run.sh all        # ALL_GREEN=exit 0 | PARTIAL_KNOWN_TSAN_RISK=exit 20 | FAIL=exit 1
```
Phase 1 进展、审批与前置审查文档见 [`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md)、[`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md)、[`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md)、[`P1_03_02_PRE_REVIEW_PACKAGE.md`](P1_03_02_PRE_REVIEW_PACKAGE.md) 与 [`P1_03_02_PREREQUISITE_REVIEW.md`](P1_03_02_PREREQUISITE_REVIEW.md)；Phase 0 历史总结见 [`PHASE0_CLOSURE_V1_0_5.md`](PHASE0_CLOSURE_V1_0_5.md)、[`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)（`OPEN-01`–`OPEN-04`）与 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)。

Windows 端原生复现（需复制到本地 NTFS 短路径如 `C:\arcx-design-pack`，不可在 `\\wsl.localhost\` 下运行）：

```powershell
cd C:\arcx-design-pack
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify_p1_02b_windows.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\verify_p1_03_01_windows.ps1
```

> **文档状态标记说明：** 本设计包自 v1.0.1 起对所有关键设计标注状态：`DECIDED`（已确定决策）、`PLANNED`（已规划待实现）、`TO_VALIDATE`（待实验/原型确认）、`DEFERRED`（暂缓实现）、`NON_GOAL`（明确不做）。**不得将 `TO_VALIDATE` 视为已确认可行的方案。**

## ARCX 是什么

ARCX 不只是又一个压缩命令。它希望提供一套稳定、可嵌入、可诊断、以安全为默认值的归档处理能力：

- `libarcx`（`DECIDED`）：独立的 C API，供其他 C/C++ 程序和系统工具调用；在 Phase 0 验证完成前不冻结最终公共 ABI。
- `arcx`（`DECIDED`）：建立在 `libarcx` 之上的命令行客户端。
- Policy Engine（`DECIDED`）：首版采用硬约束过滤 + 确定性规则决策树，解释为什么选择某种容器、压缩过滤器和参数。
- Backend Manager（`DECIDED` / 探测机制 `TO_VALIDATE`）：通过编译期检测、运行时探测、版本映射与受控探针，记录并诊断各后端针对各操作的真实能力及可信度。
- Security Layer（`DECIDED`）：负责统一路径模型、压缩/解压安全策略、资源限制、staging 暂存与分级提交、加密策略，不把安全边界外包给外部命令或 `archive_write_disk`。

## 项目原则

1. **安全优先于方便。**（`DECIDED`）解压与压缩均不盲信输入路径、链接、权限或元数据。
2. **能力按操作与可信度描述。**（`DECIDED`）不仅拆分 read/write/list/test/stream_read/stream_write，还必须区分探测来源与 `UNKNOWN` 状态，禁止仅凭版本号推断全操作可用。
3. **选择必须可解释、流式必须真实可用。**（`DECIDED`）显式格式优先；流式管道模式不得被全量预扫描破坏。
4. **核心与后端解耦。**（`DECIDED`）`libarchive` 仅定位为受控编解码器（`TO_VALIDATE`），其类型、磁盘写入与隐式外部进程均不得渗透到引擎之外。
5. **跨平台语义诚实。**（`DECIDED`）差异集中于 `platform/` 适配层；已有目录不承诺整包原子切换，而是采用明确的文件级安全合并策略。
6. **所有性能与安全主张都要有证据。**（`DECIDED`）通过可复现基准与 Phase 0/CI 回归测试验证。

## 文档入口

- **修订与审查追踪：** [修订说明 (CHANGELOG)](CHANGELOG.md) · [审查处理表 (REVIEW_RESOLUTION)](REVIEW_RESOLUTION.md) · [文档索引](docs/README.md)
- **概览与需求：** [项目背景](docs/00-overview/PROJECT_BACKGROUND.md) · [产品愿景与边界](docs/00-overview/PRODUCT_VISION.md) · [需求规格](docs/00-overview/REQUIREMENTS.md)
- **架构与接口：** [总体架构](docs/01-architecture/ARCHITECTURE.md) · [C API 设计](docs/01-architecture/API_DESIGN.md) · [构建与 ABI 导出](docs/01-architecture/BUILD_AND_ABI_EXPORTS.md) · [数据流与状态机](docs/01-architecture/DATA_FLOW.md) · [错误模型](docs/01-architecture/ERROR_MODEL.md)
- **引擎与策略：** [后端系统](docs/02-engine/BACKEND_SYSTEM.md) · [后端能力模型](docs/02-engine/CAPABILITY_MODEL.md) · [智能决策引擎](docs/02-engine/DECISION_ENGINE.md) · [格式支持策略](docs/02-engine/FORMAT_SUPPORT.md)
- **安全与资源：** [威胁模型](docs/03-security/THREAT_MODEL.md) · [安全解压设计](docs/03-security/SECURITY_DESIGN.md) · [Staging 与恢复](docs/03-security/STAGING_AND_RECOVERY.md) · [压缩安全设计](docs/03-security/COMPRESSION_SECURITY.md) · [Unicode 与路径模型](docs/03-security/UNICODE_AND_PATHS.md) · [加密设计](docs/03-security/ENCRYPTION_DESIGN.md) · [资源与并发模型](docs/03-security/RESOURCE_AND_CONCURRENCY.md)
- **接口与验证：** [CLI 规范](docs/06-interface/CLI_SPEC.md) · [JSON 输出规范](docs/06-interface/JSON_OUTPUT_SPEC.md) · [Phase 0 验证计划](docs/05-quality/PHASE0_VALIDATION.md) · [开发路线图](docs/ROADMAP.md)

## 当前不承诺什么

- `0.1` 当前仅完成构建骨架（`P1-01A`）、上下文/错误/取消与 Path Engine（`P1-02A`/`P1-02B`）、`libarchive 3.8.11` 静态依赖集成（`P1-03-01`）与内部流式 JSON Writer（`P1-05`），**`ARCX_API_FROZEN == 0` 尚未冻结公共 ABI**；
- **`P1-03-02`（Backend Manager API 与 L1–L4 探针）仍处 `READY_FOR_INDEPENDENT_REVIEW` / `PENDING_APPROVAL`，尚未实现 C 代码且全部 `T-BM-01`–`T-BM-15` 处于 `PLANNED`**；
- **`P1-04` CLI（`doctor`/`backends`/`formats`）尚未启动，实际归档读写、压缩/解压与安全写盘/恢复（`0.2+`）尚未实现**；
- `OPEN-01`–`OPEN-04`（含 `0.1` 禁用多 Context 并发 ZIP 头部操作、macOS APFS `.dylib` `DEFERRED`）及 `OPEN-P103-02`–`05`（含 Windows `CNG` AES 运行时解密实证 `TO_VALIDATE`）保持诚实记录，不越界承诺。

## 开发约定

在开始任何实现前，必须先阅读 [`AGENTS.md`](AGENTS.md)、[`.agents/skills/arcx-development/SKILL.md`](.agents/skills/arcx-development/SKILL.md)、[`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md)、[`docs/PROJECT_STATUS.md`](docs/PROJECT_STATUS.md) 及相关 [`docs/decisions/`](docs/decisions/ADR-0012-backend-manager.md) ADR。未获 [`P1_03_02_API_APPROVAL.md`](P1_03_02_API_APPROVAL.md) 正式外部批准前，严禁提前创建 `include/arcx/capability.h`、`src/libarcx/backend/`、`src/libarcx/capability/`、扩充导出白名单或冻结公共 API。
