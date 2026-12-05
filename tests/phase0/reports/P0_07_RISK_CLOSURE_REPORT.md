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

### Option A: Accept Bounded Third-Party Risk + Process Startup Pre-Condition (`Immutable LC_CTYPE/TZ` + Optional `tzset()` Warm-Up, `TO_VALIDATE`)
- **Mechanism:**
  1. Treat `libarchive 3.8.11` as unmodified system/upstream codec dependency (`ADR-0003`).
  2. Mandate process-wide immutability of `LC_CTYPE` and `TZ` while any `libarcx` call runs (host MUST NOT call `setenv("TZ", ...)` / `unsetenv("TZ")` / `setlocale()` concurrently).
  3. **In `0.1` Core Skeleton (`DECIDED` scope restriction):** Do NOT claim or support multi-context concurrent ZIP header execution; `0.1` supports only serialized / single-context ZIP execution (plus `call_once` `tzset()` initialization), while non-ZIP formats (`tar`/`pax`) remain free of `libc` TZ cache contention.
- **Critical Fact (`tzset()` Warm-Up Does NOT Guarantee Full Elimination):** Calling `tzset()` once during library bootstrap prepares initial TZ state, **but does NOT prove elimination of all uninstrumented glibc `libc.so.6` `__tzstring` / `mktime()` TSan diagnostics under concurrent multi-thread stress** (untested in Phase 0 -> **`TO_VALIDATE`**, never marked `PASS` or `DECIDED`).
- **Pros:** Zero upstream fork/patch of `libarchive`; keeps Linux distro dynamic packaging clean (`ADR-0003`); preserves standard PKWARE local-wall-clock MS-DOS timestamp interpretation.
- **Cons / Residual Risk:**
  - `0.1` cannot claim concurrent multi-context ZIP header parallelism;
  - Host mutations of `TZ` or `LC_CTYPE` outside `libarcx` remain strictly forbidden (`RESOURCE_AND_CONCURRENCY.md`).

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

## 3. Recommended Decision, `0.1` vs `0.2+` Boundary & Verification Plan

### Contract Across `0.1` and `0.2+` (Zero Premature `PASS`/`DECIDED` Claims)
1. **Do NOT alter `libarchive 3.8.11`** or mask TSan logs in Phase 0.
2. **Host Process Hard Invariant (`DECIDED`):** Host applications MUST NOT modify `TZ` or `LC_CTYPE` concurrently while any `libarcx` call runs (`RESOURCE_AND_CONCURRENCY.md`).
3. **`0.1 Core Skeleton` Concurrency Scope (`DECIDED` restriction):**
   - `0.1` does **NOT** implement multi-context concurrent archive read/write or ZIP Header parallelism (`0.1` targets skeleton lifecycle, `doctor`/`backends`/`formats`, capability probes, and single-context smoke checks; concurrent multi-context ZIP header processing is explicitly **`NOT SUPPORTED` in `0.1`**).
   - Calling `tzset()` at bootstrap (`call_once`) is **explicitly NOT treated as eliminating all `libc` TSan races** (`TO_VALIDATE` only).
4. **`0.2+` Upgrade Gate to Unlock Concurrent Multi-Context ZIP (`TO_VALIDATE` / `PLANNED`):**
   - **Implementation Ownership & Scope (`PLANNED`):** If `0.2+` enables concurrent multi-context ZIP execution, `Backend Manager` (`src/libarcx/backend/` singleton adapter state) owns a dedicated `arcx_zip_tz_mutex` implemented over `platform/` mutex primitives (`pthread_mutex_t` on POSIX, `SRWLOCK` on Windows), guarding **strictly** ZIP `archive_read_next_header()` and `archive_write_header()` transitions in `Archive Reader` / `Archive Writer` (never held across `archive_read_data_block()` / `archive_write_data()` payload I/O or non-ZIP formats like `tar`/`pax`).
   - **Mandatory Verification Gate (`TO_VALIDATE`):** Concurrent multi-context ZIP MUST NOT be unlocked or labeled safe until **both** follow-up experiments below are implemented and pass under Clang TSan + instrumented `libarchive 3.8.11` with **`0` TSan warnings and exit code `0` (zero suppressions)**:
     - **Control (Existing Evidence Preserved):** `P0-07` un-serialized concurrent ZIP under TSan -> preserves exact `__tzstring` races (`p0_07_locale_tsan.log`, exit `66`).
     - **Experiment 1 (`tzset()` Warm-Up Probe — `TO_VALIDATE`):** Call `tzset()` once before `pthread_create()` in a dedicated `0.2` test target and record exact TSan output/exit code.
     - **Experiment 2 (`arcx_zip_tz_mutex` Isolation — `TO_VALIDATE`):** Guard ZIP `next_header`/`write_header` under TSan across `8` concurrent threads × `1,000` ZIP roundtrips and require clean `exit=0` with zero suppressions.
