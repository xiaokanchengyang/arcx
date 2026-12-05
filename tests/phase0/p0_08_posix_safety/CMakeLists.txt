cmake_minimum_required(VERSION 3.16)
project(p0_08_posix_safety C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ARCX_ASAN "Enable ASan+UBSan" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)

include(CheckSymbolExists)
set(CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
check_symbol_exists(renameat2 "stdio.h;fcntl.h" HAVE_RENAMEAT2)
set(CMAKE_REQUIRED_DEFINITIONS)

add_executable(p0_08_posix_safety src/main.c)
target_compile_definitions(p0_08_posix_safety PRIVATE
    _GNU_SOURCE
    $<$<BOOL:${HAVE_RENAMEAT2}>:HAVE_RENAMEAT2=1>
)
target_compile_options(p0_08_posix_safety PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
)
if(ARCX_ASAN)
    target_compile_options(p0_08_posix_safety PRIVATE -fsanitize=address,undefined -g -O1)
    target_link_options(p0_08_posix_safety PRIVATE -fsanitize=address,undefined)
endif()
target_link_libraries(p0_08_posix_safety PRIVATE PkgConfig::LIBARCHIVE)
