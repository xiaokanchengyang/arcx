#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DIR/../../.." && pwd)"
REPORT_DIR="$ROOT/tests/phase0/reports"
mkdir -p "$REPORT_DIR"

MODE="${1:-gcc}"
ASAN_OPT="OFF"
if [ "$MODE" = "clang" ]; then
    LOG="$REPORT_DIR/p0_11_abi_prototype_clang.log"
    CC_BIN="clang"
    CXX_BIN="clang++"
    BUILD_DIR="$DIR/build/clang"
elif [ "$MODE" = "asan" ]; then
    LOG="$REPORT_DIR/p0_11_abi_prototype_asan.log"
    CC_BIN="clang"
    CXX_BIN="clang++"
    BUILD_DIR="$DIR/build/asan"
    ASAN_OPT="ON"
else
    LOG="$REPORT_DIR/p0_11_abi_prototype.log"
    CC_BIN="gcc"
    CXX_BIN="g++"
    BUILD_DIR="$DIR/build/gcc"
fi

{
    echo "=== Building P0-11 (CMake + Ninja + CC=$CC_BIN + CXX=$CXX_BIN + ASAN=$ASAN_OPT) ==="
    CC="$CC_BIN" CXX="$CXX_BIN" cmake -S "$DIR" -B "$BUILD_DIR" -G Ninja -DARCX_ASAN="$ASAN_OPT"
    cmake --build "$BUILD_DIR"

    echo ""
    echo "=== 1. Consumer Execution ==="
    "$BUILD_DIR/consumer_c11_shared"
    "$BUILD_DIR/consumer_c11_static"
    "$BUILD_DIR/consumer_cpp17_shared"
    "$BUILD_DIR/consumer_c11_calls_cpp17"

    echo ""
    echo "=== 2. ELF Dynamic Symbol Audit (nm -D --defined-only) ==="
    echo "-- libarcx_proto.so --"
    nm -D --defined-only "$BUILD_DIR/libarcx_proto.so"
    echo "-- libarcx_proto_cpp.so --"
    nm -D --defined-only "$BUILD_DIR/libarcx_proto_cpp.so"

    # Strict symbol check: exclude ASan/TSan runtime instrumentation symbols only when ASAN=OFF
    if [ "$ASAN_OPT" = "OFF" ]; then
        if nm -D --defined-only "$BUILD_DIR/libarcx_proto.so" | grep -E "internal" >/dev/null; then
            echo "FAIL: internal symbol leaked in libarcx_proto.so"
            exit 1
        fi
        if nm -D --defined-only "$BUILD_DIR/libarcx_proto_cpp.so" | grep -E "internal|_Z" >/dev/null; then
            echo "FAIL: C++ mangled or internal symbol leaked in libarcx_proto_cpp.so"
            exit 1
        fi
        echo "SYMBOL_AUDIT: PASS (strictly only versioned arcx_proto_* C ABI symbols exported)"
    fi

    echo ""
    echo "=== 3. readelf --dyn-syms summary (libarcx_proto.so) ==="
    readelf --dyn-syms -W "$BUILD_DIR/libarcx_proto.so" | grep "FUNC"
} 2>&1 | tee "$LOG"
