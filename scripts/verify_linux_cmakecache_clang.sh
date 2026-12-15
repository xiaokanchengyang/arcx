#!/usr/bin/env bash
set -euo pipefail

cache_file="${1:?usage: verify_linux_cmakecache_clang.sh <CMakeCache.txt> <expected_cc> <expected_cxx>}"
expected_c="${2:?missing expected_cc}"
expected_cxx="${3:?missing expected_cxx}"

if [ ! -f "$cache_file" ]; then
    echo "ERROR: CMakeCache file not found: $cache_file" >&2
    exit 1
fi

if [ ! -x "$expected_c" ]; then
    echo "ERROR: Expected C compiler does not exist or is not executable: $expected_c" >&2
    exit 1
fi
if [ ! -x "$expected_cxx" ]; then
    echo "ERROR: Expected CXX compiler does not exist or is not executable: $expected_cxx" >&2
    exit 1
fi

norm_exp_c="$(realpath "$expected_c")"
norm_exp_cxx="$(realpath "$expected_cxx")"

# Unconditionally confirm expected clang / clang++ both exist and are exact LLVM 23.1.7
exp_c_ver="$("$norm_exp_c" --version | head -n 1)"
exp_cxx_ver="$("$norm_exp_cxx" --version | head -n 1)"
printf '%s\n' "$exp_c_ver" | grep -qE 'clang version 23\.1\.7([^0-9]|$)' || {
    echo "ERROR: Expected C compiler is not LLVM 23.1.7 ($norm_exp_c -> $exp_c_ver)" >&2
    exit 1
}
printf '%s\n' "$exp_cxx_ver" | grep -qE 'clang version 23\.1\.7([^0-9]|$)' || {
    echo "ERROR: Expected CXX compiler is not LLVM 23.1.7 ($norm_exp_cxx -> $exp_cxx_ver)" >&2
    exit 1
}

# 1. CMAKE_C_COMPILER is mandatory and non-empty
if ! grep -Eq '^CMAKE_C_COMPILER(:[^=]+)?=' "$cache_file"; then
    echo "ERROR: Missing CMAKE_C_COMPILER in $cache_file" >&2
    exit 1
fi
raw_c="$(sed -n -E 's/^CMAKE_C_COMPILER(:[^=]+)?=(.*)$/\2/p' "$cache_file" | head -n 1 | tr -d '\r')"
if [ -z "$raw_c" ]; then
    echo "ERROR: Empty CMAKE_C_COMPILER in $cache_file" >&2
    exit 1
fi
if [ ! -e "$raw_c" ]; then
    echo "ERROR: Cached CMAKE_C_COMPILER path does not exist: $raw_c" >&2
    exit 1
fi
norm_c="$(realpath "$raw_c")"
echo "CMakeCache ($cache_file) raw CMAKE_C_COMPILER='$raw_c' realpath='$norm_c' expected='$norm_exp_c'"
if [ "$norm_c" != "$norm_exp_c" ]; then
    echo "ERROR: CMakeCache C compiler mismatch in $cache_file" >&2
    exit 1
fi
actual_c_ver="$("$norm_c" --version | head -n 1)"
printf '%s\n' "$actual_c_ver" | grep -qE 'clang version 23\.1\.7([^0-9]|$)' || {
    echo "ERROR: Cached C compiler version mismatch: $actual_c_ver" >&2
    exit 1
}

# 2. CMAKE_CXX_COMPILER is conditional: valid if C-only project omits it; strictly checked if present
if grep -Eq '^CMAKE_CXX_COMPILER(:[^=]+)?=' "$cache_file"; then
    raw_cxx="$(sed -n -E 's/^CMAKE_CXX_COMPILER(:[^=]+)?=(.*)$/\2/p' "$cache_file" | head -n 1 | tr -d '\r')"
    if [ -z "$raw_cxx" ]; then
        echo "ERROR: Empty CMAKE_CXX_COMPILER in $cache_file" >&2
        exit 1
    fi
    if [ ! -e "$raw_cxx" ]; then
        echo "ERROR: Cached CMAKE_CXX_COMPILER path does not exist: $raw_cxx" >&2
        exit 1
    fi
    norm_cxx="$(realpath "$raw_cxx")"
    echo "CMakeCache ($cache_file) raw CMAKE_CXX_COMPILER='$raw_cxx' realpath='$norm_cxx' expected='$norm_exp_cxx'"
    if [ "$norm_cxx" != "$norm_exp_cxx" ]; then
        echo "ERROR: CMakeCache CXX compiler mismatch in $cache_file" >&2
        exit 1
    fi
    actual_cxx_ver="$("$norm_cxx" --version | head -n 1)"
    printf '%s\n' "$actual_cxx_ver" | grep -qE 'clang version 23\.1\.7([^0-9]|$)' || {
        echo "ERROR: Cached CXX compiler version mismatch: $actual_cxx_ver" >&2
        exit 1
    }
    echo "CXX_COMPILER=VERIFIED ($norm_cxx -> $actual_cxx_ver)"
else
    echo "CXX_COMPILER=NOT_CONFIGURED (CMake project enabled C only; expected clang++ verified at $norm_exp_cxx -> $exp_cxx_ver)"
fi

echo "LINUX_CMAKECACHE_LLVM_23_1_7=PASS ($cache_file)"
