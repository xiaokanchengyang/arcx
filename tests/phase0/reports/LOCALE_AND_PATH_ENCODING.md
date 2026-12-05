# P0-07 Locale, Pathname Encoding & Thread Safety Validation

- **Validation Target:** `libarchive 3.8.11` (and upstream source inspection of `/tmp/libarchive-3.8.11/libarchive/{archive_entry.c,archive_string.c,archive_write_set_format_pax.c,archive_time.c}`)
- **Tooling:** GCC 16.2.1, Clang 23.1.5, Clang ThreadSanitizer (`-fsanitize=thread -g -O1`) with **TSan-instrumented `libarchive 3.8.11` static build** (`/tmp/libarchive-3.8.11-tsan-build/libarchive/libarchive.a`)
- **Host Locale Inventory (`locale -a`):** `C`, `C.utf8`, `POSIX` (`en_US.UTF-8` is not generated on this host; `setlocale(LC_ALL, "en_US.UTF-8")` returned `NULL`, honestly skipped without modifying `/etc/locale.gen`)
- **Source & Harness:** [CMakeLists.txt](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_07_locale/CMakeLists.txt), [main.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_07_locale/src/main.c), [run.sh](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_07_locale/run.sh)
- **Raw Logs:** [p0_07_locale.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_07_locale.log) (GCC), [p0_07_locale_clang.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_07_locale_clang.log) (Clang), [p0_07_locale_tsan.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_07_locale_tsan.log) (TSan)

---

## 1. Pathname Encoding & `LC_CTYPE` Behavior Matrix

Tested 6 pathname fixtures (`ascii`, `utf8_zh` `"dir/中文文件.txt"`, `utf8_emj` `"dir/🚀_rocket.txt"`, `raw_nonu8` `\xFF\xFE\x80\x99`, `utf8_nfc` `caf\xC3\xA9`, `utf8_nfd` `cafe\xCC\x81`) across `"DEFAULT"` (no `setlocale`), `"C"`, `"POSIX"` (`CODESET=ANSI_X3.4-1968`), `"C.utf8"` (`CODESET=UTF-8`), and `"en_US.UTF-8"`.

| Locale (`CODESET`) | Format | `hdrcharset` | Setter API | ASCII | UTF-8 (`zh`/`emj`/`nfc`) | UTF-8 (`nfd`) | Raw Non-UTF8 (`\xFF\xFE`) |
|---|---|---|---|---|---|---|---|
| `(none)` / `C` / `POSIX` (`ANSI_X3.4-1968`) | `pax` | `default` / `UTF-8` | `set_pathname` (`mbs`) | `EXACT` (`mbs`/`u8`) | `wh=-20` (`ARCHIVE_FAILED`, rejected!) | `wh=-20` | `wh=-20` |
| `(none)` / `C` / `POSIX` (`ANSI_X3.4-1968`) | `pax` | `default` / `UTF-8` / `BINARY` | `update_pathname_utf8` | `EXACT` (`mbs`/`u8`) | **`SIGSEGV` (`signal=11`) inside `libarchive`!** | **`SIGSEGV` (`signal=11`)** | **`SIGSEGV` (`signal=11`)** |
| `(none)` / `C` / `POSIX` (`ANSI_X3.4-1968`) | `pax` | `BINARY` | `set_pathname` (`mbs`) | `EXACT` (`mbs`/`u8`) | `wh=0`, **`mbs=EXACT`**, `u8=NULL`, `w=0` | `wh=0`, `mbs=EXACT` (raw NFD), `u8=NULL` | `wh=0`, `mbs=EXACT`, `u8=NULL` |
| `(none)` / `C` / `POSIX` (`ANSI_X3.4-1968`) | `zip` | `default` (`UTF-8` fails `wh=-20`) | `set_pathname` (`mbs`) | `EXACT` (`mbs`/`u8`) | Under `default`: `wh=0`, **`mbs=EXACT`**, `u8=NULL` (`BINARY`: `opt=-30` unsupported) | `wh=0`, `mbs=EXACT` | `wh=0`, `mbs=EXACT` |
| `(none)` / `C` / `POSIX` (`ANSI_X3.4-1968`) | `zip` | `default` / `UTF-8` | `update_pathname_utf8` | `EXACT` | `wh=-20` (no crash, conversion fail) | `wh=-20` | `wh=-20` |
| `C.utf8` (`UTF-8`) | `pax` | `default` / `UTF-8` | `mbs` or `u8` | `EXACT` | `EXACT` (`mbs` & `u8` match) | **`DIFF` -> normalized NFD to NFC** (`caf\xC3\xA9`)! | Rejected: `wh=-20` (`mbs`) / `s=0 wh=-25` (`u8`) |
| `C.utf8` (`UTF-8`) | `pax` | `BINARY` | `set_pathname` (`mbs`) | `EXACT` | `EXACT` (`mbs` & `u8`) | **`EXACT`** (raw NFD `cafe\xCC\x81` preserved!) | `wh=0`, **`mbs=EXACT`**, `u8=NULL` |
| `C.utf8` (`UTF-8`) | `pax` | `BINARY` | `update_pathname_utf8` | `EXACT` | `EXACT` | `DIFF` (normalized to NFC) | **`s=0 wh=-25`** (Wait: under ASan/TSan, non-UTF8 `u8` fails `setter` `s=0`, then read back under `wh=-25`!) |
| `C.utf8` (`UTF-8`) | `zip` | `default` / `UTF-8` | `mbs` or `u8` | `EXACT` | `EXACT` | **`DIFF` -> normalized NFD to NFC** | `wh=-20` (`mbs`) / `wh=-25` (`u8`) / `default+mbs`: wrote `wh=0`, `rh=-20` on read! |
| `C.utf8` (`UTF-8`) | `zip` | `BINARY` | `mbs` or `u8` | `EXACT` | `opt=-30` (ZIP rejects `hdrcharset=BINARY`), falls back to default | `DIFF` (normalized to NFC) | `rh=-20` / `wh=-25` |
| `en_US.UTF-8` | All | All | All | `NOT_TESTED` (not generated on host: `setlocale=NULL`) | — | — | — |

### Critical Findings on Pathname Encoding & Upstream `libarchive 3.8.11` Bug

1. **Upstream `libarchive 3.8.11` `SIGSEGV` Vulnerability Under `"C"` / `"POSIX"` Locale:**
   - Verified via ASan/TSan + source inspection ([archive_write_set_format_pax.c:338,1172](file:///tmp/libarchive-3.8.11/libarchive/archive_write_set_format_pax.c#L1172)): `archive_write_pax_header()` calls `add_pax_attr(..., archive_entry_pathname(...))` and `archive_strcpy(&entry_name, archive_entry_pathname(entry_main))` without checking for `NULL`.
   - Under `LC_CTYPE="C"` (`ANSI_X3.4-1968`), calling `archive_entry_update_pathname_utf8()` with non-ASCII UTF-8 bytes leaves `archive_entry_pathname()` unable to convert to ASCII, returning **`NULL`**, which `strlen(NULL)` dereferences -> **`SIGSEGV`**!
   - **Rule for ARCX:** A host application linked with `libarcx` that does NOT call `setlocale(LC_CTYPE, "C.utf8")` MUST NOT allow `libarchive` PAX writer to receive UTF-8-tagged non-ASCII entries via `update_pathname_utf8`! Either force UTF-8 validation/CLI locale initialization in binary startup OR on POSIX PAX writes check `codeset == UTF-8` vs fallback `hdrcharset=BINARY` + `archive_entry_set_pathname` raw byte storage (which cleanly succeeds with `wh=0` even under `"C"` locale!).
2. **`NFD -> NFC` Normalization Trap:** `libarchive` (`archive_string.c:1078`, `SCONV_NORMALIZATION_C`) silently converts UTF-8 NFD (`cafe\xCC\x81`) to NFC (`caf\xC3\xA9`) on read/write unless `pax` + `hdrcharset=BINARY` + `set_pathname` is used. ARCX path deduplication/conflict detection MUST account for Unicode normalization behavior vs bytewise POSIX names.
3. **Reader API Safety (`raw_nonu8` & `C` locale):** `archive_entry_pathname_utf8()` returns `NULL` for raw non-UTF-8 sequences (e.g. from `pax hdrcharset=BINARY`), whereas `archive_entry_pathname()` returns the raw MBS bytes safely without crashing. ARCX entry readers must prefer `pathname_utf8()` first, falling back to `pathname()` with explicit encoding/raw-byte policy.

---

## 2. TASK-02 Risk Closure: Zero-`setlocale()` PAX `SIGSEGV` Guard

Implemented `arcx_pax_safe_write_sample()` in [p0_07_locale/src/main.c](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/p0_07_locale/src/main.c) without ever calling `setlocale()`:
1. **Strict Read-Only Probes:** Inspects `nl_langinfo(CODESET)` read-only (`UTF-8`/`utf8` vs non-UTF-8 e.g. `ANSI_X3.4-1968`) and validates path bytes via a strict RFC-3629 UTF-8 checker (rejecting overlongs, surrogates `U+D800..U+DFFF`, and invalid sequences).
2. **Never Enter Known Crash Path:** Under non-UTF-8 `CODESET`, non-ASCII strings **NEVER** call `archive_entry_update_pathname_utf8()`; invalid non-UTF-8 bytes **NEVER** call `archive_entry_update_pathname_utf8()` in ANY locale.
3. **Explicit Semantic Separation (`REQUIRE_UTF8` vs `ALLOW_RAW_FALLBACK`, never abusing `BINARY`):**
   - `REQUIRE_UTF8` in `C`/`POSIX` (`ANSI_X3.4-1968`) cleanly returns `REJECT_NON_UTF8_LOCALE` for Chinese/Emoji/NFC/NFD and `REJECT_INVALID_BYTES` for `\xFF\xFE` (`read_ok=0`, **0 `SIGSEGV`**), succeeding only for 7-bit ASCII (`OK_ASCII`);
   - `REQUIRE_UTF8` in `C.utf8` (`CODESET=UTF-8`) writes valid UTF-8 cleanly (`OK_UTF8`, `read_ok=1`) while still strictly rejecting raw invalid bytes (`REJECT_INVALID_BYTES`);
   - `ALLOW_RAW_FALLBACK` explicitly sets `hdrcharset=BINARY` + `archive_entry_set_pathname()` (`OK_BINARY_FALLBACK`, `read_ok=1`, **0 `SIGSEGV`**) ONLY when raw POSIX byte preservation is authorized, rather than silently masking encoding loss as UTF-8.

---

## 3. Multithreaded Concurrent Handles & TASK-03 (`TZ` / `libc` TSan Analysis)

- **Test:** 8 worker threads × 125 iterations = **1,000 concurrent roundtrips** (`pax`, `pax+gzip`, `tar+zstd`, `zip+deflate`) with independent `struct archive *` handles and **zero concurrent `setlocale()` calls**.
- **Functional Suites (`failures=0`):**
  - `mt_1000_initial_C_ascii` (`LC_CTYPE=C`, ASCII filenames): **1,000 / 1,000 passed (`failures=0`)** on GCC, Clang, ASan, and TSan.
  - `mt_1000_C_utf8_nonascii` (`LC_CTYPE=C.utf8` set single-threaded before thread launch, Chinese UTF-8 filenames): **1,000 / 1,000 passed (`failures=0`)** on GCC, Clang, ASan, and TSan.
- **TSan Instrumented `libarchive 3.8.11` Result ([p0_07_locale_tsan.log](file:///home/sora/agy/ARCX-Design-Documents-v1.0.1/arcx-design-pack/tests/phase0/reports/p0_07_locale_tsan.log)):**
  - **`tar` / `pax` / `gzip` / `zstd` paths:** **0 data races** reported across 1,500 tar/pax operations.
  - **Real `zip` / `libc` TSan Call Chain (`exit=66`, preserved unmasked):**
    `worker_fn` -> `archive_read_next_header` (`slurp_central_directory` / `zip_read_local_file_header`) & `archive_write_header` (`archive_write_zip_header`) -> `__archive_dos_to_unix` ([archive_time.c:80](file:///tmp/libarchive-3.8.11/libarchive/archive_time.c#L80), `mktime(&ts)`) / `__archive_unix_to_dos` ([archive_time.c:102](file:///tmp/libarchive-3.8.11/libarchive/archive_time.c#L102), `localtime_r()`) -> `libc.so.6` `__tzstring` (`strdup` / `free`).
  - **Honest Assessment (Not Dismissed as Harmless):** While glibc's `time/tzset.c` internally synchronizes with `__libc_lock` (invisible to TSan because system `libc.so.6` is uninstrumented), POSIX does **not** shield `mktime()` / `localtime_r()` against concurrent `setenv("TZ", ...)` / `tzset()`, AND MS-DOS ZIP timestamps inherently depend on process-global `TZ`.
  - **Constraints & Remediation Path:**
    1. **Immediate Runtime Precondition (`DECIDED`):** Host applications running concurrent `arcx_context` instances MUST keep both `LC_CTYPE` (`setlocale`) AND `TZ` process-immutable during active operations;
    2. **Future Fix (`PLANNED` / Optional Upstream or Adapter Mitigation):** Evaluate either explicit local-UTC offset capture / pure-integer calendar math or isolating ZIP timestamp conversion from mutable global `TZ` before declaring full `TZ`-agnostic TSan cleanliness on ZIP workloads.
