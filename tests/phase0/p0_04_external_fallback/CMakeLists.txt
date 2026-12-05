cmake_minimum_required(VERSION 3.20)
project(arcx_p0_04_external_fallback LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)

add_executable(p0_04_external_fallback src/main.c)
target_link_libraries(p0_04_external_fallback PRIVATE PkgConfig::LIBARCHIVE)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(p0_04_external_fallback PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
endif()
