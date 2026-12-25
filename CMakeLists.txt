cmake_minimum_required(VERSION 3.20)

project(arcx VERSION 0.1.0 LANGUAGES C)

# Enforce strict C11 with compiler extensions disabled
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Never auto-export all symbols via implicit .def scanning on Windows
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS OFF)

set(ARCX_VERSION_FULL "0.1.0-dev")
set(ARCX_API_FROZEN 0)

option(ARCX_BUILD_SHARED "Build shared library target (arcx::libarcx_shared)" ON)
option(ARCX_BUILD_STATIC "Build static library target (arcx::libarcx_static)" ON)
option(ARCX_BUILD_CLI    "Build minimal CLI skeleton (arcx::cli)" ON)
option(ARCX_BUILD_TESTS  "Build P1-01A build/version smoke tests" ON)
option(ARCX_WARNINGS_AS_ERRORS "Treat compiler warnings as errors (-Werror / /WX)" ON)

if(NOT ARCX_BUILD_SHARED AND NOT ARCX_BUILD_STATIC)
    message(FATAL_ERROR "At least one of ARCX_BUILD_SHARED or ARCX_BUILD_STATIC must be ON.")
endif()

if(ARCX_BUILD_SHARED)
    set(_arcx_default_init "SHARED")
else()
    set(_arcx_default_init "STATIC")
endif()

set(ARCX_DEFAULT_LIB_TYPE "${_arcx_default_init}" CACHE STRING "Default library flavor aliased by arcx::libarcx: SHARED or STATIC")
set_property(CACHE ARCX_DEFAULT_LIB_TYPE PROPERTY STRINGS SHARED STATIC)

if(ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED" AND NOT ARCX_BUILD_SHARED)
    set(ARCX_DEFAULT_LIB_TYPE "STATIC" CACHE STRING "Default library flavor aliased by arcx::libarcx: SHARED or STATIC" FORCE)
elseif(ARCX_DEFAULT_LIB_TYPE STREQUAL "STATIC" AND NOT ARCX_BUILD_STATIC)
    set(ARCX_DEFAULT_LIB_TYPE "SHARED" CACHE STRING "Default library flavor aliased by arcx::libarcx: SHARED or STATIC" FORCE)
elseif(NOT ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED" AND NOT ARCX_DEFAULT_LIB_TYPE STREQUAL "STATIC")
    message(FATAL_ERROR "Unsupported ARCX_DEFAULT_LIB_TYPE='${ARCX_DEFAULT_LIB_TYPE}'. Expected SHARED or STATIC.")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(ArcxCompilerWarnings)
include(ArcxSanitizers)
include(ArcxDependencies)

arcx_configure_dependencies()

if(NOT WIN32)
    find_package(Threads REQUIRED)
endif()

set(ARCX_LIB_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/core/version.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/core/error.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/core/context.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/core/json_writer.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/path/arcx_path.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/path/collision_key.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/coord/coord_state.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/coord/coord_shutdown.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/coord/coord_waiter.c"
)

if(WIN32)
    list(APPEND ARCX_LIB_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/platform/platform_win32.c"
    )
else()
    list(APPEND ARCX_LIB_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/platform/platform_posix.c"
    )
endif()

set(ARCX_EXPORT_TARGETS "")

if(ARCX_BUILD_SHARED)
    add_library(libarcx_shared SHARED ${ARCX_LIB_SOURCES})
    set_target_properties(libarcx_shared PROPERTIES
        EXPORT_NAME "libarcx_shared"
        OUTPUT_NAME "arcx"
        VERSION "${PROJECT_VERSION}"
        SOVERSION "0.1"
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        WINDOWS_EXPORT_ALL_SYMBOLS OFF
        POSITION_INDEPENDENT_CODE ON
    )
    target_include_directories(libarcx_shared PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_include_directories(libarcx_shared PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx"
    )
    if(NOT WIN32)
        target_link_libraries(libarcx_shared PRIVATE Threads::Threads)
    else()
        target_link_libraries(libarcx_shared PRIVATE bcrypt)
    endif()
    arcx_link_utf8proc(libarcx_shared)
    # ARCX_BUILDING_DLL must stay strictly PRIVATE to shared library compilation
    target_compile_definitions(libarcx_shared PRIVATE ARCX_BUILDING_DLL)
    arcx_apply_warnings(libarcx_shared)
    arcx_apply_sanitizers(libarcx_shared)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(_arcx_map_file "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/libarcx.map")
        target_link_options(libarcx_shared PRIVATE
            "-Wl,--version-script=${_arcx_map_file}"
            "-Wl,--exclude-libs,ALL"
        )
        set_target_properties(libarcx_shared PROPERTIES LINK_DEPENDS "${_arcx_map_file}")
    endif()

    add_library(arcx::libarcx_shared ALIAS libarcx_shared)
    list(APPEND ARCX_EXPORT_TARGETS libarcx_shared)
endif()

if(ARCX_BUILD_STATIC)
    add_library(libarcx_static STATIC ${ARCX_LIB_SOURCES})
    if(WIN32)
        set(_arcx_static_output_name "arcx_static")
    else()
        set(_arcx_static_output_name "arcx")
    endif()
    set_target_properties(libarcx_static PROPERTIES
        EXPORT_NAME "libarcx_static"
        OUTPUT_NAME "${_arcx_static_output_name}"
        C_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
    )
    target_include_directories(libarcx_static PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    )
    target_include_directories(libarcx_static PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx"
    )
    if(NOT WIN32)
        target_link_libraries(libarcx_static PRIVATE Threads::Threads)
    else()
        target_link_libraries(libarcx_static PRIVATE bcrypt)
    endif()
    arcx_link_utf8proc(libarcx_static)
    # ARCX_STATIC MUST propagate PUBLIC so consumers skip __declspec(dllimport)
    target_compile_definitions(libarcx_static PUBLIC ARCX_STATIC)
    arcx_apply_warnings(libarcx_static)
    arcx_apply_sanitizers(libarcx_static)

    add_library(arcx::libarcx_static ALIAS libarcx_static)
    list(APPEND ARCX_EXPORT_TARGETS libarcx_static)
endif()

# In-tree alias ONLY; installed consumers get synthetic arcx::libarcx from arcxConfig.cmake
if(ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED")
    add_library(arcx::libarcx ALIAS libarcx_shared)
else()
    add_library(arcx::libarcx ALIAS libarcx_static)
endif()

if(ARCX_BUILD_CLI)
    add_executable(arcx_cli
        "${CMAKE_CURRENT_SOURCE_DIR}/src/cli/main.c"
    )
    set_target_properties(arcx_cli PROPERTIES
        OUTPUT_NAME "arcx"
    )
    target_link_libraries(arcx_cli PRIVATE arcx::libarcx)
    arcx_apply_warnings(arcx_cli)
    arcx_apply_sanitizers(arcx_cli)
    add_executable(arcx::cli ALIAS arcx_cli)
endif()

if(ARCX_BUILD_TESTS)
    include(CTest)
    enable_testing()

    if(ARCX_BUILD_SHARED)
        add_executable(test_version_shared "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_version_build.c")
        target_link_libraries(test_version_shared PRIVATE arcx::libarcx_shared)
        target_compile_definitions(test_version_shared PRIVATE ARCX_TEST_LINK_MODE="shared")
        arcx_apply_warnings(test_version_shared)
        arcx_apply_sanitizers(test_version_shared)
        add_test(NAME P1_01A_VersionBuildShared COMMAND test_version_shared)
        if(WIN32)
            add_custom_command(TARGET test_version_shared POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:test_version_shared>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:libarcx_shared>"
                    "$<TARGET_FILE_DIR:test_version_shared>/$<TARGET_FILE_NAME:libarcx_shared>"
                VERBATIM
            )
        endif()

        # Uninstalled shared test fixture containing an unexported internal marker symbol
        add_library(test_export_visibility_shared SHARED
            ${ARCX_LIB_SOURCES}
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/hidden_symbol_fixture.c"
        )
        set_target_properties(test_export_visibility_shared PROPERTIES
            OUTPUT_NAME "test_export_visibility"
            C_VISIBILITY_PRESET hidden
            VISIBILITY_INLINES_HIDDEN ON
            WINDOWS_EXPORT_ALL_SYMBOLS OFF
            POSITION_INDEPENDENT_CODE ON
        )
        target_include_directories(test_export_visibility_shared PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx"
        )
        if(NOT WIN32)
            target_link_libraries(test_export_visibility_shared PRIVATE Threads::Threads)
        else()
            target_link_libraries(test_export_visibility_shared PRIVATE bcrypt)
        endif()
        arcx_link_utf8proc(test_export_visibility_shared)
        target_compile_definitions(test_export_visibility_shared PRIVATE ARCX_BUILDING_DLL)
        arcx_apply_warnings(test_export_visibility_shared)
        arcx_apply_sanitizers(test_export_visibility_shared)
        if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
            set(_arcx_fixture_map "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx/libarcx.map")
            target_link_options(test_export_visibility_shared PRIVATE
                "-Wl,--version-script=${_arcx_fixture_map}"
                "-Wl,--exclude-libs,ALL"
            )
            set_target_properties(test_export_visibility_shared PROPERTIES LINK_DEPENDS "${_arcx_fixture_map}")
        endif()
    endif()

    if(ARCX_BUILD_STATIC)
        add_executable(test_version_static "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_version_build.c")
        target_link_libraries(test_version_static PRIVATE arcx::libarcx_static)
        target_compile_definitions(test_version_static PRIVATE ARCX_TEST_LINK_MODE="static")
        arcx_apply_warnings(test_version_static)
        arcx_apply_sanitizers(test_version_static)
        add_test(NAME P1_01A_VersionBuildStatic COMMAND test_version_static)
    endif()

    if(ARCX_BUILD_CLI)
        add_test(NAME P1_01A_CliVersionSkeleton COMMAND arcx_cli --version)
        if(WIN32 AND ARCX_BUILD_SHARED AND ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED")
            add_custom_command(TARGET arcx_cli POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:arcx_cli>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:libarcx_shared>"
                    "$<TARGET_FILE_DIR:arcx_cli>/$<TARGET_FILE_NAME:libarcx_shared>"
                VERBATIM
            )
        endif()
    endif()

    # P1-02A Core Context, Error Model & Cross-Thread Cancellation unit tests
    function(arcx_add_p1_02a_test target_name test_name source_file)
        add_executable(${target_name} "${CMAKE_CURRENT_SOURCE_DIR}/${source_file}")
        target_link_libraries(${target_name} PRIVATE arcx::libarcx)
        arcx_apply_warnings(${target_name})
        arcx_apply_sanitizers(${target_name})
        add_test(NAME ${test_name} COMMAND ${target_name})
        if(WIN32 AND ARCX_BUILD_SHARED AND ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED")
            add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target_name}>"
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:libarcx_shared>"
                    "$<TARGET_FILE_DIR:${target_name}>/$<TARGET_FILE_NAME:libarcx_shared>"
                VERBATIM
            )
        endif()
    endfunction()

    arcx_add_p1_02a_test(test_error_model P1_02A_ErrorModel "tests/unit/test_error_model.c")
    arcx_add_p1_02a_test(test_context_cancel P1_02A_ContextCancel "tests/unit/test_context_cancel.c")
    arcx_add_p1_02a_test(test_tsan_cancel P1_02A_CrossThreadCancel "tests/unit/test_tsan_cancel.c")
    if(NOT WIN32)
        target_link_libraries(test_tsan_cancel PRIVATE Threads::Threads)
    endif()
    set_tests_properties(P1_02A_CrossThreadCancel PROPERTIES TIMEOUT 60)

    # Internal white-box clock fault fixture compiled standalone (zero DLL/SO export impact)
    add_executable(test_clock_fault
        ${ARCX_LIB_SOURCES}
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_clock_fault.c"
    )
    target_include_directories(test_clock_fault PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx"
    )
    target_compile_definitions(test_clock_fault PRIVATE ARCX_STATIC)
    if(NOT WIN32)
        target_link_libraries(test_clock_fault PRIVATE Threads::Threads)
    else()
        target_link_libraries(test_clock_fault PRIVATE bcrypt)
    endif()
    arcx_link_utf8proc(test_clock_fault)
    arcx_apply_warnings(test_clock_fault)
    arcx_apply_sanitizers(test_clock_fault)
    add_test(NAME P1_02A_ClockFault COMMAND test_clock_fault)

    # P1-02B Internal White-Box Path Engine & Security Suites (zero DLL/SO export impact)
    function(arcx_add_p1_02b_internal_test target_name test_name source_file)
        add_executable(${target_name}
            ${ARCX_LIB_SOURCES}
            "${CMAKE_CURRENT_SOURCE_DIR}/${source_file}"
        )
        target_include_directories(${target_name} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx"
        )
        target_compile_definitions(${target_name} PRIVATE ARCX_STATIC)
        if(NOT WIN32)
            target_link_libraries(${target_name} PRIVATE Threads::Threads)
        else()
            target_link_libraries(${target_name} PRIVATE bcrypt)
        endif()
        arcx_link_utf8proc(${target_name})
        arcx_apply_warnings(${target_name})
        arcx_apply_sanitizers(${target_name})
        add_test(NAME ${test_name} COMMAND ${target_name})
    endfunction()

    arcx_add_p1_02b_internal_test(test_path_parser P1_02B_PathParser "tests/unit/test_path_parser.c")
    arcx_add_p1_02b_internal_test(test_path_collision P1_02B_CollisionEngine "tests/unit/test_path_collision.c")
    arcx_add_p1_02b_internal_test(test_path_matrix_20x4 P1_02B_PathMatrix20x4 "tests/unit/test_path_matrix_20x4.c")
    arcx_add_p1_02b_internal_test(test_path_security_fuzz P1_02B_PathSecurityFuzz "tests/unit/test_path_security_fuzz.c")

    # P1-05 Internal White-Box Zero-Dependency Streaming JSON Writer Suite (zero ABI impact)
    arcx_add_p1_02b_internal_test(test_json_writer P1_05_JsonWriter "tests/unit/test_json_writer.c")

    # P1-03-02 Platform Sync 8.1 Internal Low-Level Primitive Suite (zero ABI impact)
    arcx_add_p1_02b_internal_test(test_platform_sync P1_03_02_PlatformSync "tests/unit/test_platform_sync.c")
    target_compile_definitions(test_platform_sync PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_PlatformSync PROPERTIES TIMEOUT 60)

    # P1-03-02 8.2 Context Checkpoint Boundary Suite (T-CTX-01..11, zero ABI impact)
    arcx_add_p1_02b_internal_test(test_context_checkpoint P1_03_02_ContextCheckpoint "tests/unit/test_context_checkpoint.c")
    target_compile_definitions(test_context_checkpoint PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_ContextCheckpoint PROPERTIES TIMEOUT 30)

    # P1-03-02 Coordinator Phase 2-4 Internal White-Box Suites (v1.1 frozen, zero ABI impact)
    arcx_add_p1_02b_internal_test(test_coord_state P1_03_02_CoordState "tests/unit/test_coord_state.c")
    target_compile_definitions(test_coord_state PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_CoordState PROPERTIES TIMEOUT 60)

    arcx_add_p1_02b_internal_test(test_coord_shutdown P1_03_02_CoordShutdown "tests/unit/test_coord_shutdown.c")
    target_compile_definitions(test_coord_shutdown PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_CoordShutdown PROPERTIES TIMEOUT 120)

    arcx_add_p1_02b_internal_test(test_coord_waiter P1_03_02_CoordWaiter "tests/unit/test_coord_waiter.c")
    target_compile_definitions(test_coord_waiter PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_CoordWaiter PROPERTIES TIMEOUT 60)

    arcx_add_p1_02b_internal_test(test_coord_zip_gate P1_03_02_CoordZipGate "tests/unit/test_coord_zip_gate.c")
    target_compile_definitions(test_coord_zip_gate PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_CoordZipGate PROPERTIES TIMEOUT 60)

    arcx_add_p1_02b_internal_test(test_coord_budget P1_03_02_CoordBudget "tests/unit/test_coord_budget.c")
    target_compile_definitions(test_coord_budget PRIVATE ARCX_INTERNAL_TESTS)
    set_tests_properties(P1_03_02_CoordBudget PROPERTIES TIMEOUT 60)

    # T-SYNC-12 Automated Coordinator Static Audit (cross-platform pure CMake)
    add_test(
        NAME P1_03_02_CoordStaticAudit
        COMMAND "${CMAKE_COMMAND}"
            "-DARCX_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_coord_static_audit.cmake"
    )
    set_tests_properties(P1_03_02_CoordStaticAudit PROPERTIES TIMEOUT 15)
endif()

if(ARCX_ENABLE_LIBARCHIVE AND BUILD_TESTING)
    add_subdirectory(tests/phase1/p1_03_01_dependencies)
endif()

# Install rules & package config
install(TARGETS ${ARCX_EXPORT_TARGETS}
    EXPORT arcxTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)

if(ARCX_BUILD_CLI)
    install(TARGETS arcx_cli
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )
endif()

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/arcx"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.h"
)

install(EXPORT arcxTargets
    FILE "arcxTargets.cmake"
    NAMESPACE "arcx::"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/arcx"
)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/arcxConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/arcxConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/arcx"
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/arcxConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/arcxConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/arcxConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/arcx"
)

if(ARCX_BUILD_STATIC AND NOT WIN32)
    if(ARCX_UTF8PROC_BACKEND_KIND STREQUAL "SYSTEM")
        set(ARCX_PC_LIBS_PRIVATE "-lpthread -lutf8proc")
    else()
        set(ARCX_PC_LIBS_PRIVATE "-lpthread")
    endif()
else()
    set(ARCX_PC_LIBS_PRIVATE "")
endif()

if(ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED" AND ARCX_BUILD_SHARED)
    set(ARCX_PC_LIBS "-L\${libdir} -larcx")
    set(ARCX_PC_CFLAGS "")
else()
    if(WIN32)
        set(ARCX_PC_LIBS "-L\${libdir} -larcx_static")
    else()
        set(ARCX_PC_LIBS "-L\${libdir} -larcx")
    endif()
    set(ARCX_PC_CFLAGS "-DARCX_STATIC")
endif()

file(RELATIVE_PATH ARCX_PC_REL_PREFIX
    "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/pkgconfig"
    "${CMAKE_INSTALL_PREFIX}"
)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/arcx.pc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/arcx.pc"
    @ONLY
)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/arcx.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)
