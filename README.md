# ARCX — Universal Archive Engine

> 一个面向开发者与自动化系统的跨平台归档处理引擎。C 核心库优先，CLI 是参考客户端。

**设计文档版本：** 1.0.5（v1.0.4 外部审查意见专项修订：修复 `clang-tidy` 错误传播、明确 `P0-12` 退出码三态 `0/20/1`、统一 `P0-07` 与 `0.1` 并发契约）  
**项目阶段：** Phase 0 外部复审待批（Linux + Windows 主基线就绪；macOS APFS 实卷 `DEFERRED`；尚未冻结正式 C API，未进入 `0.1` 正式编码）  
**主要开发环境：** Arch Linux x86_64（`GCC 16.2.1` + `Clang 23.1.5` + `CMake 4.5.1` + `Ninja 1.13.2` + `libarchive 3.8.11` + `zlib 1.4` + `libutf8proc 2.12.0`）+ Windows 11 x64 NTFS（`LLVM Clang 23.1.4` + `MSVC cl 19.52.37029`）  
**目标平台：** Linux（首发）、Windows、macOS  
**核心语言：** C11（允许在经过评审的 `platform/` 模块中使用平台适配代码）

## 快速独立复现（Phase 0 质量流水线）

```bash
cd tests/phase0/p0_12_quality_pipeline
./run.sh base       # 跑 GCC / Clang / ASan+UBSan / clang-tidy / exitcheck（5 项基础门禁全过返回 exit 0）
./run.sh selftest   # 故障注入与退出码语义自检（7/7 通过返回 exit 0）
./run.sh tsan       # 自动校验 SHA-256 编译 libarchive 3.8.11；如实保留 P0-07 ZIP mktime() 对 libc 的 TSan 告警（exit=8）
./run.sh all        # 运行全量 6 通道：ALL_GREEN=exit 0 | PARTIAL_KNOWN_TSAN_RISK=exit 20 | FAIL=exit 1
```
完整结果见 [`PHASE0_CLOSURE_V1_0_5.md`](PHASE0_CLOSURE_V1_0_5.md)、[`PHASE0_OPEN_ISSUES.md`](PHASE0_OPEN_ISSUES.md)（未解决事项 `OPEN-01`–`OPEN-04`）、[`PHASE1_IMPLEMENTATION_PLAN.md`](PHASE1_IMPLEMENTATION_PLAN.md)（`0.1` 开工任务拆分 `P1-01`–`P1-06`）、[`PHASE0_CLOSURE_V1_0_4.md`](PHASE0_CLOSURE_V1_0_4.md)（历史快照）、[`PHASE0_WINDOWS_REPORT.md`](PHASE0_WINDOWS_REPORT.md) 与 [`docs/05-quality/PHASE0_RESULTS.md`](docs/05-quality/PHASE0_RESULTS.md)。

Windows 端原生复现（需复制到本地 NTFS 短路径如 `C:\ARCX-Windows-Test`，不可在 `\\wsl.localhost\` 下运行）：

```powershell
cd C:\ARCX-Windows-Test
powershell -ExecutionPolicy Bypass -File .\run_windows_checks.ps1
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

ARCX 尚未实现，且尚未通过 Phase 0 技术验证。所有带 `TO_VALIDATE` 标记的机制（含 `libarchive` 外部程序回退边界、错误粒度映射、阻塞取消响应及 Windows/macOS 原型）均以 Phase 0 实测结论为准，不构成当前能力承诺。

## 开发约定

在开始实现前，必须先阅读 `AGENTS.md`、`.agents/skills/arcx-development/SKILL.md`、`docs/05-quality/PHASE0_VALIDATION.md` 及相关 `docs/decisions/` ADR。未完成 Phase 0 前置门禁前，不得冻结公共 ABI 或进入 `0.1` 业务编码。
