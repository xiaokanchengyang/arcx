#!/usr/bin/env bash
set -euo pipefail

CC_BIN="${1:-gcc}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT_DIR="$(cd "$SCRIPT_DIR/../reports" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build/$CC_BIN"

if [ "$CC_BIN" = "gcc" ]; then
    LOG_FILE="$REPORT_DIR/p0_03_filter_matrix.log"
else
    LOG_FILE="$REPORT_DIR/p0_03_filter_matrix_${CC_BIN}.log"
fi

mkdir -p "$REPORT_DIR" "$BUILD_DIR"

echo "=== Building P0-03 (CMake + Ninja + CC=$CC_BIN) ===" | tee "$LOG_FILE"
rm -rf "$BUILD_DIR"
CC="$CC_BIN" cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -G Ninja 2>&1 | tee -a "$LOG_FILE"
cmake --build "$BUILD_DIR" 2>&1 | tee -a "$LOG_FILE"

echo "" | tee -a "$LOG_FILE"
"$BUILD_DIR/p0_03_filter_matrix" --options 2>&1 | tee -a "$LOG_FILE"

echo "=== Isolated Multi-Thread Benchmarks (32 MiB payload, separate process per run for isolated ru_maxrss) ===" | tee -a "$LOG_FILE"
for spec in \
    "zstd 1 6" "zstd 2 6" "zstd 4 6" \
    "xz 1 3"   "xz 2 3"   "xz 4 3" \
    "gzip none 6" \
    "bzip2 none 6" \
    "lz4 none 1"
do
    read -r flt th lvl <<<"$spec"
    "$BUILD_DIR/p0_03_filter_matrix" --bench "$flt" "$th" "$lvl" 2>&1 | tee -a "$LOG_FILE" || true
done
