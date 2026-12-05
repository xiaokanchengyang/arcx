#!/usr/bin/env bash
set -euo pipefail

CC_BIN="${1:-gcc}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT_DIR="$(cd "$SCRIPT_DIR/../reports" && pwd)"
BUILD_DIR="$SCRIPT_DIR/build/$CC_BIN"

if [ "$CC_BIN" = "gcc" ]; then
    LOG_FILE="$REPORT_DIR/p0_06_cancellation.log"
else
    LOG_FILE="$REPORT_DIR/p0_06_cancellation_${CC_BIN}.log"
fi

mkdir -p "$REPORT_DIR" "$BUILD_DIR"

echo "=== Building P0-06 (CMake + Ninja + CC=$CC_BIN) ===" | tee "$LOG_FILE"
rm -rf "$BUILD_DIR"
CC="$CC_BIN" cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -G Ninja 2>&1 | tee -a "$LOG_FILE"
cmake --build "$BUILD_DIR" 2>&1 | tee -a "$LOG_FILE"

echo "" | tee -a "$LOG_FILE"
"$BUILD_DIR/p0_06_cancellation" 2>&1 | tee -a "$LOG_FILE"
