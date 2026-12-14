# Dependency policy boundary (ADR-0003, P1-01A, P1-02B TASK-01, P1-03-01)
# Strictly zero silent network downloads during configure/build.

set(ARCX_DEPENDENCY_MODE "SYSTEM" CACHE STRING "Dependency linkage mode: SYSTEM or PORTABLE")
set_property(CACHE ARCX_DEPENDENCY_MODE PROPERTY STRINGS SYSTEM PORTABLE)

if(NOT ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM" AND NOT ARCX_DEPENDENCY_MODE STREQUAL "PORTABLE")
    message(FATAL_ERROR "Unsupported ARCX_DEPENDENCY_MODE='${ARCX_DEPENDENCY_MODE}'. Expected SYSTEM or PORTABLE.")
endif()

option(ARCX_ENABLE_LIBARCHIVE "Enable libarchive 3.8.11 dependency integration (P1-03-01)" OFF)
option(ARCX_ENABLE_UTF8PROC   "Enable utf8proc 2.12.0 Unicode collision dependency (required for P1-02B)" ON)
option(ARCX_ENABLE_ZLIB       "Enable standalone zlib integrity helper discovery (deferred to Phase 2)" OFF)

set(ARCX_UTF8PROC_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/utf8proc"
    CACHE PATH "Offline verified utf8proc 2.12.0 source directory for PORTABLE mode")

set(ARCX_UTF8PROC_EXPECTED_SHA256 "a393fbef160835fb315bc3e91ba8d86f7a73a7cec9e6198b6c60b848b498bfeb")
set(ARCX_UTF8PROC_MIN_VERSION "2.12.0")
set(ARCX_LIBARCHIVE_EXPECTED_NUM "3008011")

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

function(_arcx_parse_libarchive_version header_path out_num_var)
    if(NOT EXISTS "${header_path}")
        message(FATAL_ERROR "Missing archive.h at '${header_path}'.")
    endif()
    file(STRINGS "${header_path}" _num_line REGEX "^[ \t]*#[ \t]*define[ \t]+ARCHIVE_VERSION_NUMBER[ \t]+[0-9]+")
    string(REGEX REPLACE ".*ARCHIVE_VERSION_NUMBER[ \t]+([0-9]+).*" "\\1" _num "${_num_line}")
    if(NOT _num MATCHES "^[0-9]+$")
        message(FATAL_ERROR "Failed to parse ARCHIVE_VERSION_NUMBER from '${header_path}'.")
    endif()
    set(${out_num_var} "${_num}" PARENT_SCOPE)
endfunction()

function(_arcx_configure_libarchive_portable)
    if(WIN32)
        if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
            set(_def_prefix "${CMAKE_CURRENT_SOURCE_DIR}/third_party/staged/win-msvc")
            set(_exp_tc "win-msvc")
        elseif(CMAKE_C_COMPILER_ID STREQUAL "Clang")
            set(_def_prefix "${CMAKE_CURRENT_SOURCE_DIR}/third_party/staged/win-clang")
            set(_exp_tc "win-clang")
        else()
            message(FATAL_ERROR "Unsupported Windows compiler '${CMAKE_C_COMPILER_ID}' for PORTABLE libarchive.")
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
            set(_def_prefix "${CMAKE_CURRENT_SOURCE_DIR}/third_party/staged/linux-gcc")
            set(_exp_tc "linux-gcc")
        elseif(CMAKE_C_COMPILER_ID STREQUAL "Clang")
            set(_def_prefix "${CMAKE_CURRENT_SOURCE_DIR}/third_party/staged/linux-clang")
            set(_exp_tc "linux-clang")
        else()
            message(FATAL_ERROR "Unsupported Linux compiler '${CMAKE_C_COMPILER_ID}' for PORTABLE libarchive.")
        endif()
    else()
        message(FATAL_ERROR "Unsupported platform '${CMAKE_SYSTEM_NAME}' for PORTABLE libarchive.")
    endif()

    set(ARCX_ARCHIVE_PREFIX "${_def_prefix}" CACHE PATH "Offline staged prefix for libarchive 3.8.11 static dependencies")
    set(_prefix "${ARCX_ARCHIVE_PREFIX}")
    set(_manifest "${_prefix}/.arcx_deps_manifest.sha256")
    set(_prov_file "${_prefix}/.arcx_deps_provenance.json")

    if(NOT EXISTS "${_manifest}" OR NOT EXISTS "${_prov_file}")
        message(FATAL_ERROR
            "Missing offline verified libarchive staged prefix at '${_prefix}'.\n"
            "CMake configure never downloads or compiles dependencies implicitly.\n"
            "Run scripts/prepare_archive_deps.sh (Linux) or scripts/prepare_archive_deps.ps1 (Windows) first."
        )
    endif()

    file(READ "${_prov_file}" _prov_json)
    string(JSON _prov_tc GET "${_prov_json}" "toolchain")
    string(JSON _prov_la_num GET "${_prov_json}" "libarchive_version_number")
    string(JSON _prov_en_bz2 GET "${_prov_json}" "enable_bzip2")

    if(NOT _prov_tc STREQUAL "${_exp_tc}")
        message(FATAL_ERROR
            "Toolchain prefix cross-contamination detected!\n"
            "Current compiler expects staged toolchain '${_exp_tc}', but '${_prov_file}' belongs to '${_prov_tc}'."
        )
    endif()
    if(NOT _prov_la_num EQUAL ARCX_LIBARCHIVE_EXPECTED_NUM)
        message(FATAL_ERROR "Provenance libarchive_version_number mismatch: got '${_prov_la_num}', expected '${ARCX_LIBARCHIVE_EXPECTED_NUM}'.")
    endif()

    # Verify per-file SHA-256 of EVERY staged header and static library at configure time
    file(STRINGS "${_manifest}" _manifest_lines)
    if(NOT _manifest_lines)
        message(FATAL_ERROR "Empty staged manifest '${_manifest}'.")
    endif()
    set(_verified_rels "")
    foreach(_mline IN LISTS _manifest_lines)
        string(STRIP "${_mline}" _mline)
        if(_mline STREQUAL "")
            continue()
        endif()
        if(NOT _mline MATCHES "^([0-9a-fA-F]+)[ \t]+(.+)$")
            message(FATAL_ERROR "Malformed SHA-256 manifest line in '${_manifest}': '${_mline}'")
        endif()
        string(TOLOWER "${CMAKE_MATCH_1}" _exp_sha)
        set(_rel "${CMAKE_MATCH_2}")
        string(LENGTH "${_exp_sha}" _sha_len)
        if(NOT _sha_len EQUAL 64)
            message(FATAL_ERROR "Invalid SHA-256 length (${_sha_len}) in '${_manifest}': '${_mline}'")
        endif()
        set(_abs "${_prefix}/${_rel}")
        if(NOT EXISTS "${_abs}")
            message(FATAL_ERROR "Staged dependency file missing: '${_abs}' (listed in '${_manifest}').")
        endif()
        file(SHA256 "${_abs}" _act_sha)
        string(TOLOWER "${_act_sha}" _act_sha)
        if(NOT _act_sha STREQUAL "${_exp_sha}")
            message(FATAL_ERROR
                "Staged dependency SHA-256 integrity mismatch for '${_abs}'!\n"
                "Expected: ${_exp_sha}\nActual:   ${_act_sha}"
            )
        endif()
        list(APPEND _verified_rels "${_rel}")
    endforeach()

    foreach(_req_hdr include/archive.h include/archive_entry.h include/zlib.h include/zconf.h include/zstd.h include/lzma.h include/lz4.h)
        if(NOT "${_req_hdr}" IN_LIST _verified_rels)
            message(FATAL_ERROR "Required header '${_req_hdr}' was not covered by verified staged manifest '${_manifest}'.")
        endif()
    endforeach()

    _arcx_parse_libarchive_version("${_prefix}/include/archive.h" _hdr_ver)
    if(NOT _hdr_ver STREQUAL "${ARCX_LIBARCHIVE_EXPECTED_NUM}")
        message(FATAL_ERROR "Staged archive.h version mismatch: expected ${ARCX_LIBARCHIVE_EXPECTED_NUM}, got ${_hdr_ver}.")
    endif()

    string(JSON _lib_la   GET "${_prov_json}" "libs" "libarchive")
    string(JSON _lib_zlib GET "${_prov_json}" "libs" "zlib")
    string(JSON _lib_zstd GET "${_prov_json}" "libs" "zstd")
    string(JSON _lib_lzma GET "${_prov_json}" "libs" "lzma")
    string(JSON _lib_lz4  GET "${_prov_json}" "libs" "lz4")

    foreach(_req_lib IN ITEMS "${_lib_la}" "${_lib_zlib}" "${_lib_zstd}" "${_lib_lzma}" "${_lib_lz4}")
        if(NOT "${_req_lib}" IN_LIST _verified_rels)
            message(FATAL_ERROR "Required static archive '${_req_lib}' not verified in '${_manifest}'.")
        endif()
    endforeach()

    add_library(Arcx::ZlibStatic STATIC IMPORTED GLOBAL)
    set_target_properties(Arcx::ZlibStatic PROPERTIES
        IMPORTED_LOCATION "${_prefix}/${_lib_zlib}"
        INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
    )

    add_library(Arcx::ZstdStatic STATIC IMPORTED GLOBAL)
    set_target_properties(Arcx::ZstdStatic PROPERTIES
        IMPORTED_LOCATION "${_prefix}/${_lib_zstd}"
        INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
    )

    add_library(Arcx::LzmaStatic STATIC IMPORTED GLOBAL)
    set_target_properties(Arcx::LzmaStatic PROPERTIES
        IMPORTED_LOCATION "${_prefix}/${_lib_lzma}"
        INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
    )

    add_library(Arcx::Lz4Static STATIC IMPORTED GLOBAL)
    set_target_properties(Arcx::Lz4Static PROPERTIES
        IMPORTED_LOCATION "${_prefix}/${_lib_lz4}"
        INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
    )

    set(_la_deps
        Arcx::ZstdStatic
        Arcx::LzmaStatic
        Arcx::Lz4Static
    )

    if(_prov_en_bz2)
        string(JSON _lib_bz2 GET "${_prov_json}" "libs" "bzip2")
        if(NOT "${_lib_bz2}" IN_LIST _verified_rels OR NOT "include/bzlib.h" IN_LIST _verified_rels)
            message(FATAL_ERROR "bzip2 enabled in provenance but missing from SHA-256 verified manifest '${_manifest}'.")
        endif()
        add_library(Arcx::BZip2Static STATIC IMPORTED GLOBAL)
        set_target_properties(Arcx::BZip2Static PROPERTIES
            IMPORTED_LOCATION "${_prefix}/${_lib_bz2}"
            INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
        )
        list(APPEND _la_deps Arcx::BZip2Static)
        set(ARCX_LIBARCHIVE_HAS_BZIP2 ON PARENT_SCOPE)
    else()
        set(ARCX_LIBARCHIVE_HAS_BZIP2 OFF PARENT_SCOPE)
    endif()

    list(APPEND _la_deps Arcx::ZlibStatic)
    if(WIN32)
        list(APPEND _la_deps bcrypt)
    else()
        list(APPEND _la_deps Threads::Threads)
    endif()

    add_library(Arcx::LibArchive STATIC IMPORTED GLOBAL)
    set_target_properties(Arcx::LibArchive PROPERTIES
        IMPORTED_LOCATION "${_prefix}/${_lib_la}"
        INTERFACE_INCLUDE_DIRECTORIES "${_prefix}/include"
        INTERFACE_COMPILE_DEFINITIONS "LIBARCHIVE_STATIC"
        INTERFACE_LINK_LIBRARIES "${_la_deps}"
    )

    list(LENGTH _verified_rels _verified_count)
    message(STATUS
        "ARCX deps [libarchive]: PORTABLE offline SHA-256 verified "
        "(tc=${_prov_tc}, ver=${_hdr_ver}, files=${_verified_count}, "
        "lib=${_lib_la}, zlib=${_lib_zlib}, bzip2=${_prov_en_bz2})"
    )
    set(ARCX_LIBARCHIVE_BACKEND_KIND "PORTABLE" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_INC_DIR "${_prefix}/include" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_PREFIX_DIR "${_prefix}" PARENT_SCOPE)
endfunction()

function(_arcx_configure_libarchive_system)
    if(WIN32)
        message(FATAL_ERROR
            "ARCX_DEPENDENCY_MODE=SYSTEM with ARCX_ENABLE_LIBARCHIVE=ON is UNSUPPORTED on Windows.\n"
            "Run scripts/prepare_archive_deps.ps1 and configure with -DARCX_DEPENDENCY_MODE=PORTABLE."
        )
    endif()

    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(ARCX_LA_PKG QUIET libarchive)
    endif()

    find_path(ARCX_LIBARCHIVE_INCLUDE_DIR
        NAMES archive.h
        HINTS ${ARCX_LA_PKG_INCLUDE_DIRS}
    )
    find_library(ARCX_LIBARCHIVE_LIBRARY
        NAMES archive
        HINTS ${ARCX_LA_PKG_LIBRARY_DIRS}
    )

    if(NOT ARCX_LIBARCHIVE_INCLUDE_DIR OR NOT ARCX_LIBARCHIVE_LIBRARY)
        message(FATAL_ERROR
            "ARCX_ENABLE_LIBARCHIVE=ON in SYSTEM mode, but offline system libarchive was not found.\n"
            "Install system libarchive dev package or run scripts/prepare_archive_deps.sh with -DARCX_DEPENDENCY_MODE=PORTABLE."
        )
    endif()

    _arcx_parse_libarchive_version("${ARCX_LIBARCHIVE_INCLUDE_DIR}/archive.h" _sys_la_num)
    if(_sys_la_num LESS 3007000)
        message(FATAL_ERROR "System libarchive version ${_sys_la_num} at '${ARCX_LIBARCHIVE_INCLUDE_DIR}' is too old (minimum 3007000).")
    endif()

    add_library(Arcx::LibArchive UNKNOWN IMPORTED GLOBAL)
    set_target_properties(Arcx::LibArchive PROPERTIES
        IMPORTED_LOCATION "${ARCX_LIBARCHIVE_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${ARCX_LIBARCHIVE_INCLUDE_DIR}"
    )

    if(NOT _sys_la_num STREQUAL "${ARCX_LIBARCHIVE_EXPECTED_NUM}")
        message(STATUS
            "ARCX deps [libarchive]: SYSTEM offline discovered "
            "(ver=${_sys_la_num} != verified ${ARCX_LIBARCHIVE_EXPECTED_NUM}, "
            "inc=${ARCX_LIBARCHIVE_INCLUDE_DIR}, lib=${ARCX_LIBARCHIVE_LIBRARY})"
        )
    else()
        message(STATUS
            "ARCX deps [libarchive]: SYSTEM offline verified "
            "(ver=${_sys_la_num}, inc=${ARCX_LIBARCHIVE_INCLUDE_DIR}, lib=${ARCX_LIBARCHIVE_LIBRARY})"
        )
    endif()
    set(ARCX_LIBARCHIVE_BACKEND_KIND "SYSTEM" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_INC_DIR "${ARCX_LIBARCHIVE_INCLUDE_DIR}" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_PREFIX_DIR "" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_HAS_BZIP2 OFF PARENT_SCOPE)
endfunction()

function(arcx_configure_dependencies)
    if(DEFINED FETCHCONTENT_FULLY_DISCONNECTED AND NOT FETCHCONTENT_FULLY_DISCONNECTED)
        message(FATAL_ERROR "Network FetchContent is forbidden by ARCX dependency policy.")
    endif()

    if(ARCX_ENABLE_LIBARCHIVE AND WIN32 AND ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM")
        _arcx_configure_libarchive_system()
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

    set(ARCX_LIBARCHIVE_BACKEND_KIND "NONE" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_INC_DIR "" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_PREFIX_DIR "" PARENT_SCOPE)
    set(ARCX_LIBARCHIVE_HAS_BZIP2 OFF PARENT_SCOPE)

    if(ARCX_ENABLE_LIBARCHIVE)
        if(ARCX_DEPENDENCY_MODE STREQUAL "PORTABLE")
            _arcx_configure_libarchive_portable()
            set(ARCX_LIBARCHIVE_BACKEND_KIND "${ARCX_LIBARCHIVE_BACKEND_KIND}" PARENT_SCOPE)
            set(ARCX_LIBARCHIVE_INC_DIR "${ARCX_LIBARCHIVE_INC_DIR}" PARENT_SCOPE)
            set(ARCX_LIBARCHIVE_PREFIX_DIR "${ARCX_LIBARCHIVE_PREFIX_DIR}" PARENT_SCOPE)
            set(ARCX_LIBARCHIVE_HAS_BZIP2 "${ARCX_LIBARCHIVE_HAS_BZIP2}" PARENT_SCOPE)
        else()
            _arcx_configure_libarchive_system()
            set(ARCX_LIBARCHIVE_BACKEND_KIND "${ARCX_LIBARCHIVE_BACKEND_KIND}" PARENT_SCOPE)
            set(ARCX_LIBARCHIVE_INC_DIR "${ARCX_LIBARCHIVE_INC_DIR}" PARENT_SCOPE)
            set(ARCX_LIBARCHIVE_PREFIX_DIR "${ARCX_LIBARCHIVE_PREFIX_DIR}" PARENT_SCOPE)
            set(ARCX_LIBARCHIVE_HAS_BZIP2 "${ARCX_LIBARCHIVE_HAS_BZIP2}" PARENT_SCOPE)
        endif()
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

function(arcx_link_libarchive target_name)
    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR "arcx_link_libarchive: unknown target '${target_name}'")
    endif()
    if(NOT TARGET Arcx::LibArchive)
        message(FATAL_ERROR "arcx_link_libarchive called when ARCX_ENABLE_LIBARCHIVE=OFF.")
    endif()
    target_link_libraries("${target_name}" PRIVATE Arcx::LibArchive)
endfunction()
