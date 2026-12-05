# P0-10 Cross-Platform Path Normalization & Collision Validation

## Scope
Validates ARCX path separation (`raw_bytes`, `display_utf8`, `collision_key`), non-mutating pre-extraction collision detection across 4 filesystem policies (`STRICT_POSIX_BYTES`, `NTFS_WIN32`, `MACOS_APFS`, `CROSS_PLATFORM_STRICT`), Windows reserved device names, trailing space/dot rejection, separator ambiguity, NFC/NFD & Unicode case folding via `utf8proc 2.12.0` (MIT), and duplicate / file-vs-directory prefix collisions.

## Build & Run
```bash
./tests/phase0/p0_10_path_normalization/run.sh gcc
./tests/phase0/p0_10_path_normalization/run.sh clang
./tests/phase0/p0_10_path_normalization/run.sh asan
```

## Raw Logs
- `tests/phase0/reports/p0_10_path_normalization.log` (GCC 16.2.1)
- `tests/phase0/reports/p0_10_path_normalization_clang.log` (Clang 23.1.5)
- `tests/phase0/reports/p0_10_path_normalization_asan.log` (Clang ASan+UBSan)
