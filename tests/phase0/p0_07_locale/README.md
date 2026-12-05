# P0-07 Locale, Pathname Encoding & Thread Safety Validation

## Scope
Validates `libarchive 3.8.11` pathname encoding behavior (`archive_entry_pathname`, `archive_entry_pathname_utf8`, `archive_entry_pathname_w`, `hdrcharset=UTF-8`/`BINARY`) across `"C"`, `"POSIX"`, `"C.utf8"`, `"en_US.UTF-8"`, and untouched initial `"C"` locale, plus 1000 concurrent multithreaded independent handle roundtrips under GCC, Clang, and Clang ThreadSanitizer (`-fsanitize=thread`) with an instrumented `libarchive.a`.

## Build & Run
```bash
./tests/phase0/p0_07_locale/run.sh gcc
./tests/phase0/p0_07_locale/run.sh clang
./tests/phase0/p0_07_locale/run.sh tsan
```

## Raw Logs
- `tests/phase0/reports/p0_07_locale.log` (GCC 16.2.1)
- `tests/phase0/reports/p0_07_locale_clang.log` (Clang 23.1.5)
- `tests/phase0/reports/p0_07_locale_tsan.log` (Clang 23.1.5 TSan + instrumented `libarchive 3.8.11`)
