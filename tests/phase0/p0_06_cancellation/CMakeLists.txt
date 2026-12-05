cmake_minimum_required(VERSION 3.20)
project(arcx_p0_06_cancellation LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(ZLIB REQUIRED IMPORTED_TARGET zlib)

add_executable(p0_06_cancellation src/main.c)
target_link_libraries(p0_06_cancellation PRIVATE PkgConfig::LIBARCHIVE PkgConfig::ZLIB Threads::Threads)
target_compile_definitions(p0_06_cancellation PRIVATE _POSIX_C_SOURCE=200809L)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p0_06_cancellation PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
endif()
