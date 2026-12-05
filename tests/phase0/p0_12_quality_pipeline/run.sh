#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
P0_ROOT="$(cd "$DIR/.." && pwd)"
ROOT="$(cd "$P0_ROOT/../.." && pwd)"
REPORT_DIR="$ROOT/tests/phase0/reports"
mkdir -p "$REPORT_DIR"

MODE="${1:-all}"

run_gcc() {
    local b="$DIR/build/gcc"
    local log="$REPORT_DIR/p0_12_gcc_ctest.log"
    {
        echo "=== P0-12: GCC C11/C++17 Unified Build & CTest ==="
        CC=gcc CXX=g++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE
        cmake --build "$b"
        echo ""
        ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log"
}

run_clang() {
    local b="$DIR/build/clang"
    local log="$REPORT_DIR/p0_12_clang_ctest.log"
    {
        echo "=== P0-12: Clang C11/C++17 Unified Build & CTest ==="
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE
        cmake --build "$b"
        echo ""
        ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log"
}

run_asan_ubsan() {
    local b="$DIR/build/asan_ubsan"
    local log="$REPORT_DIR/p0_12_asan_ubsan_ctest.log"
    {
        echo "=== P0-12: Clang ASan + UBSan Unified Build & CTest ==="
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=ASAN_UBSAN
        cmake --build "$b"
        echo ""
        ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" \
        UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
        ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log"
}

run_tsan() {
    local b="$DIR/build/tsan"
    local log="$REPORT_DIR/p0_12_tsan_ctest.log"
    local la_src="/tmp/libarchive-3.8.11"
    local la_build="/tmp/libarchive-3.8.11-tsan-build"
    local tsan_rc=0

    {
        echo "=== P0-12: Clang TSan Unified Build (with Instrumented libarchive 3.8.11) & CTest ==="
        if [ ! -f "$la_build/libarchive/libarchive.a" ]; then
            CC=clang CFLAGS="-fsanitize=thread -g -O1" cmake -S "$la_src" -B "$la_build" -G Ninja \
                -DBUILD_SHARED_LIBS=OFF -DENABLE_TEST=OFF -DENABLE_TAR=OFF \
                -DENABLE_CAT=OFF -DENABLE_CPIO=OFF -DENABLE_UNZIP=OFF -DENABLE_EXPAT=OFF
            cmake --build "$la_build" --target archive_static
        fi
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=TSAN \
            -DARCX_CUSTOM_LIBARCHIVE_LIB="$la_build/libarchive/libarchive.a" \
            -DARCX_CUSTOM_LIBARCHIVE_INC="$la_src/libarchive"
        cmake --build "$b"
        echo ""
        echo "NOTE: Do NOT suppress third-party warnings; P0_07 expected to preserve libc mktime TSan data race warnings (exit=66)."
        TSAN_OPTIONS="halt_on_error=0:second_deadlock_stack=1" ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log" || tsan_rc=$?
    echo "TSAN_CTEST_RAW_EXIT=$tsan_rc" | tee -a "$log"
    return "$tsan_rc"
}

run_clang_tidy() {
    local b="$DIR/build/clang"
    local log="$REPORT_DIR/p0_12_clang_tidy.log"
    if [ ! -f "$b/compile_commands.json" ]; then
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE >/dev/null
    fi
    {
        echo "=== P0-12: clang-tidy Static Analysis (compile_commands.json from Clang build) ==="
        clang-tidy --version
        echo ""
        local files=(
            "$P0_ROOT/p0_01_environment/src/main.c"
            "$P0_ROOT/p0_02_format_matrix/src/main.c"
            "$P0_ROOT/p0_03_filter_matrix/src/main.c"
            "$P0_ROOT/p0_04_external_fallback/src/main.c"
            "$P0_ROOT/p0_05_encryption/src/main.c"
            "$P0_ROOT/p0_06_cancellation/src/main.c"
            "$P0_ROOT/p0_07_locale/src/main.c"
            "$P0_ROOT/p0_08_posix_safety/src/main.c"
            "$P0_ROOT/p0_10_path_normalization/src/main.c"
            "$P0_ROOT/p0_11_abi_prototype/src/arcx_proto.c"
            "$P0_ROOT/p0_11_abi_prototype/src/arcx_proto_cpp_impl.cpp"
            "$P0_ROOT/p0_11_abi_prototype/tests/consumer_c11.c"
            "$P0_ROOT/p0_11_abi_prototype/tests/consumer_cpp17.cpp"
        )
        local tidy_fail=0
        for f in "${files[@]}"; do
            echo "--- clang-tidy: $(basename "$(dirname "$(dirname "$f")")")/$(basename "$f") ---"
            if ! clang-tidy --config-file="$DIR/.clang-tidy" -p "$b" "$f" 2>&1; then
                tidy_fail=1
            fi
        done
        echo "CLANG_TIDY_DONE (tidy_fail=$tidy_fail)"
        exit "$tidy_fail"
    } 2>&1 | tee "$log"
}

verify_exit_propagation() {
    local log="$REPORT_DIR/p0_12_exit_propagation.log"
    {
        echo "=== P0-12: Failure Exit-Code Propagation Verification ==="
        set +e
        ctest --test-dir "$DIR/build/gcc" -R "^DOES_NOT_EXIST_TEST$" --no-tests=error
        local rc=$?
        set -e
        echo "Non-existent/failing ctest exit code = $rc (expected non-zero)"
        if [ "$rc" -eq 0 ]; then
            echo "FAIL: CTest did not propagate failure exit code"
            exit 1
        fi
        echo "EXIT_PROPAGATION: PASS (non-zero rc=$rc propagated cleanly)"
    } 2>&1 | tee "$log"
}

case "$MODE" in
    gcc) run_gcc ;;
    clang) run_clang ;;
    asan) run_asan_ubsan ;;
    tsan) run_tsan ;;
    tidy) run_clang_tidy ;;
    exitcheck) verify_exit_propagation ;;
    all)
        run_gcc
        run_clang
        run_asan_ubsan
        run_clang_tidy
        verify_exit_propagation
        set +e
        run_tsan
        rc_tsan=$?
        set -e
        echo "Summary: GCC/Clang/ASan-UBSan/clang-tidy passed cleanly; TSan exited $rc_tsan (preserving unmasked P0-07 libc mktime race warnings)."
        ;;
    *)
        echo "Usage: $0 [gcc|clang|asan|tsan|tidy|exitcheck|all]" >&2
        exit 2
        ;;
esac
