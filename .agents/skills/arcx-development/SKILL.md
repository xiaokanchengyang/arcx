# Skill: ARCX Development (v0.1.0-pre / Phase 1)

## When to use

当任务涉及 ARCX 架构、Phase 1 Core Skeleton（`P1-01`–`P1-06`）、公共 C ABI（`ARCX_API_FROZEN == 0`）、Backend Manager（`P1-03`）、Path Engine（`P1-02B`）、静态依赖工程（`P1-03-01`）、JSON Writer（`P1-05`）、流式状态机、安全压缩/解压或 CI 回归验证时使用。

## Required context

1. 先阅读根目录 `AGENTS.md`、`docs/PROJECT_STATUS.md`、`PHASE1_IMPLEMENTATION_PLAN.md` 与 `docs/README.md`（理解 `ACCEPTED / PASS`、`READY_FOR_INDEPENDENT_REVIEW`、`PENDING_APPROVAL`、`PLANNED`、`TO_VALIDATE`、`DEFERRED` 状态标记）。
2. 若涉及 `P1-03` Backend Manager 或 `P1-03-02` 审批门槛，必须阅读：
   - `P1_03_02_API_APPROVAL.md`、`P1_03_BACKEND_MANAGER_DESIGN.md`、`docs/02-engine/BACKEND_MANAGER_ARCHITECTURE.md`
   - `docs/decisions/ADR-0012-backend-manager.md`、`tests/phase1/p1_03_design/DECISION_LOG.md`、`tests/phase1/p1_03_design/TEST_MATRIX.md`
   - 先前实测基线：`docs/05-quality/PHASE0_VALIDATION.md` 与 `PHASE0_OPEN_ISSUES.md`（`OPEN-01`–`OPEN-04`）
3. 若涉及 API/ABI/构建改动，必须阅读：
   - `docs/01-architecture/API_DESIGN.md`
   - `docs/01-architecture/ERROR_MODEL.md`
   - `docs/01-architecture/ABI_STABILITY.md`
   - `docs/01-architecture/BUILD_AND_ABI_EXPORTS.md`
   - `docs/01-architecture/DATA_FLOW.md`
4. 若涉及安全、路径、压缩、解压、加密或资源并发改动，必须阅读：
   - `docs/03-security/THREAT_MODEL.md`
   - `docs/03-security/SECURITY_DESIGN.md`
   - `docs/03-security/STAGING_AND_RECOVERY.md`
   - `docs/03-security/COMPRESSION_SECURITY.md`
   - `docs/03-security/UNICODE_AND_PATHS.md`
   - `docs/03-security/ENCRYPTION_DESIGN.md`
   - `docs/03-security/RESOURCE_AND_CONCURRENCY.md`
5. 若涉及后端、能力探测、格式或策略改动，必须阅读：
   - `docs/02-engine/BACKEND_SYSTEM.md`
   - `docs/02-engine/CAPABILITY_MODEL.md`
   - `docs/02-engine/DECISION_ENGINE.md`
   - `docs/02-engine/FORMAT_SUPPORT.md`
6. 若涉及 CLI 或 JSON 输出，必须阅读：
   - `docs/06-interface/CLI_SPEC.md`
   - `docs/06-interface/JSON_OUTPUT_SPEC.md`

## Workflow

1. Identify the Phase 1 task ID (`P1-01`–`P1-06`), requirement ID, affected ADR (`ADR-0001`..`ADR-0012`), and approval gate (`PENDING_APPROVAL` vs `ACCEPTED / PASS`).
2. Never treat a `TO_VALIDATE` or `PLANNED` item as `PASS`; never modify accepted `P1-02B`/`P1-03-01`/`P1-05` source casually; never implement unapproved `P1-03-02` / `P1-04` C APIs before formal approval.
3. Identify public/private boundaries (`include/arcx/` 30-symbol `ARCX_API_FROZEN == 0` whitelist vs internal `src/libarcx/` modules).
4. Propose the smallest safe change obeying `MANIFEST.md` and `SHA256SUMS.txt` tracking.
5. Add regression/security tests (no `pthread_barrier_t`, zero TSan suppressions) before or with implementation.
6. Keep all cross-referenced documents, `MANIFEST.md`, and `SHA256SUMS.txt` synchronized when behavior or assumptions change.
7. Run available tests (`scripts/verify_p1_*` & CTest) and report exact commands, raw logs, platform scope, and unverified gaps.

## Safety prohibitions

- Never use `system()`, `popen()`, or shell string concatenation to invoke external tools.
- Never allow `libarchive` `*_program` filters or external tool fallbacks in the engine without going through ARCX's platform process adapter.
- Never call `archive_read_support_format_all()` or `*_filter_all()` on untrusted input; use an audited format allowlist.
- Never use `archive_write_disk`, `archive_read_disk`, or `archive_read_extract*` for untrusted extraction.
- Never write extracted files by blindly joining destination path and archive path.
- Never apply destructive global Unicode normalization to all archive paths; preserve raw bytes alongside safe display forms (`arcx_path` / `utf8proc 2.12.0`).
- Never claim an existing non-empty directory can be atomically committed via a single `rename()`.
- Never break true streaming (`--stdin`/`--stdout` or pipe inputs) by forcing full-archive pre-scan buffering.
- Never freeze public C API (`ARCX_API_FROZEN` must remain `0`) or expand exported symbols beyond `30` without explicit formal `P1-03-02` approval.
- Never claim `0.1` supports concurrent multi-`arcx_context` ZIP header operations (`OPEN-02` remains active) or use TSan suppressions.
- Never confuse `--stream` (raw compressed stream) with `--stdin` / `--stdout` (I/O endpoints).

## Deliverable style

Prefer small, reviewable changes. Explicitly state status tags (`PLANNED`, `TO_VALIDATE`, `DEFERRED`, `PENDING_APPROVAL`, `ACCEPTED / PASS`), assumptions, unverified platforms, residual risks, SHA-256 integrity state, and documentation updates. Do not execute destructive cleanup or system configuration changes without explicit user approval.
