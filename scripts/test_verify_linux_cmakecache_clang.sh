#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VALIDATOR="$ROOT/scripts/verify_linux_cmakecache_clang.sh"
EXPECTED_CC="${1:-}"
if [ -z "$EXPECTED_CC" ]; then
    EXPECTED_CC="$(command -v clang)"
fi
EXPECTED_CXX="${2:-}"
if [ -z "$EXPECTED_CXX" ]; then
    EXPECTED_CXX="$(command -v clang++)"
fi

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

cat > "$TMP/mock_wrong_clangxx" <<'EOF'
#!/usr/bin/env bash
echo "clang version 21.1.0 (https://github.com/llvm/llvm-project mock)"
EOF
chmod +x "$TMP/mock_wrong_clangxx"

cat > "$TMP/mock_other_clang" <<'EOF'
#!/usr/bin/env bash
echo "clang version 23.1.7 (https://github.com/llvm/llvm-project other)"
EOF
chmod +x "$TMP/mock_other_clang"

expect_pass() {
    local name="$1"
    local cache="$2"
    local ec="$3"
    local ecxx="$4"
    local pattern="$5"
    local out
    if ! out="$("$VALIDATOR" "$cache" "$ec" "$ecxx" 2>&1)"; then
        echo "FAIL [$name]: expected PASS, got non-zero exit:" >&2
        echo "$out" >&2
        exit 1
    fi
    if ! printf '%s\n' "$out" | grep -qE "$pattern"; then
        echo "FAIL [$name]: output missing expected pattern '$pattern':" >&2
        echo "$out" >&2
        exit 1
    fi
    echo "REGRESSION_PASS [$name]"
}

expect_fail() {
    local name="$1"
    local cache="$2"
    local ec="$3"
    local ecxx="$4"
    local out rc
    set +e
    out="$("$VALIDATOR" "$cache" "$ec" "$ecxx" 2>&1)"
    rc=$?
    set -e
    if [ "$rc" -eq 0 ]; then
        echo "FAIL [$name]: expected non-zero failure, got exit 0:" >&2
        echo "$out" >&2
        exit 1
    fi
    echo "REGRESSION_PASS_REJECT [$name] (rc=$rc)"
}

# 1. C-only CMakeCache (no CMAKE_CXX_COMPILER line)
cat > "$TMP/c_only.cache" <<EOF
CMAKE_C_COMPILER:STRING=$EXPECTED_CC
EOF
expect_pass "c_only_cache" "$TMP/c_only.cache" "$EXPECTED_CC" "$EXPECTED_CXX" "CXX_COMPILER=NOT_CONFIGURED"

# 2. Both C and CXX present (mixed :STRING= and :FILEPATH=)
cat > "$TMP/c_and_cxx.cache" <<EOF
CMAKE_C_COMPILER:STRING=$EXPECTED_CC
CMAKE_CXX_COMPILER:FILEPATH=$EXPECTED_CXX
EOF
expect_pass "c_and_cxx_cache" "$TMP/c_and_cxx.cache" "$EXPECTED_CC" "$EXPECTED_CXX" "CXX_COMPILER=VERIFIED"

# 3. Wrong C compiler path
cat > "$TMP/wrong_c.cache" <<EOF
CMAKE_C_COMPILER:FILEPATH=$TMP/mock_other_clang
CMAKE_CXX_COMPILER:FILEPATH=$EXPECTED_CXX
EOF
expect_fail "wrong_c_compiler_path" "$TMP/wrong_c.cache" "$EXPECTED_CC" "$EXPECTED_CXX"

# 4. Wrong CXX compiler path
cat > "$TMP/wrong_cxx.cache" <<EOF
CMAKE_C_COMPILER:FILEPATH=$EXPECTED_CC
CMAKE_CXX_COMPILER:FILEPATH=$TMP/mock_other_clang
EOF
expect_fail "wrong_cxx_compiler_path" "$TMP/wrong_cxx.cache" "$EXPECTED_CC" "$EXPECTED_CXX"

# 5a. Missing CMAKE_C_COMPILER
cat > "$TMP/missing_c.cache" <<EOF
CMAKE_CXX_COMPILER:FILEPATH=$EXPECTED_CXX
EOF
expect_fail "missing_c_compiler" "$TMP/missing_c.cache" "$EXPECTED_CC" "$EXPECTED_CXX"

# 5b. Empty CMAKE_C_COMPILER
cat > "$TMP/empty_c.cache" <<EOF
CMAKE_C_COMPILER:FILEPATH=
CMAKE_CXX_COMPILER:FILEPATH=$EXPECTED_CXX
EOF
expect_fail "empty_c_compiler" "$TMP/empty_c.cache" "$EXPECTED_CC" "$EXPECTED_CXX"

# 6a. CXX compiler present with wrong version (even if path matches expected_cxx)
cat > "$TMP/wrong_cxx_ver.cache" <<EOF
CMAKE_C_COMPILER:FILEPATH=$EXPECTED_CC
CMAKE_CXX_COMPILER:FILEPATH=$TMP/mock_wrong_clangxx
EOF
expect_fail "cxx_compiler_wrong_version" "$TMP/wrong_cxx_ver.cache" "$EXPECTED_CC" "$TMP/mock_wrong_clangxx"

# 6b. C-only cache but expected clang++ version mismatches 23.1.7
expect_fail "c_only_wrong_expected_cxx_ver" "$TMP/c_only.cache" "$EXPECTED_CC" "$TMP/mock_wrong_clangxx"

echo "CMAKECACHE_VALIDATOR_REGRESSION_TESTS=PASS (8/8 cases)"
