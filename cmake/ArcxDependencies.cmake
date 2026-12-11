# Dependency policy boundary (ADR-0003, P1-01A, P1-02B TASK-01)
# Strictly zero silent network downloads during configure/build.

set(ARCX_DEPENDENCY_MODE "SYSTEM" CACHE STRING "Dependency linkage mode: SYSTEM or PORTABLE")
set_property(CACHE ARCX_DEPENDENCY_MODE PROPERTY STRINGS SYSTEM PORTABLE)

if(NOT ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM" AND NOT ARCX_DEPENDENCY_MODE STREQUAL "PORTABLE")
    message(FATAL_ERROR "Unsupported ARCX_DEPENDENCY_MODE='${ARCX_DEPENDENCY_MODE}'. Expected SYSTEM or PORTABLE.")
endif()

option(ARCX_ENABLE_LIBARCHIVE "Enable libarchive backend discovery (deferred to P1-03)" OFF)
option(ARCX_ENABLE_UTF8PROC   "Enable utf8proc 2.12.0 Unicode collision dependency (required for P1-02B)" ON)
option(ARCX_ENABLE_ZLIB       "Enable zlib integrity helper discovery (deferred to Phase 2)" OFF)

set(ARCX_UTF8PROC_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/utf8proc"
    CACHE PATH "Offline verified utf8proc 2.12.0 source directory for PORTABLE mode")

set(ARCX_UTF8PROC_EXPECTED_SHA256 "a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb")
set(ARCX_UTF8PROC_MIN_VERSION "2.12.0")

function(_arcx_parse_utf8proc_version header_path out_ver_var)
    if(NOT EXISTS "${header_path}")
        message(FATAL_ERROR "Missing utf8proc.h at '${header_path}'.")
    endif()
    file(STRINGS "${header_path}" _maj_line REGEX "^[ \t]*#[ \t]*define[ \t]+UTF8PROC_VERSION_MAJOR[ \t]+[0-9]+")
    file(STRINGS "${header_path}" _min_line REGEX "^[ \t]*#[ \t]*define[ \t]+UTF8PROC_VERSION_MINOR[ \t]+[0-9]+")
    file(STRINGS "${header_path}" _pat_line REGEX "^[ \t]*#[ \t]*define[ \t]+UTF8PROC_VERSION_PATCH[ \t]+[0-9]+")
    string(REGEX REPLACE ".*UTF8PROC_VERSION_MAJOR[ \t]+([0-9]+).*" "\\1" _maj "${_maj_line}")
    string(REGEX REPLACE ".*UTF8PROC_VERSION_MINOR[ \t]+([0-9]+).*" "\\1" _min "${_min_line}")
    string(REGEX REPLACE ".*UTF8PROC_VERSION_PATCH[ \t]+([0-9]+).*" "\\1" _pat "${_pat_line}")
    if(NOT _maj MATCHES "^[0-9]+$" OR NOT _min MATCHES "^[0-9]+$" OR NOT _pat MATCHES "^[0-9]+$")
        message(FATAL_ERROR "Failed to parse UTF8PROC_VERSION_* macros from '${header_path}'.")
    endif()
    set(${out_ver_var} "${_maj}.${_min}.${_pat}" PARENT_SCOPE)
endfunction()

function(arcx_configure_dependencies)
    if(DEFINED FETCHCONTENT_FULLY_DISCONNECTED AND NOT FETCHCONTENT_FULLY_DISCONNECTED)
        message(FATAL_ERROR "Network FetchContent is forbidden by ARCX dependency policy.")
    endif()

    if(NOT ARCX_ENABLE_UTF8PROC)
        message(FATAL_ERROR "ARCX_ENABLE_UTF8PROC=ON is required in P1-02B+ (Path Engine depends on utf8proc 2.12.0).")
    endif()

    set(ARCX_UTF8PROC_BACKEND_KIND "NONE" PARENT_SCOPE)
    set(ARCX_UTF8PROC_INC_DIR "" PARENT_SCOPE)
    set(ARCX_UTF8PROC_LINK_LIB "" PARENT_SCOPE)
    set(ARCX_UTF8PROC_PORTABLE_STATIC OFF PARENT_SCOPE)

    if(ARCX_ENABLE_UTF8PROC)
        if(WIN32 AND ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM")
            message(FATAL_ERROR
                "ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_UTF8PROC=ON is UNSUPPORTED on Windows.\n"
                "Run scripts/prepare_utf8proc.ps1 and configure with -DARCX_DEPENDENCY_MODE=PORTABLE."
            )
        endif()

        if(ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM")
            find_package(PkgConfig QUIET)
            if(PKG_CONFIG_FOUND)
                pkg_check_modules(ARCX_UTF8PROC_PKG QUIET libutf8proc)
            endif()

            find_path(ARCX_UTF8PROC_INCLUDE_DIR
                NAMES utf8proc.h
                HINTS ${ARCX_UTF8PROC_PKG_INCLUDE_DIRS}
            )
            find_library(ARCX_UTF8PROC_LIBRARY
                NAMES utf8proc
                HINTS ${ARCX_UTF8PROC_PKG_LIBRARY_DIRS}
            )

            if(NOT ARCX_UTF8PROC_INCLUDE_DIR OR NOT ARCX_UTF8PROC_LIBRARY)
                message(FATAL_ERROR
                    "ARCX_ENABLE_UTF8PROC=ON in SYSTEM mode, but libutf8proc >= ${ARCX_UTF8PROC_MIN_VERSION} was not found offline.\n"
                    "Install system libutf8proc >= ${ARCX_UTF8PROC_MIN_VERSION} or run scripts/prepare_utf8proc.sh and configure with -DARCX_DEPENDENCY_MODE=PORTABLE."
                )
            endif()

            _arcx_parse_utf8proc_version("${ARCX_UTF8PROC_INCLUDE_DIR}/utf8proc.h" _sys_ver)
            if(_sys_ver VERSION_LESS "${ARCX_UTF8PROC_MIN_VERSION}" OR NOT (_sys_ver VERSION_LESS "3.0.0"))
                message(FATAL_ERROR
                    "Incompatible system utf8proc version '${_sys_ver}' found at '${ARCX_UTF8PROC_INCLUDE_DIR}'.\n"
                    "Required >= ${ARCX_UTF8PROC_MIN_VERSION} and < 3.0.0 (Unicode 18.0.0 behavior compatibility).\n"
                    "Run scripts/prepare_utf8proc.sh and configure with -DARCX_DEPENDENCY_MODE=PORTABLE."
                )
            endif()

            message(STATUS "ARCX deps [utf8proc]: SYSTEM mode verified (${_sys_ver}, inc=${ARCX_UTF8PROC_INCLUDE_DIR}, lib=${ARCX_UTF8PROC_LIBRARY})")
            set(ARCX_UTF8PROC_BACKEND_KIND "SYSTEM" PARENT_SCOPE)
            set(ARCX_UTF8PROC_INC_DIR "${ARCX_UTF8PROC_INCLUDE_DIR}" PARENT_SCOPE)
            set(ARCX_UTF8PROC_LINK_LIB "${ARCX_UTF8PROC_LIBRARY}" PARENT_SCOPE)
        else()
            set(_src "${ARCX_UTF8PROC_SOURCE_DIR}")
            foreach(_req utf8proc.h utf8proc.c utf8proc_data.c LICENSE.md .arcx_utf8proc.stamp)
                if(NOT EXISTS "${_src}/${_req}")
                    message(FATAL_ERROR
                        "PORTABLE utf8proc missing required file '${_src}/${_req}'.\n"
                        "CMake configure never downloads dependencies; run scripts/prepare_utf8proc.sh (Linux) or scripts/prepare_utf8proc.ps1 (Windows) first."
                    )
                endif()
            endforeach()

            file(READ "${_src}/.arcx_utf8proc.stamp" _stamp_val)
            string(STRIP "${_stamp_val}" _stamp_val)
            string(TOLOWER "${_stamp_val}" _stamp_val)
            if(NOT _stamp_val STREQUAL "${ARCX_UTF8PROC_EXPECTED_SHA256}")
                message(FATAL_ERROR
                    "PORTABLE utf8proc SHA-256 stamp mismatch at '${_src}/.arcx_utf8proc.stamp' (got '${_stamp_val}', expected '${ARCX_UTF8PROC_EXPECTED_SHA256}').\n"
                    "Re-run scripts/prepare_utf8proc.sh / prepare_utf8proc.ps1."
                )
            endif()

            # Do NOT trust .arcx_utf8proc.stamp alone: verify exact per-file SHA-256 of extracted source tree
            set(_arcx_utf8proc_file_hashes
                "utf8proc.h=08da85e820efaa3613500946c26b2dc427a07f76001ed7c16bc90f298b814c35"
                "utf8proc.c=f38438eb986ba7eedad0f2e820a70fae1aaf05197364ba0381a5e84775099ef8"
                "utf8proc_data.c=b4911d4162d216afa612317a9b981851e15d672f4d93b25f3a1eb986f8c0aedb"
                "LICENSE.md=3b510150d34f248a221bb88e1d811238d6c6c18b51231822c42974c39bb07256"
            )
            foreach(_fh_pair IN LISTS _arcx_utf8proc_file_hashes)
                string(REPLACE "=" ";" _fh_parts "${_fh_pair}")
                list(GET _fh_parts 0 _fh_name)
                list(GET _fh_parts 1 _fh_expected)
                file(SHA256 "${_src}/${_fh_name}" _fh_actual)
                string(TOLOWER "${_fh_actual}" _fh_actual)
                if(NOT _fh_actual STREQUAL "${_fh_expected}")
                    message(FATAL_ERROR
                        "PORTABLE utf8proc source integrity SHA-256 mismatch for '${_src}/${_fh_name}'!\n"
                        "Expected: ${_fh_expected}\nActual:   ${_fh_actual}\n"
                        "Do not modify vendored utf8proc source files; re-run scripts/prepare_utf8proc.sh / prepare_utf8proc.ps1."
                    )
                endif()
            endforeach()

            _arcx_parse_utf8proc_version("${_src}/utf8proc.h" _port_ver)
            if(NOT _port_ver STREQUAL "2.12.0")
                message(FATAL_ERROR "Expected PORTABLE utf8proc 2.12.0 at '${_src}', got '${_port_ver}'.")
            endif()

            add_library(arcx_utf8proc_obj OBJECT "${_src}/utf8proc.c")
            set_target_properties(arcx_utf8proc_obj PROPERTIES
                C_VISIBILITY_PRESET hidden
                VISIBILITY_INLINES_HIDDEN ON
                POSITION_INDEPENDENT_CODE ON
            )
            target_include_directories(arcx_utf8proc_obj PRIVATE "${_src}")
            target_compile_definitions(arcx_utf8proc_obj PRIVATE UTF8PROC_STATIC)
            if(CMAKE_C_COMPILER_ID STREQUAL "MSVC" OR CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
                target_compile_options(arcx_utf8proc_obj PRIVATE /W0 /utf-8)
            else()
                target_compile_options(arcx_utf8proc_obj PRIVATE -Wall -Wextra -Wpedantic)
            endif()
            arcx_apply_sanitizers(arcx_utf8proc_obj)

            message(STATUS "ARCX deps [utf8proc]: PORTABLE offline verified (2.12.0, Unicode 18.0.0, UTF8PROC_STATIC, dir=${_src})")
            set(ARCX_UTF8PROC_BACKEND_KIND "PORTABLE" PARENT_SCOPE)
            set(ARCX_UTF8PROC_INC_DIR "${_src}" PARENT_SCOPE)
            set(ARCX_UTF8PROC_PORTABLE_STATIC ON PARENT_SCOPE)
        endif()
    endif()

    if(ARCX_ENABLE_LIBARCHIVE)
        message(FATAL_ERROR "ARCX_ENABLE_LIBARCHIVE is deferred to P1-03.")
    endif()

    if(ARCX_ENABLE_ZLIB)
        message(FATAL_ERROR "ARCX_ENABLE_ZLIB is deferred to Phase 2.")
    endif()
endfunction()

function(arcx_link_utf8proc target_name)
    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR "arcx_link_utf8proc: unknown target '${target_name}'")
    endif()
    target_include_directories("${target_name}" PRIVATE "${ARCX_UTF8PROC_INC_DIR}")
    if(ARCX_UTF8PROC_PORTABLE_STATIC)
        target_compile_definitions("${target_name}" PRIVATE UTF8PROC_STATIC)
        target_sources("${target_name}" PRIVATE $<TARGET_OBJECTS:arcx_utf8proc_obj>)
    else()
        target_link_libraries("${target_name}" PRIVATE "${ARCX_UTF8PROC_LINK_LIB}")
    endif()
endfunction()
