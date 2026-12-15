#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPORT_DIR="$ROOT/tests/phase1/p1_03_01_reports"
WORK_ROOT="$ROOT/build_p1_03_01_verify"
mkdir -p "$REPORT_DIR"
rm -rf "$WORK_ROOT"
mkdir -p "$WORK_ROOT"
trap 'rm -rf "$WORK_ROOT"' EXIT

SUMMARY_LOG="$REPORT_DIR/p1_03_01_linux_summary.log"
: > "$SUMMARY_LOG"

EXPECTED_SYMS=$'arcx_abi_is_frozen\narcx_context_check_checkpoint\narcx_context_create\narcx_context_destroy\narcx_context_get_limits\narcx_context_is_cancelled\narcx_context_monotonic_now_ns\narcx_context_options_init\narcx_context_request_cancel\narcx_context_reset_cancel\narcx_error_attach_cause\narcx_error_category_name\narcx_error_create\narcx_error_free\narcx_error_get_category\narcx_error_get_cause\narcx_error_get_code\narcx_error_get_detail\narcx_error_get_message\narcx_error_get_os_code\narcx_error_get_os_domain\narcx_error_get_source\narcx_error_get_stage\narcx_get_version_info\narcx_global_init\narcx_os_error_domain_name\narcx_resource_limits_init\narcx_result_status_name\narcx_version_numbers\narcx_version_string'

audit_elf_30() {
    local so="$1"
    echo "=== ELF Export Audit: $so ==="
    if nm -D --defined-only "$so" | grep -qE 'arcx_internal_build_marker|arcx_plat_|utf8proc_|arcx_prepared_path|arcx_collision_|arcx_siphash|archive_|ZSTD_|lzma_|LZ4_|BZ2_|deflate|inflate'; then
        echo "ERROR: Forbidden internal/third-party symbol leaked into $so!" >&2
        nm -D --defined-only "$so" | grep -E 'arcx_internal_build_marker|arcx_plat_|utf8proc_|arcx_prepared_path|arcx_collision_|arcx_siphash|archive_|ZSTD_|lzma_|LZ4_|BZ2_|deflate|inflate' >&2
        exit 1
    fi
    local actual_syms
    actual_syms="$(nm -D --defined-only "$so" | awk '$2=="T" {sub(/@@.*/, "", $3); print $3}' | sort)"
    diff -u <(printf '%s\n' "$EXPECTED_SYMS") <(printf '%s\n' "$actual_syms")
    echo "ELF_EXPORT_AUDIT_OK ($so -> exact 30/30 symbols, 0 codec/libarchive/utf8proc leaks)"
}

audit_no_dynamic_codecs() {
    local bin="$1"
    echo "=== ldd Audit: $bin ==="
    local ldd_out
    ldd_out="$(ldd "$bin")"
    printf '%s\n' "$ldd_out"
    if printf '%s\n' "$ldd_out" | grep -qE 'libarchive\.so|libzstd\.so|liblzma\.so|liblz4\.so|libbz2\.so|libz\.so|libutf8proc\.so'; then
        echo "ERROR: Unexpected dynamic third-party codec linkage in $bin!" >&2
        exit 1
    fi
    echo "LDD_STATIC_ISOLATION_OK ($bin)"
}

expect_cmake_failure() {
    local name="$1"
    local pattern="$2"
    shift 2
    local logf="$WORK_ROOT/${name}.log"
    set +e
    cmake "$@" >"$logf" 2>&1
    local rc=$?
    set -e
    if [ "$rc" -eq 0 ]; then
        echo "ERROR: Negative test '$name' unexpectedly succeeded!" >&2
        cat "$logf" >&2
        exit 1
    fi
    if ! grep -qE "$pattern" "$logf"; then
        echo "ERROR: Negative test '$name' failed (rc=$rc) without matching '$pattern':" >&2
        cat "$logf" >&2
        exit 1
    fi
    echo "NEGATIVE_TEST_PASS [$name] (rc=$rc, matched='$pattern')" | tee -a "$SUMMARY_LOG"
}

run_portable_lane() {
    local lane="$1"
    local cc="$2"
    local cxx="$3"
    local log="$REPORT_DIR/p1_03_01_linux_${lane}_portable.log"
    local bdir_off="$WORK_ROOT/build_${lane}_default_off"
    local bdir="$WORK_ROOT/build_${lane}_portable"
    local inst="$WORK_ROOT/install_${lane}_portable"
    local sdir="$WORK_ROOT/smoke_${lane}_consumer"

    {
        echo "=== P1-03-01 Linux Lane: $lane (CC=$cc, CXX=$cxx) ==="
        "$cc" --version | head -n 1
        "$ROOT/scripts/prepare_utf8proc.sh" --offline
        "$ROOT/scripts/prepare_archive_deps.sh" --offline --toolchain "$lane"
        cat "$ROOT/third_party/staged/$lane/.arcx_deps_provenance.json"

        echo "--- 1. Default ARCX_ENABLE_LIBARCHIVE=OFF preserves P1-02B (11/11 tests) ---"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT" -B "$bdir_off" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_DEPENDENCY_MODE=PORTABLE \
            -DARCX_ENABLE_LIBARCHIVE=OFF \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
            -DARCX_BUILD_SHARED=ON -DARCX_BUILD_STATIC=ON -DARCX_BUILD_CLI=ON -DARCX_BUILD_TESTS=ON \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$bdir_off"
        ctest --test-dir "$bdir_off" --output-on-failure

        echo "--- 2. PORTABLE Offline + ARCX_ENABLE_LIBARCHIVE=ON ---"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT" -B "$bdir" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_DEPENDENCY_MODE=PORTABLE \
            -DARCX_ENABLE_LIBARCHIVE=ON \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
            -DARCX_BUILD_SHARED=ON -DARCX_BUILD_STATIC=ON -DARCX_BUILD_CLI=ON -DARCX_BUILD_TESTS=ON \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$bdir"
        ctest --test-dir "$bdir" --output-on-failure -V

        echo "--- 3. ELF Export Whitelist & Static Codec Isolation ---"
        audit_elf_30 "$bdir/libarcx.so"
        audit_elf_30 "$bdir/libtest_export_visibility.so"
        audit_elf_30 "$bdir/tests/phase1/p1_03_01_dependencies/libtest_p1_03_01_dep_visibility.so"
        audit_no_dynamic_codecs "$bdir/tests/phase1/p1_03_01_dependencies/libtest_p1_03_01_dep_visibility.so"
        audit_no_dynamic_codecs "$bdir/tests/phase1/p1_03_01_dependencies/p1_03_01_dep_smoke_c11"
        audit_no_dynamic_codecs "$bdir/tests/phase1/p1_03_01_dependencies/p1_03_01_dep_smoke_cpp17"

        echo "--- 4. Install & Public Consumer Smoke (No archive.h exposure) ---"
        cmake --install "$bdir" --prefix "$inst"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT/tests/consumer_smoke" -B "$sdir" -G Ninja -DCMAKE_PREFIX_PATH="$inst"
        cmake --build "$sdir"
        "$sdir/smoke_c11_default"
        "$sdir/smoke_cpp17_default"
        "$sdir/smoke_c11_shared"
        "$sdir/smoke_cpp17_shared"
        "$sdir/smoke_c11_static"
        "$sdir/smoke_cpp17_static"

        local sdir_short="$WORK_ROOT/smoke_${lane}_short_enums"
        CC="$cc" CXX="$cxx" cmake -S "$ROOT/tests/consumer_smoke" -B "$sdir_short" -G Ninja \
            -DCMAKE_PREFIX_PATH="$inst" \
            -DCMAKE_C_FLAGS="-fshort-enums" \
            -DCMAKE_CXX_FLAGS="-fshort-enums"
        cmake --build "$sdir_short"
        "$sdir_short/smoke_c11_default"
        "$sdir_short/smoke_cpp17_default"
        "$sdir_short/smoke_c11_shared"
        "$sdir_short/smoke_cpp17_shared"
        "$sdir_short/smoke_c11_static"
        "$sdir_short/smoke_cpp17_static"
        echo "SHORT_ENUMS_CONSUMER_SMOKE=PASS"

        if [ "$lane" = "linux-clang" ]; then
            "$ROOT/scripts/verify_linux_cmakecache_clang.sh" "$bdir/CMakeCache.txt" "$(command -v clang)" "$(command -v clang++)"
        fi

        echo "LINUX_${lane^^}_PORTABLE=PASS"
    } >"$log" 2>&1

    grep -E 'C2_03_bytes_per_block_0|C2_03_BYTES_PER_BLOCK_ZERO|tests passed|ELF_EXPORT_AUDIT_OK|LDD_STATIC_ISOLATION_OK|SHORT_ENUMS_CONSUMER_SMOKE|LINUX_CMAKECACHE_LLVM_23_1_7|LINUX_.*_PORTABLE=' "$log" | tee -a "$SUMMARY_LOG"
}

echo "=== ARCX P1-03-01 Linux Verification ===" | tee -a "$SUMMARY_LOG"
date -Iseconds | tee -a "$SUMMARY_LOG"

run_portable_lane "linux-gcc" "gcc" "g++"
run_portable_lane "linux-clang" "clang" "clang++"

echo "--- 5. BZip2=OFF Build Toggle Test (linux-gcc in isolated prefix) ---" | tee -a "$SUMMARY_LOG"
NOBZ_PREFIX="$WORK_ROOT/staged_nobz2"
NOBZ_LOG="$REPORT_DIR/p1_03_01_linux_nobzip2.log"
{
    ARCX_ARCHIVE_STAGED_PREFIX="$NOBZ_PREFIX" "$ROOT/scripts/prepare_archive_deps.sh" --offline --toolchain linux-gcc --enable-bzip2 OFF
    CC=gcc CXX=g++ cmake -S "$ROOT" -B "$WORK_ROOT/build_nobz2" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DARCX_DEPENDENCY_MODE=PORTABLE \
        -DARCX_ENABLE_LIBARCHIVE=ON \
        -DARCX_ARCHIVE_PREFIX="$NOBZ_PREFIX" \
        -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
        -DARCX_BUILD_TESTS=ON \
        -DARCX_WARNINGS_AS_ERRORS=ON
    cmake --build "$WORK_ROOT/build_nobz2"
    ctest --test-dir "$WORK_ROOT/build_nobz2" -R "P1_03_01_DepSmoke" --output-on-failure -V
    echo "BZIP2_OFF_TOGGLE=PASS"
} >"$NOBZ_LOG" 2>&1
grep -E 'codec_bzlib=|tests passed|BZIP2_OFF_TOGGLE=' "$NOBZ_LOG" | tee -a "$SUMMARY_LOG"

echo "--- 6. SYSTEM Mode Offline Discovery Check ---" | tee -a "$SUMMARY_LOG"
if pkg-config --exists libarchive && pkg-config --exists libutf8proc; then
    SYS_LOG="$REPORT_DIR/p1_03_01_linux_system.log"
    {
        CC=gcc CXX=g++ cmake -S "$ROOT" -B "$WORK_ROOT/build_system" -G Ninja \
            -DCMAKE_BUILD_TYPE=Release \
            -DARCX_DEPENDENCY_MODE=SYSTEM \
            -DARCX_ENABLE_LIBARCHIVE=ON \
            -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
            -DARCX_BUILD_TESTS=ON \
            -DARCX_WARNINGS_AS_ERRORS=ON
        cmake --build "$WORK_ROOT/build_system"
        ctest --test-dir "$WORK_ROOT/build_system" -R "P1_03_01_DepSmoke" --output-on-failure -V
        echo "LINUX_SYSTEM_OFFLINE=PASS"
    } >"$SYS_LOG" 2>&1
    grep -E 'ARCX deps \[libarchive\]|C2_03_bytes_per_block_0|tests passed|LINUX_SYSTEM_OFFLINE=' "$SYS_LOG" | tee -a "$SUMMARY_LOG"
else
    echo "LINUX_SYSTEM_OFFLINE=SKIPPED (system libarchive or libutf8proc dev package not present)" | tee -a "$SUMMARY_LOG"
fi

echo "--- 7. Negative Policy & Integrity Tests ---" | tee -a "$SUMMARY_LOG"
expect_cmake_failure "cross_toolchain_prefix" "cross-contamination" \
    -S "$ROOT" -B "$WORK_ROOT/neg_cross" -G Ninja \
    -DCMAKE_C_COMPILER="$(command -v gcc)" \
    -DARCX_DEPENDENCY_MODE=PORTABLE -DARCX_ENABLE_LIBARCHIVE=ON \
    -DARCX_ARCHIVE_PREFIX="$ROOT/third_party/staged/linux-clang"

expect_cmake_failure "missing_staged_prefix" "Missing offline verified libarchive staged prefix" \
    -S "$ROOT" -B "$WORK_ROOT/neg_missing" -G Ninja \
    -DCMAKE_C_COMPILER="$(command -v gcc)" \
    -DARCX_DEPENDENCY_MODE=PORTABLE -DARCX_ENABLE_LIBARCHIVE=ON \
    -DARCX_ARCHIVE_PREFIX="$WORK_ROOT/nonexistent_prefix"

CORRUPT_PREFIX="$WORK_ROOT/staged_corrupt"
cp -a "$ROOT/third_party/staged/linux-gcc" "$CORRUPT_PREFIX"
chmod +w "$CORRUPT_PREFIX/lib/libarchive.a"
printf 'CORRUPTED' >> "$CORRUPT_PREFIX/lib/libarchive.a"
expect_cmake_failure "corrupted_staged_archive_sha256" "Staged dependency SHA-256 integrity mismatch" \
    -S "$ROOT" -B "$WORK_ROOT/neg_corrupt" -G Ninja \
    -DCMAKE_C_COMPILER="$(command -v gcc)" \
    -DARCX_DEPENDENCY_MODE=PORTABLE -DARCX_ENABLE_LIBARCHIVE=ON \
    -DARCX_ARCHIVE_PREFIX="$CORRUPT_PREFIX"

CORRUPT_TAR="$WORK_ROOT/corrupt_zlib.tar.xz"
cp "$ROOT/third_party/cache/zlib-1.4.tar.xz" "$CORRUPT_TAR"
printf 'X' >> "$CORRUPT_TAR"
set +e
ARCX_ZLIB_TARBALL="$CORRUPT_TAR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build >"$WORK_ROOT/neg_tar.log" 2>&1
tar_rc=$?
set -e
if [ "$tar_rc" -eq 0 ] || ! grep -q "Hash mismatch" "$WORK_ROOT/neg_tar.log"; then
    echo "ERROR: Corrupted tarball negative test failed!" >&2
    cat "$WORK_ROOT/neg_tar.log" >&2
    exit 1
fi
echo "NEGATIVE_TEST_PASS [corrupted_cached_tarball_sha256] (rc=$tar_rc, matched='Hash mismatch')" | tee -a "$SUMMARY_LOG"

echo "--- 8. Extracted Source Tree Tamper & Integrity Tests (R1-04) ---" | tee -a "$SUMMARY_LOG"
TAMPER_SRC_DIR="$WORK_ROOT/tamper_src"
mkdir -p "$TAMPER_SRC_DIR"
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build >"$WORK_ROOT/src_init.log" 2>&1

# 8a. Modify non-marker C file -> --fail-on-src-mismatch must reject
chmod +w "$TAMPER_SRC_DIR/libarchive-3.8.11/libarchive/archive_read.c"
printf '\n/* ARCX_TAMPER_TEST */\n' >> "$TAMPER_SRC_DIR/libarchive-3.8.11/libarchive/archive_read.c"
set +e
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build --fail-on-src-mismatch >"$WORK_ROOT/src_tamper_mod.log" 2>&1
rc_mod=$?
set -e
if [ "$rc_mod" -eq 0 ] || ! grep -q "SOURCE_INTEGRITY_MISMATCH" "$WORK_ROOT/src_tamper_mod.log" || ! grep -q "modified file: libarchive/archive_read.c" "$WORK_ROOT/src_tamper_mod.log"; then
    echo "ERROR: Modified non-marker source file was not rejected!" >&2
    cat "$WORK_ROOT/src_tamper_mod.log" >&2
    exit 1
fi
echo "NEGATIVE_TEST_PASS [src_tamper_modified_non_marker] (rc=$rc_mod, matched='SOURCE_INTEGRITY_MISMATCH')" | tee -a "$SUMMARY_LOG"

# 8b. Default mode wipes tampered tree & cleanly re-extracts from verified tarball, then strict mode re-verifies
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build >"$WORK_ROOT/src_recover.log" 2>&1
grep -q "SOURCE_EXTRACTED_AND_HASHED name=libarchive" "$WORK_ROOT/src_recover.log"
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build --fail-on-src-mismatch >"$WORK_ROOT/src_reverify.log" 2>&1
grep -q "SRC_MANIFEST_VERIFIED name=libarchive" "$WORK_ROOT/src_reverify.log"
echo "RECOVERY_TEST_PASS [src_tamper_reextracted_and_strict_reverified]" | tee -a "$SUMMARY_LOG"

# 8c. Delete non-marker upstream file -> --fail-on-src-mismatch must reject
rm -f "$TAMPER_SRC_DIR/zlib-1.4/deflate.c"
set +e
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build --fail-on-src-mismatch >"$WORK_ROOT/src_tamper_del.log" 2>&1
rc_del=$?
set -e
if [ "$rc_del" -eq 0 ] || ! grep -q "SOURCE_INTEGRITY_MISMATCH" "$WORK_ROOT/src_tamper_del.log"; then
    echo "ERROR: Deleted non-marker source file was not rejected!" >&2
    cat "$WORK_ROOT/src_tamper_del.log" >&2
    exit 1
fi
echo "NEGATIVE_TEST_PASS [src_tamper_deleted_non_marker] (rc=$rc_del, matched='SOURCE_INTEGRITY_MISMATCH')" | tee -a "$SUMMARY_LOG"

# 8d. Inject rogue extra file -> rebuild clean tree first, inject extra file, reject
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build >"$WORK_ROOT/src_recover2.log" 2>&1
printf 'int rogue(void){return 0;}\n' > "$TAMPER_SRC_DIR/lz4-1.10.0/lib/rogue_injected.c"
set +e
ARCX_DEPS_SRC_DIR="$TAMPER_SRC_DIR" "$ROOT/scripts/prepare_archive_deps.sh" --offline --skip-build --fail-on-src-mismatch >"$WORK_ROOT/src_tamper_extra.log" 2>&1
rc_extra=$?
set -e
if [ "$rc_extra" -eq 0 ] || ! grep -q "SOURCE_INTEGRITY_MISMATCH" "$WORK_ROOT/src_tamper_extra.log"; then
    echo "ERROR: Unexpected extra source file was not rejected!" >&2
    cat "$WORK_ROOT/src_tamper_extra.log" >&2
    exit 1
fi
echo "NEGATIVE_TEST_PASS [src_tamper_unexpected_extra_file] (rc=$rc_extra, matched='SOURCE_INTEGRITY_MISMATCH')" | tee -a "$SUMMARY_LOG"

echo "--- 9. CMakeCache Validator Regression Tests (C-only vs C+CXX) ---" | tee -a "$SUMMARY_LOG"
"$ROOT/scripts/test_verify_linux_cmakecache_clang.sh" "$(command -v clang)" "$(command -v clang++)" | tee -a "$SUMMARY_LOG"

echo "--- 10. Archive Dependency Download Regression Tests (R4-C3) ---" | tee -a "$SUMMARY_LOG"
"$ROOT/scripts/test_prepare_archive_deps.sh" | tee -a "$SUMMARY_LOG"

echo "ALL_LINUX_P1_03_01_CHECKS=PASS" | tee -a "$SUMMARY_LOG"
