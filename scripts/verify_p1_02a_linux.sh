#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPORT_DIR="$ROOT/tests/phase1/p1_02a_reports"
WORK_ROOT="$ROOT/build_p1_02a_verify"
mkdir -p "$REPORT_DIR"
rm -rf "$WORK_ROOT"
trap 'rm -rf "$WORK_ROOT"' EXIT

EXPECTED_SYMS=$'arcx_abi_is_frozen\narcx_context_check_checkpoint\narcx_context_create\narcx_context_destroy\narcx_context_get_limits\narcx_context_is_cancelled\narcx_context_monotonic_now_ns\narcx_context_options_init\narcx_context_request_cancel\narcx_context_reset_cancel\narcx_error_attach_cause\narcx_error_category_name\narcx_error_create\narcx_error_free\narcx_error_get_category\narcx_error_get_cause\narcx_error_get_code\narcx_error_get_detail\narcx_error_get_message\narcx_error_get_os_code\narcx_error_get_os_domain\narcx_error_get_source\narcx_error_get_stage\narcx_get_version_info\narcx_global_init\narcx_os_error_domain_name\narcx_resource_limits_init\narcx_result_status_name\narcx_version_numbers\narcx_version_string'

run_toolchain_lane() {
    local name="$1"
    local cc="$2"
    local cxx="$3"
    local log="$REPORT_DIR/p1_02a_linux_${name}.log"
    local bdir="$WORK_ROOT/build_${name}"
    local inst="$WORK_ROOT/install_${name}"
    local sdir1="$WORK_ROOT/smoke_${name}_default"
    local sdir2="$WORK_ROOT/smoke_${name}_prefer_static"
    local pdir="$WORK_ROOT/pkgcfg_${name}"

    {
        echo "=== P1-02A Linux Build, Audit & Consumer Verification ($name) ==="
        "$cc" --version | head -n 1
        cmake --version | head -n 1
        echo "ninja: $(ninja --version)"
        echo ""

        echo "--- 1. Configure & Build (strict C11 + SHARED + STATIC + CLI + Tests) ---"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT" -B "$bdir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_BUILD_SHARED=ON \
            -DARCX_BUILD_STATIC=ON \
            -DARCX_BUILD_CLI=ON \
            -DARCX_BUILD_TESTS=ON \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$bdir" --verbose

        echo ""
        echo "--- 2. Output Filenames Check ---"
        ls -la "$bdir"/libarcx.so* "$bdir"/libarcx.a "$bdir"/arcx

        echo ""
        echo "--- 3. CTest (P1-01A + P1-02A Error/Context/Cancel/CrossThread) ---"
        ctest --test-dir "$bdir" --output-on-failure

        echo ""
        echo "--- 4. ELF Dynamic Export Audit (30 exact symbols, no internal leaks) ---"
        local actual_syms
        for so in "$bdir/libarcx.so" "$bdir/libtest_export_visibility.so"; do
            echo "=== Auditing $so ==="
            nm -D --defined-only "$so"
            if nm -D --defined-only "$so" | grep -qE 'arcx_internal_build_marker|arcx_plat_'; then
                echo "ERROR: hidden internal symbol leaked into $so!"
                exit 1
            fi
            actual_syms="$(nm -D --defined-only "$so" | awk '$2=="T" {sub(/@@.*/, "", $3); print $3}' | sort)"
            diff -u <(printf '%s\n' "$EXPECTED_SYMS") <(printf '%s\n' "$actual_syms")
        done
        echo "EXPORTED_ARCX_SYMBOL_COUNT=30"
        echo "ELF_EXPORT_AUDIT=PASS"

        echo ""
        echo "--- 5. cmake --install ---"
        cmake --install "$bdir" --prefix "$inst"

        local pc_file pc_dir libdir
        pc_file="$(find "$inst" -name "arcx.pc" | head -n 1)"
        pc_dir="$(dirname "$pc_file")"
        libdir="$(dirname "$pc_dir")"

        echo ""
        echo "--- 6. Standalone find_package Consumer (Default + Shared + Static) ---"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT/tests/consumer_smoke" -B "$sdir1" -G Ninja \
            -DCMAKE_PREFIX_PATH="$inst"
        cmake --build "$sdir1"
        "$sdir1/smoke_c11_default"
        "$sdir1/smoke_cpp17_default"
        "$sdir1/smoke_c11_shared"
        "$sdir1/smoke_cpp17_shared"
        "$sdir1/smoke_c11_static"
        "$sdir1/smoke_cpp17_static"

        echo ""
        echo "--- 7. Standalone find_package Consumer (-DARCX_USE_STATIC_LIBS=ON -> arcx::libarcx) ---"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT/tests/consumer_smoke" -B "$sdir2" -G Ninja \
            -DCMAKE_PREFIX_PATH="$inst" \
            -DARCX_USE_STATIC_LIBS=ON
        cmake --build "$sdir2"
        "$sdir2/smoke_c11_default"
        "$sdir2/smoke_cpp17_default"

        echo ""
        echo "--- 8. pkg-config Consumer Verification (Shared + Static in SHARED+STATIC prefix) ---"
        mkdir -p "$pdir"
        cat "$pc_file"
        PKG_CONFIG_PATH="$pc_dir" pkg-config --modversion arcx
        local pc_cflags pc_libs pc_static_cflags pc_static_libs pc_static_extra
        pc_cflags="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --cflags arcx)"
        pc_libs="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --libs arcx)"
        pc_static_cflags="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --static --cflags arcx)"
        pc_static_libs="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --static --libs arcx)"
        echo "pkg-config --cflags --libs arcx         => $pc_cflags $pc_libs"
        echo "pkg-config --static --cflags --libs arcx => $pc_static_cflags $pc_static_libs"
        if printf '%s\n' "$pc_libs" | grep -q -- '-lpthread'; then
            echo "ERROR: shared pkg-config --libs should not emit Libs.private (-lpthread)"
            exit 1
        fi
        if ! printf '%s\n' "$pc_static_libs" | grep -q -- '-lpthread'; then
            echo "ERROR: pkg-config --static --libs missing -lpthread in SHARED+STATIC build!"
            exit 1
        fi

        # Shared C11 consumer via pkg-config
        # shellcheck disable=SC2086
        "$cc" -std=c11 -Wall -Wextra -Werror "$ROOT/tests/consumer_smoke/consumer_c11.c" \
            $pc_cflags $pc_libs -Wl,-rpath,"$libdir" -o "$pdir/pc_c11_shared"
        "$pdir/pc_c11_shared"

        # Static C11 consumer via pkg-config --static (forces libarcx.a while honoring Libs.private)
        pc_static_extra="$(printf '%s\n' "$pc_static_libs" | sed 's/-larcx//g')"
        # shellcheck disable=SC2086
        "$cc" -std=c11 -Wall -Wextra -Werror -DARCX_STATIC "$ROOT/tests/consumer_smoke/consumer_c11.c" \
            $pc_static_cflags -L"$libdir" -Wl,-Bstatic -larcx -Wl,-Bdynamic $pc_static_extra -o "$pdir/pc_c11_static"
        if ldd "$pdir/pc_c11_static" | grep -q 'libarcx\.so'; then
            echo "ERROR: static pkg-config consumer unexpectedly linked libarcx.so dynamically!"
            exit 1
        fi
        "$pdir/pc_c11_static"
        echo "PKG_CONFIG_STATIC_CONSUMER=PASS"

        echo ""
        echo "LANE_${name^^}_STATUS=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_toggle_checks() {
    local log="$REPORT_DIR/p1_02a_linux_toggles.log"
    local b_shared="$WORK_ROOT/build_shared_only"
    local i_shared="$WORK_ROOT/install_shared_only"
    local s_shared="$WORK_ROOT/smoke_shared_only"
    local b_static="$WORK_ROOT/build_static_only"
    local i_static="$WORK_ROOT/install_static_only"
    local s_static="$WORK_ROOT/smoke_static_only"

    {
        echo "=== P1-02A Toggle Matrix Verification (SHARED-only & STATIC-only) ==="
        echo "--- A. ARCX_BUILD_SHARED=ON ARCX_BUILD_STATIC=OFF ---"
        CC=gcc CXX=g++ cmake -S "$ROOT" -B "$b_shared" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_BUILD_SHARED=ON \
            -DARCX_BUILD_STATIC=OFF \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$b_shared"
        ctest --test-dir "$b_shared" --output-on-failure
        cmake --install "$b_shared" --prefix "$i_shared"
        CC=gcc CXX=g++ cmake -S "$ROOT/tests/consumer_smoke" -B "$s_shared" -G Ninja \
            -DCMAKE_PREFIX_PATH="$i_shared"
        cmake --build "$s_shared"
        "$s_shared/smoke_c11_default"
        "$s_shared/smoke_cpp17_default"

        echo ""
        echo "--- B. ARCX_BUILD_SHARED=OFF ARCX_BUILD_STATIC=ON ---"
        CC=gcc CXX=g++ cmake -S "$ROOT" -B "$b_static" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_BUILD_SHARED=OFF \
            -DARCX_BUILD_STATIC=ON \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$b_static"
        ctest --test-dir "$b_static" --output-on-failure
        cmake --install "$b_static" --prefix "$i_static"
        local pc_dir
        pc_dir="$(dirname "$(find "$i_static" -name "arcx.pc" | head -n 1)")"
        echo "Static arcx.pc contents:"
        cat "$pc_dir/arcx.pc"
        local st_pc_cflags st_pc_libs
        st_pc_cflags="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --static --cflags arcx)"
        st_pc_libs="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --static --libs arcx)"
        echo "Static pkg-config --static --cflags --libs arcx => $st_pc_cflags $st_pc_libs"
        if ! printf '%s\n' "$st_pc_libs" | grep -q -- '-lpthread'; then
            echo "ERROR: STATIC-only pkg-config --static --libs missing -lpthread!"
            exit 1
        fi
        mkdir -p "$WORK_ROOT/pkgcfg_static_only"
        # shellcheck disable=SC2086
        gcc -std=c11 -Wall -Wextra -Werror "$ROOT/tests/consumer_smoke/consumer_c11.c" \
            $st_pc_cflags $st_pc_libs -o "$WORK_ROOT/pkgcfg_static_only/pc_c11_static_only"
        "$WORK_ROOT/pkgcfg_static_only/pc_c11_static_only"
        CC=gcc CXX=g++ cmake -S "$ROOT/tests/consumer_smoke" -B "$s_static" -G Ninja \
            -DCMAKE_PREFIX_PATH="$i_static"
        cmake --build "$s_static"
        "$s_static/smoke_c11_default"
        "$s_static/smoke_cpp17_default"
        echo "TOGGLE_CHECKS=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_asan_ubsan() {
    local log="$REPORT_DIR/p1_02a_linux_asan_ubsan.log"
    local bdir="$WORK_ROOT/build_clang_asan"
    {
        echo "=== P1-02A ASan + UBSan Verification (ARCX_SANITIZER=ASAN_UBSAN) ==="
        CC=clang CXX=clang++ cmake -S "$ROOT" -B "$bdir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug \
            -DARCX_SANITIZER=ASAN_UBSAN \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$bdir"
        ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" \
        UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
        ctest --test-dir "$bdir" --output-on-failure
        echo "ASAN_UBSAN_CHECK=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_tsan() {
    local log="$REPORT_DIR/p1_02a_linux_tsan.log"
    local bdir="$WORK_ROOT/build_clang_tsan"
    {
        echo "=== P1-02A ThreadSanitizer Cross-Thread Cancel Verification (ZERO SUPPRESSIONS) ==="
        CC=clang CXX=clang++ cmake -S "$ROOT" -B "$bdir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug \
            -DARCX_SANITIZER=TSAN \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$bdir"
        TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1" \
        ctest --test-dir "$bdir" --output-on-failure -V
        echo "TSAN_CHECK=PASS (zero suppressions)"
    } >"$log" 2>&1
    cat "$log"
}

run_boundary_audit() {
    local log="$REPORT_DIR/p1_02a_boundary_audit.log"
    {
        echo "=== P1-02A Scope & Dependency Boundary Audit ==="
        echo "1. Checking include/arcx/ for forbidden platform/libarchive/internal headers or path types:"
        if grep -rnE 'archive\.h|windows\.h|pthread\.h|stdatomic\.h|utf8proc\.h|FILE\s*\*|HANDLE|arcx_path|collision_key|arcx_backend' "$ROOT/include/"; then
            echo "ERROR: Forbidden header/type found in include/"
            exit 1
        fi
        echo "include/arcx/ clean (0 violations)."

        echo "2. Checking src/ for forbidden P1-02B/P1-03+ business code:"
        if grep -rnE 'utf8proc|archive_write_disk|archive_read_disk|archive_read_new|archive_write_new|format_all|filter_all|arcx_path_normalize|collision_key|backend_manager|yyjson|cJSON' "$ROOT/src/"; then
            echo "ERROR: Forbidden out-of-scope symbol/dependency found in src/"
            exit 1
        fi
        echo "src/ clean (0 violations)."

        echo "3. Checking ARCX_API_FROZEN == 0:"
        grep -nE 'ARCX_API_FROZEN[[:space:]]+0' "$ROOT/include/arcx/version.h"
        echo "BOUNDARY_AUDIT=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_toolchain_lane gcc gcc g++
run_toolchain_lane clang clang clang++
run_toggle_checks
run_asan_ubsan
run_tsan
run_boundary_audit
