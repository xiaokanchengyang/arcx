#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$DIR/../../.." && pwd)"
REPORT_DIR="$ROOT/tests/phase0/reports"
PREPARE_SH="$ROOT/tests/phase0/p0_12_quality_pipeline/prepare_libarchive.sh"
mkdir -p "$REPORT_DIR"

MODE="${1:-gcc}"

if [ "$MODE" = "tsan" ]; then
    LOG="$REPORT_DIR/p0_07_locale_tsan.log"
    BUILD_DIR="$DIR/build/tsan"
    TP_ROOT="$ROOT/tests/phase0/p0_12_quality_pipeline/build/third_party"
    LA_BUILD="$TP_ROOT/libarchive-3.8.11-tsan-build"
    LA_STAMP="$LA_BUILD/.arcx_libarchive_sha256"
    EXPECTED_SHA="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"

    tsan_rc=0
    {
        echo "=== Preparing Verified libarchive 3.8.11 Source (SHA-256 Checked) ==="
        PREP_OUT="$(bash "$PREPARE_SH" "$TP_ROOT")"
        echo "$PREP_OUT"
        LA_SRC="$(echo "$PREP_OUT" | sed -n 's/^LIBARCHIVE_SRC_DIR=//p')"

        echo "=== Building Instrumented libarchive 3.8.11 static lib (CC=clang -fsanitize=thread) ==="
        if [ ! -f "$LA_BUILD/libarchive/libarchive.a" ] || [ ! -f "$LA_STAMP" ] || [ "$(cat "$LA_STAMP")" != "$EXPECTED_SHA" ]; then
            rm -rf "$LA_BUILD"
            CC=clang CFLAGS="-fsanitize=thread -g -O1" cmake -S "$LA_SRC" -B "$LA_BUILD" -G Ninja \
                -DBUILD_SHARED_LIBS=OFF \
                -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CAT=OFF -DENABLE_CPIO=OFF -DENABLE_UNZIP=OFF \
                -DENABLE_EXPAT=OFF
            cmake --build "$LA_BUILD" --target archive_static
            printf '%s\n' "$EXPECTED_SHA" > "$LA_STAMP"
        else
            echo "(Using verified instrumented archive_static at $LA_BUILD/libarchive/libarchive.a)"
        fi
        echo "=== Building P0-07 (CMake + Ninja + CC=clang + TSan + instrumented libarchive.a) ==="
        CC=clang cmake -S "$DIR" -B "$BUILD_DIR" -G Ninja \
            -DARCX_TSAN=ON \
            -DARCX_CUSTOM_LIBARCHIVE_LIB="$LA_BUILD/libarchive/libarchive.a" \
            -DARCX_CUSTOM_LIBARCHIVE_INC="$LA_SRC/libarchive"
        cmake --build "$BUILD_DIR"
        echo ""
        set +e
        TSAN_OPTIONS="halt_on_error=0:second_deadlock_stack=1" "$BUILD_DIR/p0_07_locale"
        tsan_rc=$?
        set -e
        echo "P0_07_TSAN_RAW_EXIT=$tsan_rc"
        exit "$tsan_rc"
    } 2>&1 | tee "$LOG" || tsan_rc=$?
    exit "$tsan_rc"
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
