cmake_minimum_required(VERSION 3.20)
project(arcx_phase0_quality_pipeline LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(ARCX_QA_SANITIZER "NONE" CACHE STRING "Sanitizer mode: NONE, ASAN_UBSAN, or TSAN")
set_property(CACHE ARCX_QA_SANITIZER PROPERTY STRINGS NONE ASAN_UBSAN TSAN)

if(ARCX_QA_SANITIZER STREQUAL "ASAN_UBSAN")
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1)
    add_link_options(-fsanitize=address,undefined)
elseif(ARCX_QA_SANITIZER STREQUAL "TSAN")
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g -O1)
    add_link_options(-fsanitize=thread)
elseif(NOT ARCX_QA_SANITIZER STREQUAL "NONE")
    message(FATAL_ERROR "Unsupported ARCX_QA_SANITIZER=${ARCX_QA_SANITIZER}")
endif()

include(CTest)
enable_testing()

set(P0_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

add_subdirectory("${P0_ROOT}/p0_01_environment"       p0_01_environment)
add_subdirectory("${P0_ROOT}/p0_02_format_matrix"     p0_02_format_matrix)
add_subdirectory("${P0_ROOT}/p0_03_filter_matrix"     p0_03_filter_matrix)
add_subdirectory("${P0_ROOT}/p0_04_external_fallback" p0_04_external_fallback)
add_subdirectory("${P0_ROOT}/p0_05_encryption"        p0_05_encryption)
add_subdirectory("${P0_ROOT}/p0_06_cancellation"      p0_06_cancellation)
add_subdirectory("${P0_ROOT}/p0_07_locale"            p0_07_locale)
add_subdirectory("${P0_ROOT}/p0_08_posix_safety"      p0_08_posix_safety)
add_subdirectory("${P0_ROOT}/p0_10_path_normalization" p0_10_path_normalization)
add_subdirectory("${P0_ROOT}/p0_11_abi_prototype"     p0_11_abi_prototype)

# Scratch dirs for CTest runs
file(MAKE_DIRECTORY
    "${CMAKE_CURRENT_BINARY_DIR}/ctest_work/p0_02"
    "${CMAKE_CURRENT_BINARY_DIR}/ctest_work/p0_03"
    "${CMAKE_CURRENT_BINARY_DIR}/ctest_work/p0_05"
)

add_test(NAME P0_01_EnvironmentProbe      COMMAND p0_01_env_probe)
add_test(NAME P0_02_FormatMatrix          COMMAND p0_02_format_matrix
         WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/ctest_work/p0_02")
add_test(NAME P0_03_FilterMatrix          COMMAND p0_03_filter_matrix --options
         WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/ctest_work/p0_03")
add_test(NAME P0_04_NativeZstd            COMMAND p0_04_external_fallback native_zstd)
add_test(NAME P0_04_DoubleLockLzop        COMMAND p0_04_external_fallback double_lock_lzop)
add_test(NAME P0_04_DoubleLockLrzip       COMMAND p0_04_external_fallback double_lock_lrzip)
add_test(NAME P0_04_DoubleLockGrzip       COMMAND p0_04_external_fallback double_lock_grzip)
add_test(NAME P0_05_ZipWriteReadMatrix    COMMAND p0_05_encryption --write-matrix
         "${CMAKE_CURRENT_BINARY_DIR}/ctest_work/p0_05")
add_test(NAME P0_06_CancellationAndTarGz  COMMAND p0_06_cancellation)
add_test(NAME P0_07_LocaleGuardAndThreads COMMAND p0_07_locale)
add_test(NAME P0_08_PosixSafeExtraction   COMMAND p0_08_posix_safety)
add_test(NAME P0_10_PathNormalization     COMMAND p0_10_path_normalization)
add_test(NAME P0_11_AbiC11Shared          COMMAND consumer_c11_shared)
add_test(NAME P0_11_AbiC11Static          COMMAND consumer_c11_static)
add_test(NAME P0_11_AbiCpp17Shared        COMMAND consumer_cpp17_shared)
add_test(NAME P0_11_AbiC11CallsCpp17      COMMAND consumer_c11_calls_cpp17)
