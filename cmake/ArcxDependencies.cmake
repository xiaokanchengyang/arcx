# Dependency policy boundary (ADR-0003 & P1-01A TASK-05)
# Strictly zero silent network downloads during configure/build.

set(ARCX_DEPENDENCY_MODE "SYSTEM" CACHE STRING "Dependency linkage mode: SYSTEM or PORTABLE")
set_property(CACHE ARCX_DEPENDENCY_MODE PROPERTY STRINGS SYSTEM PORTABLE)

if(NOT ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM" AND NOT ARCX_DEPENDENCY_MODE STREQUAL "PORTABLE")
    message(FATAL_ERROR "Unsupported ARCX_DEPENDENCY_MODE='${ARCX_DEPENDENCY_MODE}'. Expected SYSTEM or PORTABLE.")
endif()

option(ARCX_ENABLE_LIBARCHIVE "Enable libarchive backend discovery (deferred to P1-03)" OFF)
option(ARCX_ENABLE_UTF8PROC   "Enable utf8proc Unicode collision dependency (deferred to P1-02)" OFF)
option(ARCX_ENABLE_ZLIB       "Enable zlib integrity helper discovery (deferred to Phase 2)" OFF)

function(arcx_configure_dependencies)
    if(DEFINED FETCHCONTENT_FULLY_DISCONNECTED AND NOT FETCHCONTENT_FULLY_DISCONNECTED)
        message(FATAL_ERROR "Network FetchContent is forbidden by ARCX dependency policy.")
    endif()

    if(NOT ARCX_ENABLE_LIBARCHIVE AND NOT ARCX_ENABLE_UTF8PROC AND NOT ARCX_ENABLE_ZLIB)
        message(STATUS "ARCX deps [P1-01A]: mode=${ARCX_DEPENDENCY_MODE} (third-party discovery deferred to P1-02/P1-03; offline enforced)")
        return()
    endif()

    if(WIN32)
        message(FATAL_ERROR "Third-party dependency acquisition on Windows is deferred to P1-02/P1-03 (TO_VALIDATE).")
    endif()

    find_package(PkgConfig QUIET)

    if(ARCX_ENABLE_LIBARCHIVE)
        if(ARCX_DEPENDENCY_MODE STREQUAL "SYSTEM")
            find_package(LibArchive QUIET)
            if(NOT LibArchive_FOUND AND PKG_CONFIG_FOUND)
                pkg_check_modules(ARCX_LIBARCHIVE QUIET IMPORTED_TARGET libarchive)
            endif()
            if(NOT LibArchive_FOUND AND NOT TARGET PkgConfig::ARCX_LIBARCHIVE)
                message(FATAL_ERROR "ARCX_ENABLE_LIBARCHIVE=ON in SYSTEM mode, but libarchive was not found offline.")
            endif()
        else()
            message(FATAL_ERROR "PORTABLE libarchive bundling is deferred to later milestones.")
        endif()
    endif()

    if(ARCX_ENABLE_UTF8PROC)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(ARCX_UTF8PROC QUIET IMPORTED_TARGET libutf8proc)
        endif()
        if(NOT TARGET PkgConfig::ARCX_UTF8PROC)
            message(FATAL_ERROR "ARCX_ENABLE_UTF8PROC=ON requested, but libutf8proc was not found offline.")
        endif()
    endif()

    if(ARCX_ENABLE_ZLIB)
        find_package(ZLIB REQUIRED)
    endif()
endfunction()
