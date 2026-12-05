cmake_minimum_required(VERSION 3.16)
project(p0_07_locale C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ARCX_TSAN "Build with ThreadSanitizer (-fsanitize=thread)" OFF)
set(ARCX_CUSTOM_LIBARCHIVE_LIB "" CACHE FILEPATH "Optional path to instrumented libarchive.a")
set(ARCX_CUSTOM_LIBARCHIVE_INC "" CACHE PATH "Optional include dir for instrumented libarchive")

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

add_executable(p0_07_locale src/main.c)
target_compile_definitions(p0_07_locale PRIVATE _POSIX_C_SOURCE=200809L)
target_compile_options(p0_07_locale PRIVATE
    -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror
)

if(ARCX_TSAN)
    target_compile_options(p0_07_locale PRIVATE -fsanitize=thread -g -O1)
    target_link_options(p0_07_locale PRIVATE -fsanitize=thread)
endif()

if(ARCX_CUSTOM_LIBARCHIVE_LIB AND ARCX_CUSTOM_LIBARCHIVE_INC)
    pkg_check_modules(LIBARCHIVE_DEPS REQUIRED libzstd liblzma zlib bzip2 liblz4 libxml-2.0 libcrypto libacl)
    target_include_directories(p0_07_locale PRIVATE "${ARCX_CUSTOM_LIBARCHIVE_INC}")
    target_link_libraries(p0_07_locale PRIVATE
        "${ARCX_CUSTOM_LIBARCHIVE_LIB}"
        ${LIBARCHIVE_DEPS_LIBRARIES}
        Threads::Threads
    )
    target_link_directories(p0_07_locale PRIVATE ${LIBARCHIVE_DEPS_LIBRARY_DIRS})
else()
    pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)
    target_link_libraries(p0_07_locale PRIVATE PkgConfig::LIBARCHIVE Threads::Threads)
endif()
