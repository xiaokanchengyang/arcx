#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DIR/../../.." && pwd)"
REPORT_DIR="$ROOT/tests/phase0/reports"
mkdir -p "$REPORT_DIR"

MODE="${1:-gcc}"

if [ "$MODE" = "tsan" ]; then
    LOG="$REPORT_DIR/p0_07_locale_tsan.log"
    BUILD_DIR="$DIR/build/tsan"
    LA_SRC="/tmp/libarchive-3.8.11"
    LA_BUILD="/tmp/libarchive-3.8.11-tsan-build"
    if [ ! -d "$LA_SRC" ]; then
        echo "ERROR: libarchive source not found at $LA_SRC" >&2
        exit 1
    fi
    {
        echo "=== Building Instrumented libarchive 3.8.11 static lib (CC=clang -fsanitize=thread) ==="
        if [ ! -f "$LA_BUILD/libarchive/libarchive.a" ]; then
            CC=clang CFLAGS="-fsanitize=thread -g -O1" cmake -S "$LA_SRC" -B "$LA_BUILD" -G Ninja \
                -DBUILD_SHARED_LIBS=OFF \
                -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CAT=OFF -DENABLE_CPIO=OFF -DENABLE_UNZIP=OFF \
                -DENABLE_EXPAT=OFF
            cmake --build "$LA_BUILD" --target archive_static
        else
            echo "(Using existing instrumented archive_static at $LA_BUILD/libarchive/libarchive.a)"
        fi
        echo "=== Building P0-07 (CMake + Ninja + CC=clang + TSan + instrumented libarchive.a) ==="
        CC=clang cmake -S "$DIR" -B "$BUILD_DIR" -G Ninja \
            -DARCX_TSAN=ON \
            -DARCX_CUSTOM_LIBARCHIVE_LIB="$LA_BUILD/libarchive/libarchive.a" \
            -DARCX_CUSTOM_LIBARCHIVE_INC="$LA_SRC/libarchive"
        cmake --build "$BUILD_DIR"
        echo ""
        TSAN_OPTIONS="halt_on_error=0:second_deadlock_stack=1" "$BUILD_DIR/p0_07_locale"
    } 2>&1 | tee "$LOG"
else
    if [ "$MODE" = "clang" ]; then
        LOG="$REPORT_DIR/p0_07_locale_clang.log"
        CC_BIN="clang"
        BUILD_DIR="$DIR/build/clang"
    else
        LOG="$REPORT_DIR/p0_07_locale.log"
        CC_BIN="gcc"
        BUILD_DIR="$DIR/build/gcc"
    fi
    {
        echo "=== Building P0-07 (CMake + Ninja + CC=$CC_BIN) ==="
        CC="$CC_BIN" cmake -S "$DIR" -B "$BUILD_DIR" -G Ninja
        cmake --build "$BUILD_DIR"
        echo ""
        "$BUILD_DIR/p0_07_locale"
    } 2>&1 | tee "$LOG"
fi
