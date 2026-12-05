cmake_minimum_required(VERSION 3.20)
project(arcx_p0_10_path_normalization LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ARCX_ASAN "Enable ASan+UBSan" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(UTF8PROC REQUIRED IMPORTED_TARGET libutf8proc)

add_executable(p0_10_path_normalization src/main.c)
target_link_libraries(p0_10_path_normalization PRIVATE PkgConfig::UTF8PROC)
target_compile_definitions(p0_10_path_normalization PRIVATE _POSIX_C_SOURCE=200809L)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p0_10_path_normalization PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
endif()

if(ARCX_ASAN)
    target_compile_options(p0_10_path_normalization PRIVATE -fsanitize=address,undefined -g -O1)
    target_link_options(p0_10_path_normalization PRIVATE -fsanitize=address,undefined)
endif()
