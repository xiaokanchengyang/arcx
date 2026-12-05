#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
P0_ROOT="$(cd "$DIR/.." && pwd)"
ROOT="$(cd "$P0_ROOT/../.." && pwd)"
REPORT_DIR="${ARCX_REPORT_DIR:-$ROOT/tests/phase0/reports}"
PREPARE_SH="$DIR/prepare_libarchive.sh"
mkdir -p "$REPORT_DIR"

MODE="${1:-all}"

run_gcc() {
    local b="${ARCX_GCC_BUILD_DIR:-$DIR/build/gcc}"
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
    local b="${ARCX_CLANG_BUILD_DIR:-$DIR/build/clang}"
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
    local b="${ARCX_ASAN_BUILD_DIR:-$DIR/build/asan_ubsan}"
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
    local b="${ARCX_TSAN_BUILD_DIR:-$DIR/build/tsan}"
    local log="$REPORT_DIR/p0_12_tsan_ctest.log"
    local tp_root="$DIR/build/third_party"
    local la_build="$tp_root/libarchive-3.8.11-tsan-build"
    local la_stamp="$la_build/.arcx_libarchive_sha256"
    local expected_sha="a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2"
    local tsan_rc=0

    {
        echo "=== P0-12: Clang TSan Unified Build (SHA-256 Verified libarchive 3.8.11) & CTest ==="
        clang --version | head -n 1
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
    local tidy_bin="${ARCX_CLANG_TIDY_BIN:-clang-tidy}"
    local tidy_cfg="${ARCX_CLANG_TIDY_CFG:-$DIR/.clang-tidy}"
    local b="${ARCX_CLANG_BUILD_DIR:-$DIR/build/clang}"
    local log="${ARCX_TIDY_LOG:-$REPORT_DIR/p0_12_clang_tidy.log}"

    local tidy_tool_err=0
    local cfg_rc=0
    local gate_rc=0

    {
        echo "=== P0-12: clang-tidy Static Analysis (Tool Execution + Diagnostic Classification) ==="
        if ! command -v "$tidy_bin" >/dev/null 2>&1; then
            echo "ERROR: clang-tidy binary not found: $tidy_bin"
            tidy_tool_err=127
        else
            "$tidy_bin" --version
            echo ""
            if [ ! -f "$tidy_cfg" ]; then
                echo "ERROR: clang-tidy config file not found: $tidy_cfg"
                tidy_tool_err=2
            else
                cfg_rc=0
                "$tidy_bin" --config-file="$tidy_cfg" --dump-config >/dev/null 2>&1 || cfg_rc=$?
                if [ "$cfg_rc" -ne 0 ]; then
                    echo "ERROR: invalid clang-tidy config file '$tidy_cfg' (rc=$cfg_rc)"
                    "$tidy_bin" --config-file="$tidy_cfg" --dump-config 2>&1 || true
                    tidy_tool_err="$cfg_rc"
                fi
            fi

            if [ "$tidy_tool_err" -eq 0 ] && [ ! -f "$b/compile_commands.json" ]; then
                local cmake_rc=0
                CC=clang CXX=clang++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE 2>&1 || cmake_rc=$?
                if [ "$cmake_rc" -ne 0 ]; then
                    echo "ERROR: cmake configure for compile_commands.json failed (rc=$cmake_rc)"
                    tidy_tool_err="$cmake_rc"
                fi
            fi

            if [ "$tidy_tool_err" -eq 0 ]; then
                local files=()
                if [ -n "${ARCX_TIDY_FILES:-}" ]; then
                    # Test/fault-injection override (space separated list)
                    read -r -a files <<< "$ARCX_TIDY_FILES"
                else
                    files=(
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
                fi
                for f in "${files[@]}"; do
                    echo "--- clang-tidy: $(basename "$(dirname "$(dirname "$f")")")/$(basename "$f") ---"
                    local f_rc=0
                    "$tidy_bin" --config-file="$tidy_cfg" -p "$b" "$f" 2>&1 || f_rc=$?
                    if [ "$f_rc" -ne 0 ]; then
                        echo "ERROR: clang-tidy execution failed on '$f' (exit=$f_rc)"
                        if [ "$tidy_tool_err" -eq 0 ]; then
                            tidy_tool_err="$f_rc"
                        fi
                    fi
                done
            fi
        fi
    } >"$log" 2>&1
    cat "$log"

    # Classify all raw warnings WITHOUT filtering or modifying raw diagnostics
    local total_warn annex_k_warn actionable_warn
    total_warn="$(grep -cE 'warning: .* \[[a-zA-Z0-9,._-]+\]$' "$log" || true)"
    annex_k_warn="$(grep -cE '\[clang-analyzer-security\.insecureAPI\.DeprecatedOrUnsafeBufferHandling\]$' "$log" || true)"
    actionable_warn=$((total_warn - annex_k_warn))

    if [ "$tidy_tool_err" -ne 0 ] || [ "$actionable_warn" -ne 0 ]; then
        gate_rc=1
    fi

    {
        echo ""
        echo "=== P0-12: clang-tidy Tool Execution & Diagnostic Classification ==="
        echo "CLANG_TIDY_TOOL_EXEC_EXIT=$tidy_tool_err"
        echo "TOTAL_DIAGNOSTIC_WARNINGS=$total_warn"
        echo "LINUX_GLIBC_NO_ANNEX_K_ADVISORY=$annex_k_warn"
        echo "ACTIONABLE_NON_ANNEX_K_WARNINGS=$actionable_warn"
        echo "--- Count by rule ---"
        grep -oE '\[[a-zA-Z0-9,._-]+\]$' "$log" | sort | uniq -c | sort -rn || true
        if [ "$tidy_tool_err" -ne 0 ]; then
            echo "FAIL_REASON: TOOL_EXECUTION_FAILED (tidy_tool_err=$tidy_tool_err)"
        fi
        if [ "$actionable_warn" -ne 0 ]; then
            echo "FAIL_REASON: ACTIONABLE_DIAGNOSTICS_PRESENT (count=$actionable_warn)"
        fi
        echo "CLANG_TIDY_GATE_EXIT=$gate_rc"
    } | tee -a "$log"

    return "$gate_rc"
}

verify_exit_propagation() {
    local log="$REPORT_DIR/p0_12_exit_propagation.log"
    local b="${ARCX_GCC_BUILD_DIR:-$DIR/build/gcc}"
    if [ ! -f "$b/CTestTestfile.cmake" ]; then
        CC=gcc CXX=g++ cmake -S "$DIR" -B "$b" -G Ninja -DARCX_QA_SANITIZER=NONE >/dev/null
    fi
    {
        echo "=== P0-12: Failure Exit-Code Propagation Verification ==="
        local rc=0
        ctest --test-dir "$b" -R "^DOES_NOT_EXIST_TEST$" --no-tests=error || rc=$?
        echo "Non-existent/failing ctest exit code = $rc (expected non-zero)"
        if [ "$rc" -eq 0 ]; then
            echo "FAIL: CTest did not propagate failure exit code"
            exit 1
        fi
        echo "EXIT_PROPAGATION: PASS (non-zero rc=$rc propagated cleanly)"
    } 2>&1 | tee "$log"
}

# Classify overall pipeline state cleanly into 3 states:
#   ALL_GREEN                -> exit 0  (5 base gates == 0 AND TSan == 0)
#   PARTIAL_KNOWN_TSAN_RISK  -> exit 20 (5 base gates == 0 AND TSan failed strictly on P0_07 libc race only)
#   FAIL                     -> exit 1  (any base gate != 0 OR unexpected TSan failure)
evaluate_pipeline_status() {
    local rc_gcc="$1"
    local rc_clang="$2"
    local rc_asan="$3"
    local rc_tidy="$4"
    local rc_exit="$5"
    local rc_tsan="$6"
    local tsan_log="$7"
    local sum_log="$8"

    local base_status="PASS"
    local known_risk_status="NONE"
    local overall_status="FAIL"
    local final_rc=1

    if [ "$rc_gcc" -ne 0 ] || [ "$rc_clang" -ne 0 ] || [ "$rc_asan" -ne 0 ] || [ "$rc_tidy" -ne 0 ] || [ "$rc_exit" -ne 0 ]; then
        base_status="FAIL"
    fi

    if [ "$base_status" = "PASS" ] && [ "$rc_tsan" -eq 0 ]; then
        known_risk_status="NONE"
        overall_status="ALL_GREEN"
        final_rc=0
    elif [ "$base_status" = "PASS" ] && [ "$rc_tsan" -ne 0 ]; then
        # Verify strictly that ONLY #10 - P0_07_LocaleGuardAndThreads failed under TSan
        # and the remaining 15/16 CTest suites passed, with known archive_time.c / libc race recorded.
        local failed_block_cnt only_p07_failed has_archive_time_race
        failed_block_cnt="$(grep -cE '^[[:space:]]+[0-9]+ - ' "$tsan_log" 2>/dev/null || true)"
        only_p07_failed="$(grep -cE '^[[:space:]]+10 - P0_07_LocaleGuardAndThreads \(Failed\)$' "$tsan_log" 2>/dev/null || true)"
        has_archive_time_race="$(grep -c 'archive_time\.c' "$tsan_log" 2>/dev/null || true)"
        if grep -q '94% tests passed, 1 tests failed out of 16' "$tsan_log" 2>/dev/null && \
           [ "$failed_block_cnt" -eq 1 ] && [ "$only_p07_failed" -eq 1 ] && [ "$has_archive_time_race" -gt 0 ]; then
            known_risk_status="PRESENT_UNMASKED_P0_07_LIBC_TSAN_RACE"
            overall_status="PARTIAL_KNOWN_TSAN_RISK"
            final_rc=20
        else
            known_risk_status="UNEXPECTED_TSAN_FAILURE"
            overall_status="FAIL"
            final_rc=1
        fi
    else
        if [ "$rc_tsan" -ne 0 ]; then
            known_risk_status="TSAN_NONZERO_WITH_BASE_FAILURE"
        fi
        overall_status="FAIL"
        final_rc=1
    fi

    {
        echo "=== P0-12 Pipeline Execution Summary ==="
        echo "GCC_CTEST_EXIT=$rc_gcc"
        echo "CLANG_CTEST_EXIT=$rc_clang"
        echo "ASAN_UBSAN_CTEST_EXIT=$rc_asan"
        echo "CLANG_TIDY_GATE_EXIT=$rc_tidy"
        echo "EXIT_PROPAGATION_CHECK_EXIT=$rc_exit"
        echo "TSAN_CTEST_RAW_EXIT=$rc_tsan"
        echo "BASE_GATES_STATUS=$base_status"
        echo "KNOWN_RISK_STATUS=$known_risk_status"
        echo "OVERALL_PIPELINE_STATUS=$overall_status"
        echo "PIPELINE_EXIT_CODE=$final_rc"
        echo "STATUS_LEGEND: 0=ALL_GREEN | 20=PARTIAL_KNOWN_TSAN_RISK (base gates PASS, unmasked P0-07 libc race) | 1=FAIL"
    } | tee "$sum_log"

    return "$final_rc"
}

run_selftest() {
    local slog="$REPORT_DIR/p0_12_selftest.log"
    local tmp_dir
    tmp_dir="$(mktemp -d "${TMPDIR:-/tmp}/arcx_p012_selftest.XXXXXX")"
    trap 'rm -rf "$tmp_dir"' RETURN

    local build_clang="$DIR/build/clang"
    if [ ! -f "$build_clang/compile_commands.json" ]; then
        CC=clang CXX=clang++ cmake -S "$DIR" -B "$build_clang" -G Ninja -DARCX_QA_SANITIZER=NONE >/dev/null
    fi

    local fail_cnt=0
    {
        echo "=== P0-12 Automated Fault-Injection & Exit-Code Semantics Selftest ==="

        # Test 1: Missing clang-tidy binary must fail non-zero
        local rc1=0
        ARCX_CLANG_TIDY_BIN="/nonexistent/arcx_missing_clang_tidy" \
        ARCX_TIDY_LOG="$tmp_dir/t1.log" \
        ARCX_CLANG_BUILD_DIR="$build_clang" \
        run_clang_tidy >/dev/null 2>&1 || rc1=$?
        local exec1
        exec1="$(sed -n 's/^CLANG_TIDY_TOOL_EXEC_EXIT=//p' "$tmp_dir/t1.log" | tail -n 1)"
        echo "[SELFTEST 1] missing_clang_tidy_bin     | gate_rc=$rc1 tool_exec=$exec1 (expect !=0)"
        if [ "$rc1" -eq 0 ] || [ "${exec1:-0}" -eq 0 ]; then fail_cnt=$((fail_cnt + 1)); fi

        # Test 2: Invalid .clang-tidy config must fail non-zero
        printf "Checks: [invalid_unclosed_bracket\n" > "$tmp_dir/bad.clang-tidy"
        local rc2=0
        ARCX_CLANG_TIDY_CFG="$tmp_dir/bad.clang-tidy" \
        ARCX_TIDY_LOG="$tmp_dir/t2.log" \
        ARCX_CLANG_BUILD_DIR="$build_clang" \
        run_clang_tidy >/dev/null 2>&1 || rc2=$?
        local exec2
        exec2="$(sed -n 's/^CLANG_TIDY_TOOL_EXEC_EXIT=//p' "$tmp_dir/t2.log" | tail -n 1)"
        echo "[SELFTEST 2] invalid_clang_tidy_config  | gate_rc=$rc2 tool_exec=$exec2 (expect !=0)"
        if [ "$rc2" -eq 0 ] || [ "${exec2:-0}" -eq 0 ]; then fail_cnt=$((fail_cnt + 1)); fi

        # Test 3: Single-file execution failure with 0 diagnostics printed (catches v1.0.4 bug!)
        cat > "$tmp_dir/fake_clang_tidy.sh" <<'EOF'
#!/usr/bin/env bash
for a in "$@"; do
    case "$a" in
        --version) echo "fake-clang-tidy 1.0"; exit 0 ;;
        --dump-config) echo "Checks: '-*'"; exit 0 ;;
        *p0_02_format_matrix*) echo "Simulated tool crash without warning text" >&2; exit 2 ;;
    esac
done
exit 0
EOF
        chmod +x "$tmp_dir/fake_clang_tidy.sh"
        local rc3=0
        ARCX_CLANG_TIDY_BIN="$tmp_dir/fake_clang_tidy.sh" \
        ARCX_TIDY_LOG="$tmp_dir/t3.log" \
        ARCX_CLANG_BUILD_DIR="$build_clang" \
        ARCX_TIDY_FILES="$P0_ROOT/p0_01_environment/src/main.c $P0_ROOT/p0_02_format_matrix/src/main.c" \
        run_clang_tidy >/dev/null 2>&1 || rc3=$?
        local exec3 warn3
        exec3="$(sed -n 's/^CLANG_TIDY_TOOL_EXEC_EXIT=//p' "$tmp_dir/t3.log" | tail -n 1)"
        warn3="$(sed -n 's/^ACTIONABLE_NON_ANNEX_K_WARNINGS=//p' "$tmp_dir/t3.log" | tail -n 1)"
        echo "[SELFTEST 3] single_file_exec_failure   | gate_rc=$rc3 tool_exec=$exec3 actionable_warn=$warn3 (expect gate!=0, exec=2, warn=0)"
        if [ "$rc3" -eq 0 ] || [ "${exec3:-0}" -ne 2 ]; then fail_cnt=$((fail_cnt + 1)); fi

        # Test 4: evaluate_pipeline_status ALL_GREEN -> exit 0
        cat > "$tmp_dir/tsan_ok.log" <<'EOF'
100% tests passed, 0 tests failed out of 16
EOF
        local rc4=0
        evaluate_pipeline_status 0 0 0 0 0 0 "$tmp_dir/tsan_ok.log" "$tmp_dir/sum4.log" >/dev/null || rc4=$?
        local st4
        st4="$(sed -n 's/^OVERALL_PIPELINE_STATUS=//p' "$tmp_dir/sum4.log")"
        echo "[SELFTEST 4] status_all_green           | rc=$rc4 status=$st4 (expect rc=0, ALL_GREEN)"
        if [ "$rc4" -ne 0 ] || [ "$st4" != "ALL_GREEN" ]; then fail_cnt=$((fail_cnt + 1)); fi

        # Test 5: evaluate_pipeline_status PARTIAL_KNOWN_TSAN_RISK -> non-zero exit 20
        cat > "$tmp_dir/tsan_known.log" <<'EOF'
#2 __archive_dos_to_unix archive_time.c:80
94% tests passed, 1 tests failed out of 16
The following tests FAILED:
	 10 - P0_07_LocaleGuardAndThreads (Failed)
EOF
        local rc5=0
        evaluate_pipeline_status 0 0 0 0 0 8 "$tmp_dir/tsan_known.log" "$tmp_dir/sum5.log" >/dev/null || rc5=$?
        local st5
        st5="$(sed -n 's/^OVERALL_PIPELINE_STATUS=//p' "$tmp_dir/sum5.log")"
        echo "[SELFTEST 5] status_partial_known_risk  | rc=$rc5 status=$st5 (expect rc=20, PARTIAL_KNOWN_TSAN_RISK)"
        if [ "$rc5" -ne 20 ] || [ "$st5" != "PARTIAL_KNOWN_TSAN_RISK" ]; then fail_cnt=$((fail_cnt + 1)); fi

        # Test 6: evaluate_pipeline_status unexpected TSan failure (e.g. P0_08) -> exit 1
        cat > "$tmp_dir/tsan_bad.log" <<'EOF'
94% tests passed, 1 tests failed out of 16
The following tests FAILED:
	 11 - P0_08_PosixSafeExtraction (Failed)
EOF
        local rc6=0
        evaluate_pipeline_status 0 0 0 0 0 8 "$tmp_dir/tsan_bad.log" "$tmp_dir/sum6.log" >/dev/null || rc6=$?
        local st6
        st6="$(sed -n 's/^OVERALL_PIPELINE_STATUS=//p' "$tmp_dir/sum6.log")"
        echo "[SELFTEST 6] status_unexpected_tsan     | rc=$rc6 status=$st6 (expect rc=1, FAIL)"
        if [ "$rc6" -ne 1 ] || [ "$st6" != "FAIL" ]; then fail_cnt=$((fail_cnt + 1)); fi

        # Test 7: evaluate_pipeline_status clang-tidy gate failure -> exit 1
        local rc7=0
        evaluate_pipeline_status 0 0 0 1 0 0 "$tmp_dir/tsan_ok.log" "$tmp_dir/sum7.log" >/dev/null || rc7=$?
        local st7
        st7="$(sed -n 's/^OVERALL_PIPELINE_STATUS=//p' "$tmp_dir/sum7.log")"
        echo "[SELFTEST 7] status_tidy_gate_fail      | rc=$rc7 status=$st7 (expect rc=1, FAIL)"
        if [ "$rc7" -ne 1 ] || [ "$st7" != "FAIL" ]; then fail_cnt=$((fail_cnt + 1)); fi

        echo "SELFTEST_FAILURES=$fail_cnt"
        if [ "$fail_cnt" -ne 0 ]; then
            echo "P0_12_SELFTEST=FAIL"
        else
            echo "P0_12_SELFTEST=PASS (7/7 scenarios passed)"
        fi
    } >"$slog" 2>&1
    cat "$slog"
    [ "$fail_cnt" -eq 0 ]
}

case "$MODE" in
    gcc) run_gcc ;;
    clang) run_clang ;;
    asan) run_asan_ubsan ;;
    tsan) run_tsan ;;
    tidy) run_clang_tidy ;;
    exitcheck) verify_exit_propagation ;;
    selftest) run_selftest ;;
    base)
        rc_gcc=0;  run_gcc || rc_gcc=$?
        rc_clang=0; run_clang || rc_clang=$?
        rc_asan=0; run_asan_ubsan || rc_asan=$?
        rc_tidy=0; run_clang_tidy || rc_tidy=$?
        rc_exit=0; verify_exit_propagation || rc_exit=$?
        base_rc=0
        if [ "$rc_gcc" -ne 0 ] || [ "$rc_clang" -ne 0 ] || [ "$rc_asan" -ne 0 ] || [ "$rc_tidy" -ne 0 ] || [ "$rc_exit" -ne 0 ]; then
            base_rc=1
        fi
        {
            echo "=== P0-12 Base Gates Summary (TSan Not Executed Here) ==="
            echo "GCC_CTEST_EXIT=$rc_gcc"
            echo "CLANG_CTEST_EXIT=$rc_clang"
            echo "ASAN_UBSAN_CTEST_EXIT=$rc_asan"
            echo "CLANG_TIDY_GATE_EXIT=$rc_tidy"
            echo "EXIT_PROPAGATION_CHECK_EXIT=$rc_exit"
            echo "BASE_GATES_STATUS=$([ "$base_rc" -eq 0 ] && echo PASS || echo FAIL)"
            echo "PIPELINE_EXIT_CODE=$base_rc"
        } | tee "$REPORT_DIR/p0_12_base_summary.log"
        exit "$base_rc"
        ;;
    all)
        rc_gcc=0;  run_gcc || rc_gcc=$?
        rc_clang=0; run_clang || rc_clang=$?
        rc_asan=0; run_asan_ubsan || rc_asan=$?
        rc_tidy=0; run_clang_tidy || rc_tidy=$?
        rc_exit=0; verify_exit_propagation || rc_exit=$?
        rc_tsan=0; run_tsan || rc_tsan=$?
        evaluate_pipeline_status "$rc_gcc" "$rc_clang" "$rc_asan" "$rc_tidy" "$rc_exit" "$rc_tsan" \
            "$REPORT_DIR/p0_12_tsan_ctest.log" "$REPORT_DIR/p0_12_pipeline_summary.log"
        ;;
    *)
        echo "Usage: $0 [gcc|clang|asan|tsan|tidy|exitcheck|selftest|base|all]" >&2
        exit 2
        ;;
esac
