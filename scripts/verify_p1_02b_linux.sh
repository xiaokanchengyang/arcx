#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPORT_DIR="$ROOT/tests/phase1/p1_02b_reports"
WORK_ROOT="$ROOT/build_p1_02b_verify"
mkdir -p "$REPORT_DIR"
rm -rf "$WORK_ROOT"
trap 'rm -rf "$WORK_ROOT"' EXIT

EXPECTED_SYMS=$'arcx_abi_is_frozen\narcx_context_check_checkpoint\narcx_context_create\narcx_context_destroy\narcx_context_get_limits\narcx_context_is_cancelled\narcx_context_monotonic_now_ns\narcx_context_options_init\narcx_context_request_cancel\narcx_context_reset_cancel\narcx_error_attach_cause\narcx_error_category_name\narcx_error_create\narcx_error_free\narcx_error_get_category\narcx_error_get_cause\narcx_error_get_code\narcx_error_get_detail\narcx_error_get_message\narcx_error_get_os_code\narcx_error_get_os_domain\narcx_error_get_source\narcx_error_get_stage\narcx_get_version_info\narcx_global_init\narcx_os_error_domain_name\narcx_resource_limits_init\narcx_result_status_name\narcx_version_numbers\narcx_version_string'

audit_elf() {
    local bdir="$1"
    local actual_syms
    for so in "$bdir/libarcx.so" "$bdir/libtest_export_visibility.so"; do
        echo "=== ELF Audit: $so ==="
        nm -D --defined-only "$so"
        if nm -D --defined-only "$so" | grep -qE 'arcx_internal_build_marker|arcx_plat_|utf8proc_|arcx_prepared_path|arcx_collision_|arcx_siphash'; then
            echo "ERROR: hidden internal/utf8proc symbol leaked into $so!"
            exit 1
        fi
        actual_syms="$(nm -D --defined-only "$so" | awk '$2=="T" {sub(/@@.*/, "", $3); print $3}' | sort)"
        diff -u <(printf '%s\n' "$EXPECTED_SYMS") <(printf '%s\n' "$actual_syms")
    done
    echo "ELF_EXPORT_AUDIT=PASS (30/30 exact symbols, 0 utf8proc leaks)"
}

verify_install_and_consumers() {
    local bdir="$1"
    local inst="$2"
    local cc="$3"
    local cxx="$4"
    local mode="$5"
    local tag="$6"
    local sdir1="$WORK_ROOT/smoke_${tag}_default"
    local sdir2="$WORK_ROOT/smoke_${tag}_static"
    local pdir="$WORK_ROOT/pkgcfg_${tag}"

    cmake --install "$bdir" --prefix "$inst"
    local pc_file pc_dir libdir
    pc_file="$(find "$inst" -name "arcx.pc" | head -n 1)"
    pc_dir="$(dirname "$pc_file")"
    libdir="$(dirname "$pc_dir")"

    CC="$cc" CXX="$cxx" cmake -S "$ROOT/tests/consumer_smoke" -B "$sdir1" -G Ninja -DCMAKE_PREFIX_PATH="$inst"
    cmake --build "$sdir1"
    "$sdir1/smoke_c11_default"
    "$sdir1/smoke_cpp17_default"
    "$sdir1/smoke_c11_shared"
    "$sdir1/smoke_cpp17_shared"
    "$sdir1/smoke_c11_static"
    "$sdir1/smoke_cpp17_static"

    CC="$cc" CXX="$cxx" cmake -S "$ROOT/tests/consumer_smoke" -B "$sdir2" -G Ninja -DCMAKE_PREFIX_PATH="$inst" -DARCX_USE_STATIC_LIBS=ON
    cmake --build "$sdir2"
    "$sdir2/smoke_c11_default"
    "$sdir2/smoke_cpp17_default"

    mkdir -p "$pdir"
    cat "$pc_file"
    local pc_cflags pc_libs pc_static_cflags pc_static_libs pc_static_extra
    pc_cflags="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --cflags arcx)"
    pc_libs="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --libs arcx)"
    pc_static_cflags="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --static --cflags arcx)"
    pc_static_libs="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --static --libs arcx)"
    echo "pkg-config --libs arcx => $pc_libs"
    echo "pkg-config --static --libs arcx => $pc_static_libs"

    if ! printf '%s\n' "$pc_static_libs" | grep -q -- '-lpthread'; then
        echo "ERROR: pkg-config --static missing -lpthread!"
        exit 1
    fi
    if [ "$mode" = "SYSTEM" ] && ! printf '%s\n' "$pc_static_libs" | grep -q -- '-lutf8proc'; then
        echo "ERROR: SYSTEM mode pkg-config --static missing -lutf8proc!"
        exit 1
    fi

    # shellcheck disable=SC2086
    "$cc" -std=c11 -Wall -Wextra -Werror "$ROOT/tests/consumer_smoke/consumer_c11.c" \
        $pc_cflags $pc_libs -Wl,-rpath,"$libdir" -o "$pdir/pc_c11_shared"
    "$pdir/pc_c11_shared"

    pc_static_extra="$(printf '%s\n' "$pc_static_libs" | sed 's/-larcx//g')"
    # shellcheck disable=SC2086
    "$cc" -std=c11 -Wall -Wextra -Werror -DARCX_STATIC "$ROOT/tests/consumer_smoke/consumer_c11.c" \
        $pc_static_cflags -L"$libdir" -Wl,-Bstatic -larcx -Wl,-Bdynamic $pc_static_extra -o "$pdir/pc_c11_static"
    "$pdir/pc_c11_static"
}

run_lane() {
    local name="$1"
    local cc="$2"
    local cxx="$3"
    local mode="$4"
    local log="$REPORT_DIR/p1_02b_linux_${name}_${mode,,}.log"
    local bdir="$WORK_ROOT/build_${name}_${mode}"
    local inst="$WORK_ROOT/install_${name}_${mode}"

    {
        echo "=== P1-02B Linux Verification ($name / mode=$mode) ==="
        "$cc" --version | head -n 1
        cmake --version | head -n 1
        echo "ninja: $(ninja --version)"

        CC="$cc" CXX="$cxx" cmake -S "$ROOT" -B "$bdir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_DEPENDENCY_MODE="$mode" \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
            -DARCX_BUILD_SHARED=ON \
            -DARCX_BUILD_STATIC=ON \
            -DARCX_BUILD_CLI=ON \
            -DARCX_BUILD_TESTS=ON \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$bdir"
        ctest --test-dir "$bdir" --output-on-failure
        audit_elf "$bdir"
        verify_install_and_consumers "$bdir" "$inst" "$cc" "$cxx" "$mode" "${name}_${mode}"
        echo "LANE_${name^^}_${mode}=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_sanitizers_and_negative() {
    local log="$REPORT_DIR/p1_02b_linux_sanitizers_neg.log"
    local basan="$WORK_ROOT/build_asan"
    local btsan="$WORK_ROOT/build_tsan"
    local old_inc="$WORK_ROOT/fake_old_utf8proc_inc"
    {
        echo "=== P1-02B Linux Sanitizers & Negative Dependency Checks ==="
        CC=clang CXX=clang++ cmake -S "$ROOT" -B "$basan" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug \
            -DARCX_DEPENDENCY_MODE=PORTABLE \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
            -DARCX_SANITIZER=ASAN_UBSAN \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$basan"
        ASAN_OPTIONS="detect_leaks=1:halt_on_error=1" \
        UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
        ctest --test-dir "$basan" --output-on-failure

        CC=clang CXX=clang++ cmake -S "$ROOT" -B "$btsan" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug \
            -DARCX_DEPENDENCY_MODE=PORTABLE \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
            -DARCX_SANITIZER=TSAN \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$btsan"
        TSAN_OPTIONS="halt_on_error=1:second_deadlock_stack=1" \
        ctest --test-dir "$btsan" --output-on-failure

        echo "--- Negative Check 1: Old system utf8proc (< 2.12.0) must be rejected ---"
        mkdir -p "$old_inc"
        printf '#define UTF8PROC_VERSION_MAJOR 2\n#define UTF8PROC_VERSION_MINOR 9\n#define UTF8PROC_VERSION_PATCH 0\n' > "$old_inc/utf8proc.h"
        if cmake -S "$ROOT" -B "$WORK_ROOT/neg_old" -G Ninja -DARCX_DEPENDENCY_MODE=SYSTEM -DARCX_UTF8PROC_INCLUDE_DIR="$old_inc" 2>&1; then
            echo "ERROR: Old utf8proc 2.9.0 was unexpectedly accepted!"
            exit 1
        fi
        echo "NEGATIVE_OLD_UTF8PROC=PASS"

        echo "--- Negative Check 2: FetchContent network flag forbidden ---"
        if cmake -S "$ROOT" -B "$WORK_ROOT/neg_net" -G Ninja -DFETCHCONTENT_FULLY_DISCONNECTED=OFF 2>&1; then
            echo "ERROR: FETCHCONTENT_FULLY_DISCONNECTED=OFF was unexpectedly accepted!"
            exit 1
        fi
        echo "NEGATIVE_NETWORK_BLOCK=PASS"

        echo "--- Negative Check 3: Tampered utf8proc.c with valid .arcx_utf8proc.stamp MUST fail ---"
        local tamper_dir="$WORK_ROOT/tamper_utf8proc"
        cp -a "$ROOT/third_party/utf8proc" "$tamper_dir"
        printf '/* tampered */\n' >> "$tamper_dir/utf8proc.c"
        if cmake -S "$ROOT" -B "$WORK_ROOT/neg_tamper" -G Ninja -DARCX_DEPENDENCY_MODE=PORTABLE -DARCX_UTF8PROC_SOURCE_DIR="$tamper_dir" 2>&1; then
            echo "ERROR: Tampered utf8proc.c was unexpectedly accepted despite valid .arcx_utf8proc.stamp!"
            exit 1
        fi
        echo "NEGATIVE_UTF8PROC_TAMPER=PASS"

        echo "--- Boundary Check: zero libarchive in src/ and ARCX_API_FROZEN == 0 ---"
        if grep -rnE 'archive\.h|archive_read_|archive_write_|backend_manager' "$ROOT/include/" "$ROOT/src/"; then
            echo "ERROR: Forbidden out-of-scope P1-03+ symbol found!"
            exit 1
        fi
        grep -nE 'ARCX_API_FROZEN[[:space:]]+0' "$ROOT/include/arcx/version.h"
        echo "SANITIZERS_AND_NEGATIVES=PASS"
    } >"$log" 2>&1
    cat "$log"
}

"$ROOT/scripts/prepare_utf8proc.sh"
run_lane gcc gcc g++ PORTABLE
run_lane gcc gcc g++ SYSTEM
run_lane clang clang clang++ PORTABLE
run_lane clang clang clang++ SYSTEM
run_sanitizers_and_negative
