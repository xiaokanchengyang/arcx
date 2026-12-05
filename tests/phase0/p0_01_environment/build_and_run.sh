#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPORT_DIR="$(cd "$SCRIPT_DIR/../reports" && pwd)"
BUILD_ROOT="$SCRIPT_DIR/build"

mkdir -p "$REPORT_DIR" "$BUILD_ROOT"

for cc in gcc clang; do
    if ! command -v "$cc" >/dev/null 2>&1; then
        echo "[BLOCKED] compiler not found: $cc" | tee "$REPORT_DIR/p0_01_build_${cc}.log"
        exit 2
    fi
done

for tool in cmake ninja; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "[BLOCKED] build tool not found: $tool" | tee "$REPORT_DIR/p0_01_build_blocked.log"
        exit 2
    fi
done

for cc in gcc clang; do
    echo "=== Building P0-01 with CC=$cc (CMake + Ninja) ===" | tee "$REPORT_DIR/p0_01_build_${cc}.log"
    rm -rf "$BUILD_ROOT/$cc"
    CC="$cc" cmake -S "$SCRIPT_DIR" -B "$BUILD_ROOT/$cc" -G Ninja 2>&1 | tee -a "$REPORT_DIR/p0_01_build_${cc}.log"
    cmake --build "$BUILD_ROOT/$cc" 2>&1 | tee -a "$REPORT_DIR/p0_01_build_${cc}.log"
    echo "=== Running P0-01 ($cc) ===" | tee -a "$REPORT_DIR/p0_01_build_${cc}.log"
    "$BUILD_ROOT/$cc/p0_01_env_probe" 2>&1 | tee -a "$REPORT_DIR/p0_01_build_${cc}.log"
done
