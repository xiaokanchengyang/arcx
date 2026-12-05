cmake_minimum_required(VERSION 3.20)
project(arcx_p0_03_filter_matrix LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)

add_executable(p0_03_filter_matrix src/main.c)
target_link_libraries(p0_03_filter_matrix PRIVATE PkgConfig::LIBARCHIVE)
target_compile_definitions(p0_03_filter_matrix PRIVATE _POSIX_C_SOURCE=200809L)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p0_03_filter_matrix PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
endif()
