#!/usr/bin/env bash
set -euo pipefail

cache_file="${1:?usage: verify_linux_cmakecache_clang.sh <CMakeCache.txt> <expected_cc> <expected_cxx>}"
expected_c="${2:?missing expected_cc}"
expected_cxx="${3:?missing expected_cxx}"

if [ ! -f "$cache_file" ]; then
    echo "ERROR: CMakeCache file not found: $cache_file" >&2
    exit 1
fi

raw_c="$(sed -n -E 's/^CMAKE_C_COMPILER(:[^=]+)?=(.+)$/\2/p' "$cache_file" | head -n 1)"
raw_cxx="$(sed -n -E 's/^CMAKE_CXX_COMPILER(:[^=]+)?=(.+)$/\2/p' "$cache_file" | head -n 1)"

if [ -z "$raw_c" ] || [ -z "$raw_cxx" ]; then
    echo "ERROR: Missing or empty CMAKE_C_COMPILER / CMAKE_CXX_COMPILER in $cache_file" >&2
    grep -E '^CMAKE_C(XX)?_COMPILER' "$cache_file" >&2 || true
    exit 1
fi

norm_c="$(realpath "$raw_c")"
norm_cxx="$(realpath "$raw_cxx")"
norm_exp_c="$(realpath "$expected_c")"
norm_exp_cxx="$(realpath "$expected_cxx")"

echo "CMakeCache ($cache_file) raw CMAKE_C_COMPILER='$raw_c' realpath='$norm_c' expected='$norm_exp_c'"
echo "CMakeCache ($cache_file) raw CMAKE_CXX_COMPILER='$raw_cxx' realpath='$norm_cxx' expected='$norm_exp_cxx'"

if [ "$norm_c" != "$norm_exp_c" ] || [ "$norm_cxx" != "$norm_exp_cxx" ]; then
    echo "ERROR: CMakeCache compiler mismatch in $cache_file" >&2
    exit 1
fi

"$norm_c" --version | head -n 1 | grep -qE 'clang version 23\.1\.7([^0-9]|$)'
"$norm_cxx" --version | head -n 1 | grep -qE 'clang version 23\.1\.7([^0-9]|$)'
echo "LINUX_CMAKECACHE_LLVM_23_1_7=PASS ($cache_file)"
