cmake_minimum_required(VERSION 3.20)
project(arcx_consumer_smoke LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(arcx CONFIG REQUIRED)

set(_is_msvc_fe FALSE)
if(CMAKE_C_COMPILER_ID STREQUAL "MSVC" OR CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(_is_msvc_fe TRUE)
endif()

function(arcx_smoke_apply_flags tgt)
    if(_is_msvc_fe)
        target_compile_options("${tgt}" PRIVATE /W4 /WX /utf-8)
    elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options("${tgt}" PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
    endif()
endfunction()

# 1. Default unified target (arcx::libarcx) - C11 and C++17
add_executable(smoke_c11_default consumer_c11.c)
target_link_libraries(smoke_c11_default PRIVATE arcx::libarcx)
arcx_smoke_apply_flags(smoke_c11_default)

add_executable(smoke_cpp17_default consumer_cpp17.cpp)
target_link_libraries(smoke_cpp17_default PRIVATE arcx::libarcx)
arcx_smoke_apply_flags(smoke_cpp17_default)

# 2. Explicit shared target (when installed)
if(TARGET arcx::libarcx_shared)
    add_executable(smoke_c11_shared consumer_c11.c)
    target_link_libraries(smoke_c11_shared PRIVATE arcx::libarcx_shared)
    arcx_smoke_apply_flags(smoke_c11_shared)

    add_executable(smoke_cpp17_shared consumer_cpp17.cpp)
    target_link_libraries(smoke_cpp17_shared PRIVATE arcx::libarcx_shared)
    arcx_smoke_apply_flags(smoke_cpp17_shared)

    if(WIN32)
        foreach(exe smoke_c11_shared smoke_cpp17_shared)
            add_custom_command(TARGET ${exe} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "$<TARGET_FILE:arcx::libarcx_shared>"
                    "$<TARGET_FILE_DIR:${exe}>"
            )
        endforeach()
    endif()
endif()

# 3. Explicit static target (when installed)
if(TARGET arcx::libarcx_static)
    add_executable(smoke_c11_static consumer_c11.c)
    target_link_libraries(smoke_c11_static PRIVATE arcx::libarcx_static)
    arcx_smoke_apply_flags(smoke_c11_static)

    add_executable(smoke_cpp17_static consumer_cpp17.cpp)
    target_link_libraries(smoke_cpp17_static PRIVATE arcx::libarcx_static)
    arcx_smoke_apply_flags(smoke_cpp17_static)
endif()

if(WIN32 AND TARGET arcx::libarcx_shared AND NOT ARCX_USE_STATIC_LIBS)
    foreach(exe smoke_c11_default smoke_cpp17_default)
        add_custom_command(TARGET ${exe} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:arcx::libarcx_shared>"
                "$<TARGET_FILE_DIR:${exe}>"
        )
    endforeach()
endif()
