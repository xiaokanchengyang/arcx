cmake_minimum_required(VERSION 3.20)
project(arcx_p0_09_windows_safety LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_executable(p0_09_windows_safety src/main.c)
target_compile_definitions(p0_09_windows_safety PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(p0_09_windows_safety PRIVATE kernel32)

if(MSVC)
    target_compile_options(p0_09_windows_safety PRIVATE /W4 /WX)
else()
    target_compile_options(p0_09_windows_safety PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
endif()
