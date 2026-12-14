# P1-03-01 Dedicated Dependency Integration Verification (NO Backend Manager business logic)
if(NOT ARCX_ENABLE_LIBARCHIVE)
    message(FATAL_ERROR "tests/phase1/p1_03_01_dependencies included without ARCX_ENABLE_LIBARCHIVE=ON")
endif()

enable_language(CXX)

add_executable(p1_03_01_dep_smoke_c11
    "${CMAKE_CURRENT_SOURCE_DIR}/smoke.c"
)
target_link_libraries(p1_03_01_dep_smoke_c11 PRIVATE arcx::libarcx)
arcx_link_libarchive(p1_03_01_dep_smoke_c11)
target_compile_definitions(p1_03_01_dep_smoke_c11 PRIVATE
    ARCX_DEP_TEST_MODE="${ARCX_DEPENDENCY_MODE}"
    ARCX_DEP_EXPECT_BZIP2=$<BOOL:${ARCX_LIBARCHIVE_HAS_BZIP2}>
)
arcx_apply_warnings(p1_03_01_dep_smoke_c11)
arcx_apply_sanitizers(p1_03_01_dep_smoke_c11)

add_executable(p1_03_01_dep_smoke_cpp17
    "${CMAKE_CURRENT_SOURCE_DIR}/smoke_cpp17.cpp"
)
set_target_properties(p1_03_01_dep_smoke_cpp17 PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(p1_03_01_dep_smoke_cpp17 PRIVATE arcx::libarcx)
arcx_link_libarchive(p1_03_01_dep_smoke_cpp17)
target_compile_definitions(p1_03_01_dep_smoke_cpp17 PRIVATE
    ARCX_DEP_TEST_MODE="${ARCX_DEPENDENCY_MODE}"
    ARCX_DEP_EXPECT_BZIP2=$<BOOL:${ARCX_LIBARCHIVE_HAS_BZIP2}>
)
if(MSVC)
    target_compile_options(p1_03_01_dep_smoke_cpp17 PRIVATE /W4 /WX)
else()
    target_compile_options(p1_03_01_dep_smoke_cpp17 PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
arcx_apply_sanitizers(p1_03_01_dep_smoke_cpp17)

# Shared visibility fixture proving private static linking of libarchive does NOT leak
# archive_* / codec symbols into an ARCX-scripted shared library (must keep exact 30 symbols).
add_library(p1_03_01_visibility_probe SHARED
    "${CMAKE_CURRENT_SOURCE_DIR}/visibility_probe.c"
    ${ARCX_LIB_SOURCES}
)
set_target_properties(p1_03_01_visibility_probe PROPERTIES
    OUTPUT_NAME "test_p1_03_01_dep_visibility"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    WINDOWS_EXPORT_ALL_SYMBOLS OFF
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(p1_03_01_visibility_probe PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../src/libarcx"
)
target_compile_definitions(p1_03_01_visibility_probe PRIVATE ARCX_BUILDING_DLL)
if(NOT WIN32)
    target_link_libraries(p1_03_01_visibility_probe PRIVATE Threads::Threads)
else()
    target_link_libraries(p1_03_01_visibility_probe PRIVATE bcrypt)
endif()
arcx_link_utf8proc(p1_03_01_visibility_probe)
arcx_link_libarchive(p1_03_01_visibility_probe)
arcx_apply_warnings(p1_03_01_visibility_probe)
arcx_apply_sanitizers(p1_03_01_visibility_probe)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_p103_map "${CMAKE_CURRENT_SOURCE_DIR}/../../../src/libarcx/libarcx.map")
    target_link_options(p1_03_01_visibility_probe PRIVATE
        "-Wl,--version-script=${_p103_map}"
        "-Wl,--exclude-libs,ALL"
    )
    set_target_properties(p1_03_01_visibility_probe PROPERTIES LINK_DEPENDS "${_p103_map}")
endif()

if(WIN32 AND ARCX_BUILD_SHARED AND ARCX_DEFAULT_LIB_TYPE STREQUAL "SHARED")
    add_dependencies(p1_03_01_dep_smoke_c11 libarcx_shared)
    add_dependencies(p1_03_01_dep_smoke_cpp17 libarcx_shared p1_03_01_dep_smoke_c11)
    add_custom_command(TARGET p1_03_01_dep_smoke_c11 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_FILE_DIR:p1_03_01_dep_smoke_c11>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:libarcx_shared>"
            "$<TARGET_FILE_DIR:p1_03_01_dep_smoke_c11>/$<TARGET_FILE_NAME:libarcx_shared>"
        VERBATIM
    )
    add_custom_command(TARGET p1_03_01_dep_smoke_cpp17 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_FILE_DIR:p1_03_01_dep_smoke_cpp17>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:libarcx_shared>"
            "$<TARGET_FILE_DIR:p1_03_01_dep_smoke_cpp17>/$<TARGET_FILE_NAME:libarcx_shared>"
        VERBATIM
    )
endif()

add_test(NAME P1_03_01_DepSmokeC11 COMMAND p1_03_01_dep_smoke_c11)
add_test(NAME P1_03_01_DepSmokeCpp17 COMMAND p1_03_01_dep_smoke_cpp17)
