#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPORT_DIR="$ROOT/tests/phase1/p1_01a_reports"
WORK_ROOT="$ROOT/build_p1_01a_verify"
mkdir -p "$REPORT_DIR"
rm -rf "$WORK_ROOT"
trap 'rm -rf "$WORK_ROOT"' EXIT

run_toolchain_lane() {
    local name="$1"
    local cc="$2"
    local cxx="$3"
    local log="$REPORT_DIR/p1_01a_linux_${name}.log"
    local bdir="$WORK_ROOT/build_${name}"
    local inst="$WORK_ROOT/install_${name}"
    local sdir1="$WORK_ROOT/smoke_${name}_default"
    local sdir2="$WORK_ROOT/smoke_${name}_prefer_static"
    local pdir="$WORK_ROOT/pkgcfg_${name}"

    {
        echo "=== P1-01A Linux Build, Audit & Consumer Verification ($name) ==="
        "$cc" --version | head -n 1
        cmake --version | head -n 1
        echo "ninja: $(ninja --version)"
        echo ""

        echo "--- 1. Configure & Build (GCC/Clang strict C11 + SHARED + STATIC + CLI + Tests) ---"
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
        echo "--- 3. CTest (Shared + Static + CLI Skeleton) ---"
        ctest --test-dir "$bdir" --output-on-failure

        echo ""
        echo "--- 4. ELF Dynamic Export Audit (nm -D --defined-only libarcx.so & fixture) ---"
        local expected_syms actual_syms
        expected_syms=$'arcx_abi_is_frozen\narcx_get_version_info\narcx_version_numbers\narcx_version_string'
        for so in "$bdir/libarcx.so" "$bdir/libtest_export_visibility.so"; do
            echo "=== Auditing $so ==="
            nm -D --defined-only "$so"
            if nm -D --defined-only "$so" | grep -q 'arcx_internal_build_marker'; then
                echo "ERROR: hidden symbol arcx_internal_build_marker leaked into $so!"
                exit 1
            fi
            actual_syms="$(nm -D --defined-only "$so" | awk '$2=="T" {sub(/@@.*/, "", $3); print $3}' | sort)"
            diff -u <(printf '%s\n' "$expected_syms") <(printf '%s\n' "$actual_syms")
        done
        echo "EXPORTED_ARCX_SYMBOL_COUNT=4"
        echo "ELF_EXPORT_AUDIT=PASS"

        echo ""
        echo "--- 5. cmake --install ---"
        cmake --install "$bdir" --prefix "$inst"

        local pc_file pc_dir libdir
        pc_file="$(find "$inst" -name "arcx.pc" | head -n 1)"
        pc_dir="$(dirname "$pc_file")"
        libdir="$(dirname "$pc_dir")"

        echo ""
        echo "--- 6. Standalone find_package Consumer (Shared default + Explicit Shared + Explicit Static) ---"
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
        echo "--- 8. pkg-config Consumer Verification ---"
        mkdir -p "$pdir"
        PKG_CONFIG_PATH="$pc_dir" pkg-config --modversion arcx
        PKG_CONFIG_PATH="$pc_dir" pkg-config --cflags --libs arcx
        local pc_cflags pc_libs
        pc_cflags="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --cflags arcx)"
        pc_libs="$(PKG_CONFIG_PATH="$pc_dir" pkg-config --libs arcx)"
        # shellcheck disable=SC2086
        "$cc" -std=c11 -Wall -Wextra -Werror "$ROOT/tests/consumer_smoke/consumer_c11.c" \
            $pc_cflags $pc_libs -Wl,-rpath,"$libdir" -o "$pdir/pc_c11"
        "$pdir/pc_c11"

        echo ""
        echo "LANE_${name^^}_STATUS=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_asan_mechanism_check() {
    local log="$REPORT_DIR/p1_01a_linux_asan_mechanism.log"
    local bdir="$WORK_ROOT/build_clang_asan"
    {
        echo "=== P1-01A Sanitizer Build Mechanism Smoke Check (ARCX_SANITIZER=ASAN_UBSAN) ==="
        CC=clang CXX=clang++ cmake -S "$ROOT" -B "$bdir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Debug \
            -DARCX_SANITIZER=ASAN_UBSAN
        cmake --build "$bdir"
        ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" \
        UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1" \
        ctest --test-dir "$bdir" --output-on-failure
        echo "ASAN_MECHANISM_CHECK=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_boundary_audit() {
    local log="$REPORT_DIR/p1_01a_boundary_audit.log"
    {
        echo "=== P1-01A Scope & Dependency Boundary Audit ==="
        echo "Checking include/arcx/ for forbidden libarchive/platform headers:"
        if grep -rnE 'archive\.h|windows\.h|pthread\.h|stdatomic\.h|utf8proc\.h|FILE\s*\*|HANDLE' "$ROOT/include/"; then
            echo "ERROR: Forbidden header/type found in include/"
            exit 1
        fi
        echo "include/arcx/ clean (0 violations)."
        echo "Checking src/ for forbidden business APIs:"
        if grep -rnE 'archive_write_disk|archive_read_disk|format_all|filter_all|_program\(' "$ROOT/src/"; then
            echo "ERROR: Forbidden libarchive call found in src/"
            exit 1
        fi
        echo "src/ clean (0 violations)."
        echo "BOUNDARY_AUDIT=PASS"
    } >"$log" 2>&1
    cat "$log"
}

run_toolchain_lane gcc gcc g++
run_toolchain_lane clang clang clang++
run_asan_mechanism_check
run_boundary_audit
