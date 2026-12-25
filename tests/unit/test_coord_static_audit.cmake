# ARCX P1-03-02 Coordinator T-SYNC-12 Static Audit (pure CMake, cross-platform)
# Invoked via: cmake -DARCX_SOURCE_DIR=<root> -P tests/unit/test_coord_static_audit.cmake

if(NOT DEFINED ARCX_SOURCE_DIR)
    message(FATAL_ERROR "ARCX_SOURCE_DIR must be defined")
endif()

set(_coord_dir "${ARCX_SOURCE_DIR}/src/libarcx/coord")
set(_all_files
    "${_coord_dir}/coord_internal.h"
    "${_coord_dir}/coord_state.c"
    "${_coord_dir}/coord_shutdown.c"
    "${_coord_dir}/coord_waiter.c"
)
set(_non_state_c
    "${_coord_dir}/coord_shutdown.c"
    "${_coord_dir}/coord_waiter.c"
)

# Strip /* ... */ block comments and // line comments before regex scanning
function(_arcx_strip_c_comments in_text out_var)
    string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " _t "${in_text}")
    string(REGEX REPLACE "//[^\n]*" " " _t "${_t}")
    set(${out_var} "${_t}" PARENT_SCOPE)
endfunction()

set(_errors "")

# Note: CMake regex (cmsys) does NOT support \b word boundaries.
# Always use (^|[^A-Za-z0-9_]) and ([^A-Za-z0-9_]|$) instead.

# 1. Global banned APIs, OS primitives, raw atomics, and dangerous zeroing
set(_banned_patterns
    "(^|[^A-Za-z0-9_])system[ \t\r\n]*\\("
    "(^|[^A-Za-z0-9_])popen[ \t\r\n]*\\("
    "archive_write_disk"
    "archive_read_support_format_all"
    "_program[ \t\r\n]*\\("
    "(^|[^A-Za-z0-9_])setlocale[ \t\r\n]*\\("
    "pthread_cond_"
    "CONDITION_VARIABLE"
    "SleepConditionVariableSRW"
    "arcx_plat_cond"
    "pthread_mutex_lock"
    "AcquireSRWLockExclusive"
    "AcquireSRWLockShared"
    "TryAcquireSRWLockShared"
    "ZeroMemory"
    "RtlZeroMemory"
    "SecureZeroMemory"
    "RtlSecureZeroMemory"
    "(^|[^A-Za-z0-9_])atomic_init[ \t\r\n]*\\("
    "->[ \t]*raw([^A-Za-z0-9_]|$)"
    "\\.[ \t]*raw([^A-Za-z0-9_]|$)"
)

foreach(_f IN LISTS _all_files)
    if(NOT EXISTS "${_f}")
        list(APPEND _errors "Missing required file: ${_f}")
        continue()
    endif()
    file(READ "${_f}" _raw)
    _arcx_strip_c_comments("${_raw}" _code)
    foreach(_pat IN LISTS _banned_patterns)
        if(_code MATCHES "${_pat}")
            list(APPEND _errors "${_f}: matched banned pattern '${_pat}'")
        endif()
    endforeach()
endforeach()

# 2. coord_state.c sole ownership of coord_ctrl and quarantine_reason
foreach(_f IN LISTS _non_state_c)
    if(NOT EXISTS "${_f}")
        continue()
    endif()
    file(READ "${_f}" _raw)
    _arcx_strip_c_comments("${_raw}" _code)
    if(_code MATCHES "->[ \t]*coord_ctrl([^A-Za-z0-9_]|$)|\\.[ \t]*coord_ctrl([^A-Za-z0-9_]|$)")
        list(APPEND _errors "${_f}: direct access to coord_ctrl violates coord_state.c sole ownership")
    endif()
    if(_code MATCHES "->[ \t]*quarantine_reason([^A-Za-z0-9_]|$)|\\.[ \t]*quarantine_reason([^A-Za-z0-9_]|$)")
        list(APPEND _errors "${_f}: direct access to quarantine_reason violates coord_state.c sole ownership")
    endif()
endforeach()

# 3. Forbid ordered comparisons (<, >, <=, >=) on notify_seq loads in coord_waiter.c
# Exclude '->' pointer dereference by forbidding '-' immediately before '<'/'>'.
set(_waiter_c "${_coord_dir}/coord_waiter.c")
if(EXISTS "${_waiter_c}")
    file(READ "${_waiter_c}" _raw)
    _arcx_strip_c_comments("${_raw}" _code)
    if(_code MATCHES "(^|[^A-Za-z0-9_])(sf_budget_seq|zip_gate_seq|drain_seq|cur_seq|seen)[ \t]*([<>]=?)" OR
       _code MATCHES "(^|[^-])[ \t]*([<>]=?)[ \t]*(seen|sf_budget_seq|zip_gate_seq|drain_seq|cur_seq)([^A-Za-z0-9_]|$)")
        list(APPEND _errors "${_waiter_c}: ordered comparison (<, >, <=, >=) on notify_seq/seen forbidden (use != only)")
    endif()
endif()

# 4. Forbid including private coord_internal.h or platform.h from public include/arcx/ headers
file(GLOB_RECURSE _pub_headers "${ARCX_SOURCE_DIR}/include/arcx/*.h")
list(LENGTH _pub_headers _pub_count)
if(_pub_count EQUAL 0)
    list(APPEND _errors "No public headers found under include/arcx/")
endif()
foreach(_h IN LISTS _pub_headers)
    file(READ "${_h}" _raw)
    _arcx_strip_c_comments("${_raw}" _code)
    if(_code MATCHES "coord_internal\\.h|platform\\.h")
        list(APPEND _errors "${_h}: public header leaks private internal header")
    endif()
endforeach()

# 5. Confirm zero assert() in coord_*.c (must use runtime -DNDEBUG-safe checks)
set(_coord_c_files
    "${_coord_dir}/coord_state.c"
    "${_coord_dir}/coord_shutdown.c"
    "${_coord_dir}/coord_waiter.c"
)
foreach(_f IN LISTS _coord_c_files)
    if(EXISTS "${_f}")
        file(READ "${_f}" _raw)
        _arcx_strip_c_comments("${_raw}" _code)
        if(_code MATCHES "(^|[^A-Za-z0-9_])assert[ \t\r\n]*\\(")
            list(APPEND _errors "${_f}: assert() forbidden in Coordinator production code (stripped under -DNDEBUG)")
        endif()
    endif()
endforeach()

# 6. Confirm libarcx.map remains exact 30 exported symbols
# Replace ';' before REGEX MATCHALL so CMake does not split matches on list separators.
file(READ "${ARCX_SOURCE_DIR}/src/libarcx/libarcx.map" _map)
_arcx_strip_c_comments("${_map}" _map_clean)
string(REPLACE ";" " __ARCX_SEMI__" _map_nosemi "${_map_clean}")
string(REGEX MATCHALL "arcx_[a-z0-9_]+[ \t]*__ARCX_SEMI__" _syms "${_map_nosemi}")
list(LENGTH _syms _sym_count)
if(NOT _sym_count EQUAL 30)
    list(APPEND _errors "src/libarcx/libarcx.map: expected 30 symbols, found ${_sym_count}")
endif()

if(_errors)
    foreach(_e IN LISTS _errors)
        message(SEND_ERROR "T_SYNC_12_AUDIT_FAIL: ${_e}")
    endforeach()
    message(FATAL_ERROR "T-SYNC-12 static audit failed")
endif()

message(STATUS "T_SYNC_12_STATIC_AUDIT=PASS (files=4, pub_headers=${_pub_count}, map_symbols=${_sym_count})")
