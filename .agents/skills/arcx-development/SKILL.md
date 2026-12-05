# Skill: ARCX Development (v1.0.1)

## When to use

当任务涉及 ARCX 需求、架构、C API、格式后端、流式与状态机、安全压缩/解压、路径与 Unicode、资源并发、CLI/JSON 规范或 Phase 0 验证时使用。

## Required context

1. 先阅读根目录 `AGENTS.md` 与 `docs/README.md`（理解 `DECIDED` / `PLANNED` / `TO_VALIDATE` / `DEFERRED` / `NON_GOAL` 状态标记）。
2. 若涉及 Phase 0 原型或技术验证，先阅读：
   - `docs/05-quality/PHASE0_VALIDATION.md`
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

1. Identify the requirement ID, affected ADR (`ADR-0001`..`ADR-0010`), and design status tag (`DECIDED` vs `TO_VALIDATE`).
2. Never treat a `TO_VALIDATE` item as a proven capability—check `PHASE0_VALIDATION.md` first.
3. Identify public/private boundaries (`include/arcx/` vs internal backend/security/platform layers).
4. Propose the smallest safe implementation or Phase 0 experiment.
5. Add regression/security tests before or with implementation.
6. Keep all cross-referenced documents and ADRs synchronized when behavior or assumptions change.
7. Run available tests and report exact commands, platform scope, and unverified gaps.

## Safety prohibitions

- Never use `system()`, `popen()`, or shell string concatenation to invoke external tools.
- Never allow `libarchive` `*_program` filters or external tool fallbacks in the engine without going through ARCX's platform process adapter.
- Never call `archive_read_support_format_all()` on untrusted input; use an audited format allowlist.
- Never use `archive_write_disk` for untrusted extraction; write through ARCX's Security Layer + Platform Layer.
- Never write extracted files by blindly joining destination path and archive path.
- Never apply destructive global Unicode normalization to all archive paths; preserve raw bytes alongside safe display forms.
- Never claim an existing non-empty directory can be atomically committed via a single `rename()`.
- Never break true streaming (`--stdin`/`--stdout` or pipe inputs) by forcing full-archive pre-scan buffering.
- Never freeze public C API before Phase 0 validation gates pass.
- Never confuse `--stream` (raw compressed stream) with `--stdin` / `--stdout` (I/O endpoints).

## Deliverable style

Prefer small, reviewable changes. Explicitly state status tags, assumptions, unverified platforms, residual risks, and documentation updates. Do not execute destructive cleanup or system configuration changes without explicit user approval.
