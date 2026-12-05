# P0-06 Cancellation, Timeout & Error Granularity Validation

- **Validation Target:** `libarchive 3.8.11` (`zlib 1.4`, `libzstd 1.6.0`, `liblzma 5.8.4`)
- **Tooling:** GCC 16.2.1 & Clang 23.1.5 (`-std=c11 -Werror`), C11 `<stdatomic.h>`, POSIX `pthreads` trigger thread, guarded `fork()` child (`RLIMIT_CPU=15s`, `RLIMIT_AS=512–1024 MiB`), parent `waitpid(..., WNOHANG)` `SIGKILL` watchdog
- **Source & Harness:** [CMakeLists.txt](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_06_cancellation/CMakeLists.txt), [main.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_06_cancellation/src/main.c), [run.sh](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_06_cancellation/run.sh)
- **Raw Logs:** [p0_06_cancellation.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_06_cancellation.log) (GCC), [p0_06_cancellation_clang.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_06_cancellation_clang.log) (Clang)

---

## 1. Cancellation Latency & High-Ratio Bomb Interruptibility

Measured cancellation latency from `atomic_store_explicit(&flag, 1, memory_order_release)` in background thread until `libarchive` read loop exits (`read_callback` abort + optional outer `archive_read_data_block()` loop checkpoint):

| Case | Compressed Size | Callback Strategy | Decoded Before Exit (GCC / Clang) | `cb_calls` (abort) (GCC / Clang) | Latency Post-Trigger (GCC / Clang) | Returned Error Reported by `libarchive` (GCC) |
|---|---:|---|---:|---:|---:|---|
| `large_zip_cancel_10ms` | 18,855,554 B | callback + outer check | 1.55 MB / 1.66 MB | 53(0) / 57(0) | 0.31 ms / 0.20 ms | `blk=ARCHIVE_OK`, `errno=0` (caught at outer checkpoint) |
| `large_zstd_cancel_10ms` | 16,980,593 B | callback + outer check | 12.45 MB / 13.24 MB | 385(0) / 411(1) | 0.05 ms / 0.02 ms | GCC outer `ARCHIVE_OK`; Clang cb `ARCHIVE_FATAL`, `errno=-1`, `"Truncated tar archive detected while reading data"` |
| `large_xz_cancel_10ms` | 8,819,660 B | callback + outer check | 0.59 MB / 0.52 MB | 19(0) / 19(1) | 0.03 ms / 0.20 ms | GCC outer `ARCHIVE_OK`; Clang cb `ARCHIVE_FATAL`, `errno=-1`, `"Truncated tar archive detected while reading data"` |
| `bomb128M_zip_cb_only_5ms` | 130,588 B | callback ONLY (`outer=0`) | 8.39 MB / 4.17 MB | 3(1) / 2(1) | 3.32 ms / 0.08 ms | `blk=ARCHIVE_FATAL`, `errno=134`, `"Truncated ZIP file body"` |
| `bomb128M_zstd_cb_only_5ms` | 4,184 B | callback ONLY (`outer=0`) | **131.46 MB / 131.46 MB** | 2(1) / 2(1) | **17.84 ms / 20.99 ms** | `blk=ARCHIVE_FATAL`, `errno=-1`, `"Truncated tar archive detected while reading data"` |
| `bomb128M_xz_cb_only_5ms` | 19,708 B | callback ONLY (`outer=0`) | **27.20 MB / 27.20 MB** | 2(1) / 2(1) | **51.26 ms / 51.03 ms** | `blk=ARCHIVE_FATAL`, `errno=-1`, `"Truncated tar archive detected while reading data"` |
| `bomb128M_xz_with_outer_5ms` | 19,708 B | callback + **outer check** | **3.08 MB / 3.01 MB** | 1(0) / 1(0) | **0.10 ms / 0.04 ms** | `blk=ARCHIVE_OK`, `errno=0` (caught at first data block!) |
| `large_xz_timeout_20ms` | 8,819,660 B | deadline in cb + outer | 1.11 MB / 1.11 MB | 38(1) / 36(0) | 20.54 ms / 20.21 ms | GCC cb `errno=-1` (`"Truncated..."`); Clang outer `ARCHIVE_OK` |
| `bomb128M_zstd_timeout_5ms` | 4,184 B | deadline in cb + outer | 28.31 MB / 28.05 MB | 1(0) / 1(0) | 5.01 ms / 5.00 ms | `blk=ARCHIVE_OK`, `errno=0` (stopped cleanly on deadline) |
| `pre_cancelled_open_hdr` | 8,819,660 B | cancelled pre-`open1` | 0 B | 1(1) / 1(1) | **0.02 ms / 0.01 ms** | `open=ARCHIVE_FATAL`, `hdr=ARCHIVE_FATAL`, **`errno=125` (`ECANCELED`)**, `"Cancelled in read_callback"` |

### Critical Architectural Findings from Cancellation & Bomb Tests

1. **`read_callback` Alone Cannot Bound High-Ratio Bombs:** A 128 MiB all-zero Zstd bomb compresses to **4,184 B** (`> 32,000:1`). With 4 KB input chunks, `libarchive` fetches only `2` callbacks and finishes/nearly-finishes decoding all **131.46 MB** inside a single filter cycle (`18–21 ms` latency; **51 ms / 27.20 MB** for XZ) before `read_callback` is consulted again. Checking the atomic cancel/timeout token on **EVERY `archive_read_data_block()` iteration** is mandatory and drops `bomb128M_xz` abort latency from `51.26 ms -> 0.10 ms` and output from `27.20 MB -> 3.08 MB`.
2. **`libarchive` Overwrites `archive_errno()` and `archive_error_string()` During Aborted Reads:** Although `stream_read_cb` explicitly invoked `archive_set_error(a, ECANCELED, "Cancelled in read_callback")` (or `ETIMEDOUT`), higher layers (`tar` / `zip`) frequently overwrite `errno` to `-1` or `134` (`ARCHIVE_ERRNO_FILE_FORMAT`) and emit `"Truncated tar archive detected while reading data"` or `"Truncated ZIP file body"`! **Rule:** ARCX MUST evaluate its own context atomic `cancel_requested` / `timed_out` state FIRST, before inspecting `archive_errno(a)`, or cancelled/timed-out operations will be misclassified as archive corruption!
3. **Subprocess Resource Guard Insight:** During an earlier test iteration, generating a 16–32 MiB preset-6 XZ fixture inside a child constrained to `RLIMIT_AS=512 MiB` failed inside `liblzma` encoder initialization (`"Internal error initializing compression library: Cannot allocate memory"`). Pre-isolating decompression children under `RLIMIT_AS=512 MiB` / `RLIMIT_CPU=15s` + parent `WNOHANG` `SIGKILL` watchdog succeeded 100%.

---

## 2. Error Granularity Matrix (Truncation, CRC/Payload Corruption, Unknown Method)

Observed identically under both GCC 16.2.1 and Clang 23.1.5:

| Scenario | `open` | `hdr` | `blk` | Post-entry `hdr2` | `archive_errno(a)` | `archive_error_string(a)` | Decoded | Classification |
|---|---|---|---|---|---:|---|---:|---|
| `truncated_zip` | `ARCHIVE_OK` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `-1` | `"ZIP decompression failed (-5)"` | 65,495 B | Fatal truncation |
| `crc_corrupt_zip` | `ARCHIVE_OK` | `ARCHIVE_OK` | `ARCHIVE_FAILED` | `ARCHIVE_OK` | `-1` | `"ZIP bad CRC: 0x... should be 0x2e2850f3"` | 0 B | Per-entry `ARCHIVE_FAILED` |
| `unknown_method99_zip` | `ARCHIVE_OK` | `ARCHIVE_OK` | `ARCHIVE_FAILED` | `ARCHIVE_OK` | `134` | `"Unsupported ZIP compression method (99: aes)"` | 0 B | Unsupported method (`errno=134`) |
| `truncated_tar_gz` | `ARCHIVE_OK` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `-1` | `"Truncated tar archive detected while reading data"` | 65,024 B | Fatal truncation |
| `payload_corrupt_tar_gz` | `ARCHIVE_FATAL` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `-1` | `"gzip decompression failed"` | 0 B | Filter error (`errno=-1`) |
| `crc_trailer_corrupt_tar_gz` | **`ARCHIVE_OK`** | **`ARCHIVE_OK`** | **`ARCHIVE_EOF`** | **`ARCHIVE_EOF`** | **`0`** | **`"none"`** | **131,072 B** | **SILENT BYPASS (tar stops at zero-blocks before gzip CRC32 trailer!)** |
| `truncated_tar_zst` | `ARCHIVE_FATAL` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `-1` | `"Truncated zstd input"` | 0 B | Fatal truncation (`errno=-1`) |
| `crc_corrupt_tar_zst` | `ARCHIVE_OK` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `-1` | `"Truncated tar archive detected while reading data"` | 130,560 B | Filter/container mismatch |
| `truncated_tar_xz` | `ARCHIVE_OK` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `-1` | `"Truncated tar archive detected while reading data"` | 65,024 B | Fatal truncation |
| `crc_corrupt_tar_xz` | `ARCHIVE_FATAL` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `-1` | `"Lzma library error: Corrupted input data"` | 0 B | LZMA stream corruption |
| `invalid_magic_for_tarxz` | `ARCHIVE_FATAL` | `ARCHIVE_FATAL` | `ARCHIVE_OK` | `ARCHIVE_FATAL` | `134` | `"Unrecognized archive format"` | 0 B | Bad format (`errno=134`) |

### Key Error-Model Takeaways

- **`errno = -1` Overloading:** `libarchive` uses internal generic `-1` (`ARCHIVE_ERRNO_MISC` / unmapped) across CRC mismatches, zstd/xz/gzip failures, truncation, and overwritten cancellations, and uses `134` (`ARCHIVE_ERRNO_FILE_FORMAT`) for unrecognized format AND unsupported ZIP compression method AND truncated ZIP body. ARCX error mapping cannot rely solely on `archive_errno(a)`.
- **Sanitizer `RLIMIT_AS` Shadow Memory Interaction (`P0-12` Discovery):** Child subprocess sandboxing via `setrlimit(RLIMIT_AS, ...)` conflicts with ASan/TSan multi-terabyte shadow virtual mappings (`mmap ENOMEM`), requiring Sanitizer builds to rely on `RLIMIT_CPU` + watchdog (`RLIMIT_DATA` optional) rather than `RLIMIT_AS`.

---

## 3. TASK-01 Risk Closure: `.tar.gz` Integrity Verification (Logical TAR EOF vs Physical GZIP Trailer)

Upstream source inspection of `libarchive 3.8.11` revealed **two independent gaps**:
1. **TAR early logical EOF ([archive_read_support_format_tar.c:777,805](file:///tmp/libarchive-3.8.11/libarchive/archive_read_support_format_tar.c#L777-L805)):** Stopping on the first 512-byte zero EOF block skips remaining trailing input unless `read_concatenated_archives=1` is enabled.
2. **GZIP filter NEVER checks CRC32 or ISIZE ([archive_read_support_filter_gzip.c:365-366, 426](file:///tmp/libarchive-3.8.11/libarchive/archive_read_support_filter_gzip.c#L426)):** `libarchive` initializes `inflateInit2(..., -15)` (raw DEFLATE without gzip wrapper) and leaves `/* XXX TODO: Verify the length and CRC. */` unimplemented inside `consume_trailer()`. Thus even draining `read_concatenated_archives=1` ONLY checks that 8 trailing bytes exist (`"Truncated gzip input"`), never verifying CRC32 or ISIZE.

### 3.1 Verification Solution & Side-by-Side Test Matrix (GCC & Clang)

Prototyped a **single-pass `read_callback` tee + post-`ARCHIVE_EOF` drain** using `zlib 1.4` `inflateInit2(&zs, 15 + 16)` (supports concatenated gzip members via `inflateReset` without external `gzip` execution and works identically on non-seekable `--stdin` pipes):

| Scenario | Expected | `libarchive` Default | `libarchive` (`read_concatenated_archives=1`) | ARCX `zlib(15+16)` Tee + Drain |
|---|---|---|---|---|
| `targz_valid` | `VALID` | `ARCHIVE_EOF` (`e=0`) | `ARCHIVE_EOF` (`e=0`) | **`PASS`** (`m=1`) |
| `targz_corrupt_crc32` | `FAIL` | **`ARCHIVE_EOF` (`e=0`, MISSED!)** | **`ARCHIVE_EOF` (`e=0`, MISSED!)** | **`REJECT_ZLIB`** (`zlib=-3 incorrect data check`) |
| `targz_corrupt_isize` | `FAIL` | **`ARCHIVE_EOF` (`e=0`, MISSED!)** | **`ARCHIVE_EOF` (`e=0`, MISSED!)** | **`REJECT_ZLIB`** (`zlib=-3 incorrect length check`) |
| `targz_trunc_trailer4B` | `FAIL` | `ARCHIVE_FATAL` (`e=-1`) | `ARCHIVE_FATAL` (`e=-1`) | **`REJECT_TAR`** (`tar=ARCHIVE_FATAL`) |
| `targz_trunc_mid50` | `FAIL` | `ARCHIVE_FATAL` (`e=-1`) | `ARCHIVE_FATAL` (`e=-1`) | **`REJECT_TAR`** (`tar=ARCHIVE_FATAL`) |
| `targz_trailing_garbage` (`0xDEADBEEF`) | `FAIL` | **`ARCHIVE_EOF` (`e=0`, MISSED!)** | **`ARCHIVE_EOF` (`e=0`, MISSED!)** | **`REJECT_ZLIB`** (`zlib=-3 incorrect header check`, `m=1`) |
| `targz_concat_2members` | `VALID` | `ARCHIVE_EOF` (`e=0`) | `ARCHIVE_EOF` (`e=0`) | **`PASS`** (`m=2`) |

**Architectural Conclusion:** In `test`, `verify`, and strict extraction modes on gzip-wrapped streams (`.tar.gz`, `.tgz`, `.gz`), ARCX MUST NOT treat `libarchive` `ARCHIVE_EOF` alone as filter integrity verification; outer `zlib(15+16)` tee + physical EOF drain MUST run cleanly in-stream.
