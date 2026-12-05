#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DIR/../../.." && pwd)"
REPORT_DIR="$ROOT/tests/phase0/reports"
mkdir -p "$REPORT_DIR"

MODE="${1:-gcc}"
ASAN_OPT="OFF"
if [ "$MODE" = "clang" ]; then
    LOG="$REPORT_DIR/p0_08_posix_safety_clang.log"
    CC_BIN="clang"
    BUILD_DIR="$DIR/build/clang"
elif [ "$MODE" = "asan" ]; then
    LOG="$REPORT_DIR/p0_08_posix_safety_asan.log"
    CC_BIN="clang"
    BUILD_DIR="$DIR/build/asan"
    ASAN_OPT="ON"
else
    LOG="$REPORT_DIR/p0_08_posix_safety.log"
    CC_BIN="gcc"
    BUILD_DIR="$DIR/build/gcc"
fi

{
    echo "=== Building P0-08 (CMake + Ninja + CC=$CC_BIN + ASAN=$ASAN_OPT) ==="
    CC="$CC_BIN" cmake -S "$DIR" -B "$BUILD_DIR" -G Ninja -DARCX_ASAN="$ASAN_OPT"
    cmake --build "$BUILD_DIR"
    echo ""
    "$BUILD_DIR/p0_08_posix_safety"
} 2>&1 | tee "$LOG"
