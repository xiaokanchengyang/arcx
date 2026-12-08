# 0.1 Core Skeleton Module & Interface Design (`v1.0.5` / `P1-02A` Partial Baseline)

> **STRICT BOUNDARY NOTICE:**
> - **Implementation Progress (2026-12-08):**
>   - **`P1-01A` (`PASS`):** Build system (`CMake + Ninja`), export/version skeleton (`export.h`, `version.h`), and 4-symbol whitelist passed Linux (`GCC`/`Clang`) & Windows (`MSVC`/`Clang`, CI Run `47485478667`).
>   - **`P1-02A` / `P1-02A-R1` (`PASS` — R1 `f06a1b1` Run [`47489750592`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47489750592), `cfb4f19` Run [`47491989438`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47491989438), Final Closure `5acca86` Run [`47509815775`](https://github.com/xiaokanchengyang/arcx-/actions/runs/47509815775)):** Minimal skeletons for **Module 1 (`Core Context`)**, **Module 8 (`Error Model`)**, **Module 9 (`Cancellation` inside `context.c` + `platform/`)**, and basic **`platform/` primitives** (`platform_posix.c`, `platform_win32.c`, zero `<threads.h>` requirement) are implemented with exact **30-symbol** whitelist exports (`ARCX_API_FROZEN == 0`). `arcx_context_check_checkpoint()` and `arcx_context_monotonic_now_ns()` remain **`UNFROZEN / TO_REVIEW`** pending `P1-03`/`0.2` callback-epoch design review (`start_ns` ownership). All 4 CI lanes (Linux `GCC`/`Clang` + `ASan+UBSan` + zero-suppression `TSan` `7/7`, `pkg-config --static`, Windows `MSVC` / CI `LLVM 22.1.8`) and local 4 toolchains (including local Windows `MSVC 19.52.37029.0` & `LLVM 23.1.4`) passed; macOS `APFS`/`.dylib` stays `DEFERRED`.
>   - **`P1-02B` (`arcx_path` / `utf8proc`) & `P1-03`–`P1-06` (`Backend Manager`, `libarchive`, `Policy`, `Resource Manager` runtime tracking, `JSON Writer`, `doctor`/`backends`/`formats`):** Strictly **`PLANNED`** and **NOT implemented yet**. Zero compression, extraction, archive reading, or `libarchive`/`utf8proc` code is linked in `P1-02A`.
> - **Public C API (`include/arcx/`) REMAINS UNFROZEN (`ARCX_API_FROZEN == 0`)** (`API_DESIGN.md`).
> - See [`PHASE0_OPEN_ISSUES.md`](../../PHASE0_OPEN_ISSUES.md) for preserved open risk boundaries and [`PHASE1_IMPLEMENTATION_PLAN.md`](../../PHASE1_IMPLEMENTATION_PLAN.md) (`P1-01`..`P1-06`) for the phased task breakdown.
> - All interfaces follow `ADR-0001`..`ADR-0010`, `ARCHITECTURE.md`, `CAPABILITY_MODEL.md`, `DECISION_ENGINE.md`, `ERROR_MODEL.md`, `RESOURCE_AND_CONCURRENCY.md`, `STAGING_AND_RECOVERY.md`, and `UNICODE_AND_PATHS.md`.

---

## 1. Acyclic Module Dependency DAG

```text
+-----------------------------------------------------------------------+
| 10. CLI Layer (src/cli/: argv parser, TTY, renderer, exit codes)      |
+-----------------------------------------------------------------------+
                                   |
                                   v  (uses ONLY public draft C11 headers include/arcx/)
+-----------------------------------------------------------------------+
| 1. Core Context (arcx_context, library init, plan->execute dispatch)  |
+-----------------------------------------------------------------------+
     |                 |                  |                    |
     v                 v                  v                    v
+---------+     +-------------+    +--------------+    +---------------+
|3. Policy|     |2. Backend   |    |4. Resource   |    |9. Progress /  |
| Engine  |---->|  Manager    |    |   Manager    |    | Cancellation  |
+---------+     +-------------+    +--------------+    +---------------+
     |                 |                  |                    |
     v                 +--------+---------+--------------------+
     |                          |
     |            +-------------+-------------+
     |            v                           v
     |     +--------------+           +---------------+
     |     |5. Archive    |           |6. Archive     |
     |     |   Reader     |           |   Writer      |
     |     +--------------+           +---------------+
     |            |                           |
     |            +-------------+-------------+
     |                          |
     v                          v
+-----------------------------------------------------------------------+
| 7. Filesystem Adapter & Path/Security Layer                           |
|    (arcx_path_view, utf8proc collision index, POSIX dirfd, Win32 W,   |
|     Mode A/B staging/commit, compression self-exclusion & TOCTOU)     |
+-----------------------------------------------------------------------+
                                   |
                                   v
+-----------------------------------------------------------------------+
| 8. Error Model (arcx_result_status, arcx_error, warnings,             |
|                 diagnostic codes; orthogonal dependency across layers)|
+-----------------------------------------------------------------------+
```

### Hard Dependency Rules
1. `CLI Layer` MUST depend **only** on `include/arcx/` (never includes `src/libarcx/*` internals or `<archive.h>`/`<windows.h>`).
2. `Policy Engine` performs **zero I/O** and inspects capabilities **strictly** via `Backend Manager` read-only queries (`CAPABILITY_MODEL.md`).
3. `Archive Reader` & `Archive Writer` own `libarchive` codec handles via `Backend Manager` adapters and **never** invoke `archive_write_disk`, `archive_read_disk`, `archive_read_support_format_all`, `archive_read_support_filter_all`, or `*_program()` (`ADR-0006`).
4. All OS headers (`<fcntl.h>`, `<unistd.h>`, `<windows.h>`, `<winioctl.h>`) are strictly confined to `Filesystem Adapter` (`src/libarcx/platform/`).
5. **No upward dependencies:** Lower layers report errors via `Error Model` and check limits/cancellation via borrowed read/atomic handles passed down from `Core Context`.

---

## 2. Detailed Design of the 10 Modules

### Module 1: Core Context (`arcx_context` & Library Bootstrap — `P1-02A` Minimal Skeleton Implemented)
- **Responsibilities:**
  - Global retryable one-time bootstrap (`arcx_global_init()` using platform lock / double-checked state in `platform/`: `P1-02A` initializes platform monotonic clock/primitives ONLY without Backend/libarchive registration; future `P1-03` will bind static capability tables and optional `tzset()`, noting per `P0_07_RISK_CLOSURE_REPORT.md` that `tzset()` warm-up is `TO_VALIDATE` and does NOT by itself eliminate concurrent `libc` `mktime()` TSan races).
  - Owns per-operation `arcx_resource_limits` (`struct_size`/`version`-validated defensive defaults), atomic cancellation state + monotonic `start_ns` deadline checking (`arcx_context_check_checkpoint()`), and optional `arcx_log_fn` (`P1-02A`); progress/passphrase callbacks & operation result collectors remain `PLANNED` for later stages.
  - Future orchestration of `plan -> execute` and diagnostic flows (`PLANNED`).
- **Draft Interface (`P1-02A`, UNFROZEN):**
  - `arcx_global_init(arcx_error **out_err)`
  - `arcx_resource_limits_init()`, `arcx_context_options_init()`
  - `arcx_context *arcx_context_create(const arcx_context_options *opts, arcx_error **out_err)`
  - `void arcx_context_destroy(arcx_context *ctx)`
  - `arcx_context_get_limits()`, `arcx_context_request_cancel()`, `arcx_context_is_cancelled()`, `arcx_context_reset_cancel()`, `arcx_context_check_checkpoint()` (`UNFROZEN / TO_REVIEW`: single-owner-thread boundary; `start_ns` epoch ownership to be reviewed in `P1-03`/`0.2`), `arcx_context_monotonic_now_ns()` (`UNFROZEN / TO_REVIEW`: stateless clock query returning `0` on failure)
- **Thread-Safety & `0.1` vs `0.2+` Concurrency Contract:**
  - **Per-context:** Single-thread confined per `arcx_context *`; callbacks MUST NOT re-enter the same `arcx_context *`. **ONLY** `arcx_context_request_cancel(ctx)` is safe to call from another thread while `ctx` is live, and is **NOT async-signal-safe**. Caller MUST join/stop all external cancel callers before `arcx_context_destroy(ctx)`.
  - **Host invariant:** Host process MUST NOT modify `TZ` or `LC_CTYPE` concurrently during any `libarcx` call.
  - **`0.1` Multi-Context Scope (`DECIDED` restriction):** `0.1 Core Skeleton` only delivers single-thread / serialized context execution (`doctor`, `backends`, `formats`, ABI probes). **Concurrent multi-context ZIP header operations are NOT supported in `0.1`**, and multi-context concurrency upgrade waits for the **`0.2+` `arcx_zip_tz_mutex` TSan verification gate (`TO_VALIDATE`)**.
- **Ownership:** Caller owns `ctx` via create/destroy (never call `free()`); `ctx` borrows caller callback pointers only for active calls.

### Module 2: Backend Manager (`src/libarcx/backend/` + `capability/`)
- **Responsibilities:**
  - Maintains immutable static registry of adapters (`libarchive` adapter in `0.1`; external adapter `DEFERRED`).
  - Implements the **4-Layer Capability Probe (`CAPABILITY_MODEL.md`)**:
    1. Compile-time macro capabilities;
    2. Runtime symbol / linked library presence (`archive_*_version() != NULL`);
    3. Linked library version constraints;
    4. Active minimal runtime probe (e.g., `archive_write_set_format_*` / `archive_read_support_filter_*` returning exact `ARCHIVE_OK` — `ARCHIVE_WARN` immediately frees handle and disqualifies fallback per `P0-04` double-lock).
  - **Declared vs Executed Capability Contract:** Distinguishes `SUPPORTED`, `LIMITED` (e.g. `tar_ustar` 256B limit, `zip_streamable` unknown size, `zstd` 128 MiB fixed window), `UNKNOWN`, `UNSUPPORTED` (e.g. `7zip` `stream_read`, `libarchive` `max_codec_memory_bytes`), and `DISABLED` (e.g. `ZipCrypto` write).
  - **Hard Non-Downgrade Guarantee:** Before execution, verifies requested plan constraints against verified backend capabilities; if caller demands a hard constraint backed only by `UNKNOWN` or `UNSUPPORTED` (e.g. `max_codec_memory_bytes` under `libarchive`), returns `ARCX_ERR_UNSUPPORTED` / `ARCX_ERR_CONSTRAINT_UNMET` (`ADR-0006` A + C).
- **Thread-Safety & Mutex Ownership:** Registry & cached `arcx_capability_snapshot` are immutable after bootstrap (`thread-safe read-only`). Any future **`0.2+` `arcx_zip_tz_mutex`** (`PLANNED` / `TO_VALIDATE`, NOT claimed verified in `0.1`) belongs exclusively to `Backend Manager` (`libarchive` adapter singleton over `platform/` mutex primitive: POSIX `pthread_mutex_t` / Win32 `SRWLOCK`), protecting ONLY ZIP `archive_read_next_header()` and `archive_write_header()` calls in Modules 5 & 6 once TSan Experiment 1 & Experiment 2 pass with `exit=0`.

### Module 3: Policy Engine (`src/libarcx/policy/`)
- **Responsibilities:**
  - Deterministic hard-constraint filter + rule decision tree (`ADR-0010`, `DECISION_ENGINE.md`) producing immutable `arcx_plan *`.
  - Evaluates stream seekability (`ADR-0007`), compression vs container separation (`--stream`), encryption rules (`DISABLED` write baseline in `0.1`), resource limits, and target platform constraints.
  - Emits human- and JSON-serializable explanation trace (`DecisionPlan` steps, rejected candidates with exact reasons, non-fatal warnings).
- **Thread-Safety & Ownership:** Pure deterministic computation; zero disk/network I/O. Allocates `arcx_plan *` owned by caller until `arcx_plan_free(plan)`.

### Module 4: Resource Manager (`src/libarcx/security/resource.c`)
- **Responsibilities:**
  - Tracks multi-dimensional `arcx_resource_limits` across every active read/write session (`RESOURCE_AND_CONCURRENCY.md`):
    - `max_entries`, `max_file_size_bytes`, `max_total_size_bytes`, `max_sparse_logical_bytes`, `max_metadata_bytes` (PAX/header guard), `max_path_length`, `max_directory_depth`, `max_compression_ratio`, `max_elapsed_ms` (monotonic clock).
  - Separates **Codec Memory Limit** (`UNSUPPORTED` enforced via Module 2 before run) vs **Output/Staging Memory** vs **Total Byte Budget**.
  - Enforces decompression bomb defense (bytes written/decoded + ratio vs `read_callback` raw compressed bytes).
- **Ownership & Error Propagation:** Embedded inside active execution state (`1:1` with running operation); increments counters atomically or under active worker thread, immediately returning `ARCX_ERR_LIMIT_EXCEEDED` or `ARCX_ERR_TIMEOUT` on breach.

### Module 5: Archive Reader (`src/libarcx/backend/reader.c`)
- **Responsibilities:**
  - Executes dual-state-machine reading (`ADR-0007`):
    - Seekable input (`detect`/`list`/`test`/`extract`): supports pre-scan, collision index construction, and Mode A/B staging selection.
    - Non-seekable stream (`--stdin` / pipe): strictly single-pass without buffering entire archive to disk.
  - Registers ONLY Tier-1 whitelist formats (never `archive_read_support_format_all()`) and verified native filters (`P0-04` double-lock).
  - **Integrity Bypass for `.tar.gz` (`TASK-01`):** Wraps raw input stream in a single-pass `zlib(15+16)` CRC32+ISIZE verifier and drains stream to physical EOF on strict `test`/`extract`, preventing `libarchive` gzip silent trailer bypass (`archive_read_support_filter_gzip.c:426`).
  - Checks `Progress / Cancellation` at **BOTH** custom `read_callback` **AND** outer `archive_read_data_block()` loop (`P0-06`: <0.10 ms XZ bomb abort latency).
  - Applies read-only `nl_langinfo(CODESET)` + RFC-3629 UTF-8 inspection before reading/mapping `arcx_path_view` (`P0-07`).

### Module 6: Archive Writer (`src/libarcx/backend/writer.c`)
- **Responsibilities:**
  - Consumes validated filesystem entries from `Filesystem Adapter` (`COMPRESSION_SECURITY.md`) and encodes into target format/filter from `DecisionPlan`.
  - Enforces `P0-07`/`TASK-02` zero-`setlocale` PAX encoding guard: checks host `CODESET` read-only and routes `REQUIRE_UTF8` vs `ALLOW_RAW_FALLBACK` (`hdrcharset=BINARY` + `set_pathname()`), strictly blocking `update_pathname_utf8()` on non-UTF-8 locales to eliminate `libarchive` `NULL` dereference `SIGSEGV`.
  - Disables `ZipCrypto` write permanently and defaults `0.1` encryption writes to `DISABLED` (`P0-05`).
  - Buffers atomic output via temporary stage file + atomic rename (`Mode A`), never corrupting pre-existing target archives on mid-write failure/cancel.

### Module 7: Filesystem Adapter (`src/libarcx/platform/` + `src/libarcx/path/`)
- **Responsibilities:**
  - **Unified Path & Collision Engine (`P0-10`):** Maintains immutable `raw_bytes` + `display_utf8` + `utf8proc` per-policy `collision_key` (`POSIX_BYTES`, `NTFS_WIN32`, `MACOS_APFS`, `CROSS_STRICT`), preserving raw bytes untouched (`raw=INTACT`).
  - **POSIX Safe Operations (`P0-08`):** Non-recursive heap stack `dirfd` traversal using `openat`, `mkdirat`, `fstatat(..., AT_SYMLINK_NOFOLLOW)`, `unlinkat`, `renameat2(..., RENAME_NOREPLACE)`, `O_NOFOLLOW | O_DIRECTORY | O_EXCL | O_CLOEXEC`, SetUID/SetGID bit stripping, and `(st_dev, st_ino)` self-exclusion + TOCTOU append/truncate checks.
  - **Windows Safe Operations (`P0-09`):** Pure wide-char Win32 APIs (`CreateFileW`, `MoveFileExW`, `RemoveDirectoryW`), strict `MultiByteToWideChar(MB_ERR_INVALID_CHARS)`, component checks (drive/UNC/`\\?\`/traversal/reserved `CON`..`LPT9`/trailing space & dot/illegal chars), controlled `\\?\` prefix for >260 char paths, `FILE_FLAG_OPEN_REPARSE_POINT` + `FileAttributeTagInfo` reparse guard, and iterative heap-stack non-recursive cleanup.
  - **Mode A / Mode B Staging & Commit (`ADR-0008`):** Manages `.arcx-stage-<pid>-<rand>` + `.arcx-stage.meta` (`ACTIVE_STAGING` vs `ORPHAN_STAGING`), pre-commit collision scan, and file-level commit reporting (`PARTIAL_SUCCESS` on mid-commit `ENOSPC` or Windows `ERROR_ACCESS_DENIED (5)` / `ERROR_SHARING_VIOLATION (32)`).

### Module 8: Error Model (`src/libarcx/core/error.c`)
- **Responsibilities:**
  - Separates operation outcome `arcx_result_status` (`OK`, `PARTIAL_SUCCESS`, `CANCELLED`, `ERROR`) from root cause `arcx_error_category` (I/O, security violation, collision, resource limit, corrupt input, missing/wrong passphrase, unsupported capability, internal).
  - Stores non-fatal per-entry skips/warnings inside `arcx_operation_result` (`warnings` + `skipped_entries` + `committed_entries` + `failed_entries` + `remaining_staging_path`) while keeping top-level `out_error == NULL` on `OK` / `PARTIAL_SUCCESS` (`API_DESIGN.md`).
  - **Cancellation & Passphrase Immunity:** Prioritizes `Core Context` atomic cancel/deadline state and structured libarchive error-string parsing where `libarchive` overwrites `archive_errno()` (e.g. `-1`/`134` on cancel/wrong passphrase per `P0-05`/`P0-06`), and treats both Win32 `ERROR_ACCESS_DENIED (5)` and `ERROR_SHARING_VIOLATION (32)` on replacing locked targets as contention `IO_ERROR`.

### Module 9: Progress / Cancellation (`src/libarcx/core/context.c` + `platform/` — `P1-02A` Cancellation Primitives Implemented)
- **Responsibilities:**
  - Cross-thread atomic `cancel_requested` (`platform_posix.c` C11 `<stdatomic.h>` / `__atomic` release-acquire; `platform_win32.c` `InterlockedExchange` / `InterlockedCompareExchange`) + monotonic clock (`clock_gettime(CLOCK_MONOTONIC)` / `QueryPerformanceCounter`) enforcing overflow-safe elapsed deadline checks in `arcx_context_check_checkpoint()`.
  - Thread-safe `arcx_context_request_cancel(ctx)` is idempotent, NOT async-signal-safe, and uses no asynchronous forced thread interruption (`pthread_cancel` / `siglongjmp`).
  - Throttled progress callbacks (`bytes_processed`, `entries_processed`, `arcx_path_view`) remain `PLANNED` for later `0.1`/`0.2+` operation batches.
- **Propagation Latency Rule:** Checked at **every** `read_callback`, `write_callback`, and **every** outer `archive_read_data_block()` / staging step (`<= 1 ms` bounded software cancellation).

### Module 10: CLI Layer (`src/cli/`)
- **Responsibilities:**
  - Parses flags (`compress`, `extract`, `list`, `test`, `detect`, `doctor`, `formats`, `backends`, `explain`), enforces `--stream` vs `--stdin`/`--stdout` semantics and `-o` extension mismatch rejection (`CLI_SPEC.md`).
  - Translates Ctrl-C / `SIGINT` / `SIGTERM` into `arcx_context_request_cancel(ctx)` (never abruptly deleting active state or swallowing cleanup diagnostics).
  - Renders human TTY summaries or strict schema-checked `--json` via zero-dependency streaming `json_writer` (`JSON_OUTPUT_SPEC.md`).
  - Maps `arcx_result_status` (including distinct non-zero exit code for `PARTIAL_SUCCESS`) deterministically to OS process exit codes.

---

## 3. Verification Boundary for `0.1` Entry

- `0.1 Core Skeleton` only builds the skeleton of Modules 1–4, 8–10, capability probing, `doctor`/`backends`/`formats`, JSON writer, and C11/C++17 ABI smoke tests (`ROADMAP.md` Phase 1).
- Full archive extraction (`0.3`) and compression (`0.4`) remain gated behind `0.1` + `0.2` completion and formal Phase 0 external review approval.
