# P0-07 Risk Closure Report: ZIP Timestamp Conversion & `libc` TSan Data Race

- **Status:** `PARTIAL` (PAX `"C"` locale `SIGSEGV` guard closed cleanly; ZIP `libc` TSan warnings intentionally preserved verbatim without suppression)
- **Raw Evidence:** [`p0_07_locale.log`](p0_07_locale.log), [`p0_07_locale_clang.log`](p0_07_locale_clang.log), [`p0_07_locale_tsan.log`](p0_07_locale_tsan.log), [`LOCALE_AND_PATH_ENCODING.md`](LOCALE_AND_PATH_ENCODING.md)
- **Upstream Source Audited:** `libarchive 3.8.11` (`archive_time.c:61-131`, `archive_read_support_format_zip.c:1301,4397`, `archive_write_set_format_zip.c:1159`)

---

## 1. Exact Root Cause Analysis

During `P0-07` Section 3 (`8` worker threads × `125` concurrent independent `struct archive *` read/write roundtrips × `2` suites = `2,000` roundtrips, `failures=0`), Clang ThreadSanitizer (`p0_07_locale_tsan.log:1431-1540`) reported **3 data-race warnings** (`TSan` process exit code `66`, CTest exit code `8`):

1. **Observed Call Chain:**
   - ZIP Read: `slurp_central_directory()` (`archive_read_support_format_zip.c:4397`) and `zip_read_local_file_header()` (`archive_read_support_format_zip.c:1301`) invoke `__archive_dos_to_unix(uint32_t dos_time)` (`archive_time.c:63-82`).
   - Inside `__archive_dos_to_unix()`, line `80` calls POSIX **`mktime(&ts)`** with `ts.tm_isdst = -1`.
   - On write paths, `archive_write_set_format_zip.c:1159` invokes `__archive_unix_to_dos(int64_t unix_time)` (`archive_time.c:86-131`), which calls **`localtime_r(&ut, &tmbuf)`** at line `102`.
2. **Why Concurrent Independent Handles Still Triggered a Race:**
   - Even though ARCX created completely separate `struct archive *` instances per worker thread and performed **zero** `setlocale()` or `setenv("TZ", ...)` calls during thread execution, POSIX specifies that `mktime()` behaves *as if* it calls `tzset()`, while glibc (`libc.so.6`) maintains global timezone string/state (`tzname` / `__tzstring()` internal `strdup`/`free` cache).
   - Because `libc.so.6` itself is **uninstrumented by TSan**, TSan observed concurrent `strdup`/`free` heap writes at the shared glibc TZ cache pointer (`0x720400001020`) across threads `T1`–`T8` without synchronization visible to TSan (and in glibc lazy-initialization / `tzset_internal`, first concurrent `mktime()` entry without prior `tzset()` can lazily initialize/free cached TZ strings).
3. **Critical Contrast (`PAX`/`TAR` vs `ZIP`):**
   - `pax`/`tar` concurrent read/write under identical `8`-thread TSan stress triggered **0 data races**.
   - **No functional corruption occurred:** All `2,000` ZIP/PAX roundtrips completed with `failures=0`.

---

## 2. Three Architectural Options Evaluated

Per v1.0.4 constraints: **No unilateral replacement of `libarchive`'s internal time conversion behavior is permitted without explicit architectural approval, and raw TSan warnings MUST remain visible.**

### Option A: Accept Bounded Third-Party Risk + Process Startup Pre-Condition (`tzset()` Warm-Up & Immutable `LC_CTYPE`/`TZ`)
- **Mechanism:**
  1. Treat `libarchive 3.8.11` as unmodified system/upstream codec dependency (`ADR-0003`).
  2. In `arcx` initialization / documentation contract, mandate process-wide immutability of `LC_CTYPE` and `TZ` while any `libarcx` call runs.
  3. Require a one-time single-thread `tzset()` warm-up during process/library bootstrap (before spawning multi-threaded ZIP workers) so glibc initializes global TZ tables prior to concurrent `mktime()`/`localtime_r()`.
- **Pros:** Zero upstream fork/patch of `libarchive`; keeps Linux distro dynamic packaging clean (`ADR-0003`); preserves standard PKWARE local-wall-clock MS-DOS timestamp interpretation.
- **Cons / Residual Risk:**
  - Cannot protect against host applications outside `libarcx` calling `setenv("TZ", ...)` or mutating locale concurrently;
  - Under uninstrumented `libc.so.6` + TSan, any glibc internal read/write inside `mktime` if not pre-warmed (or internal glibc lock unknown to TSan on static/custom builds) can still trigger TSan diagnostics unless tested with explicit `tzset()` warm-up verification.

### Option B: Independent ZIP DOS Timestamp Conversion (Bypassing `mktime` / `localtime_r`)
- **Mechanism:** Replace `__archive_dos_to_unix()` / `__archive_unix_to_dos()` with pure re-entrant calendar arithmetic (`UTC` civil conversion or explicit fixed offset) without calling `libc` timezone APIs.
- **Pros:** 100% re-entrant and lock-free even if host code mutates `TZ` concurrently; eliminates all `mktime`/`localtime_r` `libc` dependencies.
- **Cons / Semantic & Packaging Blockers:**
  1. **PKWARE APPNOTE Timestamp Semantics:** Standard MS-DOS date/time fields in legacy ZIP headers encode **local wall-clock time without a timezone offset** (only Info-ZIP `0x5455` / NTFS `0x000a` extra fields store UTC). Pure UTC arithmetic silently shifts legacy ZIP timestamps by the user's UTC offset! Matching OS `zip`/`unzip`/`7z` wall-clock timestamps still requires reading host UTC offset (`tm_gmtoff`/Windows `GetTimeZoneInformation`) at a safe synchronization boundary.
  2. **Violates `ADR-0003` System Packaging:** Requires patching & vending a forked `libarchive`, because `__archive_dos_to_unix` is compiled inside `libarchive` and automatically invoked inside `archive_read_next_header()` / `archive_write_header()`.
- **Verdict:** **Not approved for `0.1`**; only consider via upstream `libarchive` contribution or post-`1.0` codec decoupling (`ADR-0011` scope).

### Option C: Isolate / Serialize ZIP Time-Sensitive Header Operations Inside ARCX
- **Mechanism:** Keep `libarchive 3.8.11` untouched, and inside ARCX's `libarchive` Codec Adapter guard ZIP `archive_read_next_header()` and `archive_write_header()` calls (plus one-time `tzset()` pre-warm) with an internal ARCX `arcx_zip_time_mutex` whenever multiple `arcx_context` threads process ZIP archives concurrently (leaving streaming `archive_read_data_block()` / `archive_write_data()` and all non-ZIP formats like `tar`/`pax`/`zstd`/`xz` completely uncontended and parallel!).
- **Pros:**
  - Zero fork of `libarchive 3.8.11` (compatible with system packages);
  - Zero timestamp semantic drift (preserves native local-time MS-DOS behavior);
  - Eliminates concurrent `mktime`/`localtime_r` calls across ARCX worker threads, resolving the intra-ARCX TSan data race cleanly without hiding warnings.
- **Cons:**
  - Minor header-parse serialization only when >1 thread simultaneously reads/writes ZIP headers (payload decompression/compression remains 100% lock-free parallel);
  - Still assumes host application outside `libarcx` does not mutate `TZ`/`LC_CTYPE` concurrently (`RESOURCE_AND_CONCURRENCY.md` invariant).

---

## 3. Recommended Decision & Verification Plan

### Recommendation: **Option A (Strict Pre-Condition) + Option C (ZIP Header `tz_mutex` Isolation in `0.2`/`0.3` Multi-Context Path)**
1. **Do NOT alter `libarchive 3.8.11`** or mask TSan logs in Phase 0.
2. **Document Hard Runtime Invariant:** `LC_CTYPE` and `TZ` MUST remain immutable across the process lifetime while `libarcx` executes (`RESOURCE_AND_CONCURRENCY.md`).
3. **Single-Threaded `0.1` + Guarded Multi-Thread `0.2`+:**
   - Single-context execution (`0.1` baseline) invokes `tzset()` once during library init (`call_once`) and runs ZIP/TAR/PAX safely.
   - Multi-context concurrent ZIP processing (`0.2`+) acquires internal `arcx_zip_tz_mutex` around ZIP header read/write transitions (never holding it across bulk `data_block` compression/decompression), eliminating concurrent `mktime`/`localtime_r` entry from ARCX threads.

### Follow-Up Verification Plan (for `0.2` Architecture Gate)
1. **Control (Existing Evidence Preserved):** `P0-07` un-serialized concurrent ZIP under TSan -> preserves exact 3 `__tzstring` races (`p0_07_locale_tsan.log`).
2. **Experiment 1 (`tzset()` Pre-Warm Only):** Call `tzset()` once before `pthread_create()` in a new `0.2` test target and verify under instrumented `libarchive` + TSan whether glibc still writes `__tzstring`.
3. **Experiment 2 (`arcx_zip_tz_mutex` Isolation):** Guard ZIP `next_header`/`write_header` under TSan with `8` concurrent threads × `1,000` ZIP roundtrips and verify `0` TSan warnings (`exit=0`) without suppressions.
