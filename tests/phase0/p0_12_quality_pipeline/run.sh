#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
P0_ROOT="$(cd "$DIR/.." && pwd)"
ROOT="$(cd "$P0_ROOT/../.." && pwd)"
REPORT_DIR="$ROOT/tests/phase0/reports"
PREPARE_SH="$DIR/prepare_libarchive.sh"
mkdir -p "$REPORT_DIR"

MODE="${1:-all}"

run_gcc() {
    local b="$DIR/build/gcc"
    local log="$REPORT_DIR/p0_12_gcc_ctest.log"
    local rc=0
    {
        echo "=== P0-12: GCC C11/C++17 Unified Build & CTest ==="
        gcc --version | head -n 1
        CC=gcc CXX=g++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE
        cmake --build "$b"
        echo ""
        ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log" || rc=$?
    echo "GCC_CTEST_EXIT=$rc" | tee -a "$log"
    return "$rc"
}

run_clang() {
    local b="$DIR/build/clang"
    local log="$REPORT_DIR/p0_12_clang_ctest.log"
    local rc=0
    {
        echo "=== P0-12: Clang C11/C++17 Unified Build & CTest ==="
        clang --version | head -n 1
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE
        cmake --build "$b"
        echo ""
        ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log" || rc=$?
    echo "CLANG_CTEST_EXIT=$rc" | tee -a "$log"
    return "$rc"
}

run_asan_ubsan() {
    local b="$DIR/build/asan_ubsan"
    local log="$REPORT_DIR/p0_12_asan_ubsan_ctest.log"
    local rc=0
    {
        echo "=== P0-12: Clang ASan + UBSan Unified Build & CTest ==="
        clang --version | head -n 1
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=ASAN_UBSAN
        cmake --build "$b"
        echo ""
        ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" \
        UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
        ctest --test-dir "$b" --output-on-failure
    } 2>&1 | tee "$log" || rc=$?
    echo "ASAN_UBSAN_CTEST_EXIT=$rc" | tee -a "$log"
    return "$rc"
}

run_tsan() {
    local b="$DIR/build/tsan"
    local log="$REPORT_DIR/p0_12_tsan_ctest.log"
    local tp_root="$DIR/build/third_party"
    local la_build="$tp_root/libarchive-3.8.11-tsan-build"
    local la_stamp="$la_build/.arcx_libarchive_sha256"
    local expected_sha="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"
    local tsan_rc=0

    {
        echo "=== P0-12: Clang TSan Unified Build (SHA-256 Verified libarchive 3.8.11) & CTest ==="
        local prep_out
        prep_out="$(bash "$PREPARE_SH" "$tp_root")"
        echo "$prep_out"
        local la_src
        la_src="$(echo "$prep_out" | sed -n 's/^LIBARCHIVE_SRC_DIR=//p')"

        if [ ! -f "$la_build/libarchive/libarchive.a" ] || [ ! -f "$la_stamp" ] || [ "$(cat "$la_stamp")" != "$expected_sha" ]; then
            rm -rf "$la_build"
            CC=clang CFLAGS="-fsanitize=thread -g -O1" cmake -S "$la_src" -B "$la_build" -G Ninja \
                -DBUILD_SHARED_LIBS=OFF -DENABLE_TEST=OFF -DENABLE_TAR=OFF \
                -DENABLE_CAT=OFF -DENABLE_CPIO=OFF -DENABLE_UNZIP=OFF -DENABLE_EXPAT=OFF
            cmake --build "$la_build" --target archive_static
            printf '%s\n' "$expected_sha" > "$la_stamp"
        fi
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=TSAN \
            -DARCX_CUSTOM_LIBARCHIVE_LIB="$la_build/libarchive/libarchive.a" \
            -DARCX_CUSTOM_LIBARCHIVE_INC="$la_src/libarchive"
        cmake --build "$b"
        echo ""
        echo "NOTE: Do NOT suppress third-party warnings; P0_07 preserves unmasked libc mktime TSan data race warnings (exit=66)."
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
    local rc=0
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
        local tidy_tool_err=0
        for f in "${files[@]}"; do
            echo "--- clang-tidy: $(basename "$(dirname "$(dirname "$f")")")/$(basename "$f") ---"
            if ! clang-tidy --config-file="$DIR/.clang-tidy" -p "$b" "$f" 2>&1; then
                tidy_tool_err=1
            fi
        done
        echo "CLANG_TIDY_RAW_TOOL_EXIT=$tidy_tool_err"
    } 2>&1 | tee "$log"

    # Classify all findings without hiding them
    local total_warn annex_k_warn actionable_warn
    total_warn="$(grep -cE 'warning: .* \[[a-zA-Z0-9,._-]+\]$' "$log" || true)"
    annex_k_warn="$(grep -cE '\[clang-analyzer-security\.insecureAPI\.DeprecatedOrUnsafeBufferHandling\]$' "$log" || true)"
    actionable_warn=$((total_warn - annex_k_warn))

    {
        echo ""
        echo "=== P0-12: clang-tidy Diagnostic Classification ==="
        echo "TOTAL_WARNINGS=$total_warn"
        echo "LINUX_GLIBC_NO_ANNEX_K_ADVISORY=$annex_k_warn"
        echo "ACTIONABLE_NON_ANNEX_K_WARNINGS=$actionable_warn"
        echo "--- Count by rule ---"
        grep -oE '\[[a-zA-Z0-9,._-]+\]$' "$log" | sort | uniq -c | sort -rn || true
    } | tee -a "$log"

    if [ "$actionable_warn" -ne 0 ]; then
        echo "FAIL: $actionable_warn actionable clang-tidy warnings remain!" | tee -a "$log"
        rc=1
    fi
    echo "CLANG_TIDY_GATE_EXIT=$rc" | tee -a "$log"
    return "$rc"
}

verify_exit_propagation() {
    local log="$REPORT_DIR/p0_12_exit_propagation.log"
    local b="$DIR/build/gcc"
    if [ ! -f "$b/CTestTestfile.cmake" ]; then
        CC=gcc CXX=g++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE >/dev/null
    fi
    {
        echo "=== P0-12: Failure Exit-Code Propagation Verification ==="
        set +e
        ctest --test-dir "$b" -R "^DOES_NOT_EXIST_TEST$" --no-tests=error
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
        local_sum="$REPORT_DIR/p0_12_pipeline_summary.log"
        set +e
        run_gcc;       rc_gcc=$?
        run_clang;     rc_clang=$?
        run_asan_ubsan; rc_asan=$?
        run_clang_tidy; rc_tidy=$?
        verify_exit_propagation; rc_exit=$?
        run_tsan;      rc_tsan=$?
        set -e
        {
            echo "=== P0-12 Pipeline Execution Summary ==="
            echo "GCC_CTEST_EXIT=$rc_gcc"
            echo "CLANG_CTEST_EXIT=$rc_clang"
            echo "ASAN_UBSAN_CTEST_EXIT=$rc_asan"
            echo "CLANG_TIDY_GATE_EXIT=$rc_tidy"
            echo "EXIT_PROPAGATION_CHECK_EXIT=$rc_exit"
            echo "TSAN_CTEST_RAW_EXIT=$rc_tsan (expected 8 due to unmasked P0-07 libc mktime race)"
        } | tee "$local_sum"
        if [ "$rc_gcc" -ne 0 ] || [ "$rc_clang" -ne 0 ] || [ "$rc_asan" -ne 0 ] || [ "$rc_tidy" -ne 0 ] || [ "$rc_exit" -ne 0 ]; then
            exit 1
        fi
        ;;
    *)
        echo "Usage: $0 [gcc|clang|asan|tsan|tidy|exitcheck|all]" >&2
        exit 2
        ;;
esac
