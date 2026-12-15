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

if(WIN32 AND TARGET arcx::libarcx_shared)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/check_runtime_dll.cmake"
        "if(NOT EXISTS \"\${SRC_DLL}\")\n"
        "    message(FATAL_ERROR \"Missing source runtime DLL: \${SRC_DLL}\")\n"
        "endif()\n"
        "if(NOT EXISTS \"\${DST_DLL}\")\n"
        "    message(FATAL_ERROR \"Missing copied runtime DLL: \${DST_DLL}\")\n"
        "endif()\n"
    )

    function(arcx_smoke_copy_runtime_dll tgt)
        add_custom_command(TARGET "${tgt}" POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${tgt}>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:arcx::libarcx_shared>"
                "$<TARGET_FILE_DIR:${tgt}>/$<TARGET_FILE_NAME:arcx::libarcx_shared>"
            COMMAND "${CMAKE_COMMAND}"
                "-DSRC_DLL=$<TARGET_FILE:arcx::libarcx_shared>"
                "-DDST_DLL=$<TARGET_FILE_DIR:${tgt}>/$<TARGET_FILE_NAME:arcx::libarcx_shared>"
                -P "${CMAKE_CURRENT_BINARY_DIR}/check_runtime_dll.cmake"
            VERBATIM
        )
    endfunction()
endif()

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
        arcx_smoke_copy_runtime_dll(smoke_c11_shared)
        arcx_smoke_copy_runtime_dll(smoke_cpp17_shared)
        # Serialize shared-dir DLL copies to prevent Ninja parallel write races on Windows
        add_dependencies(smoke_cpp17_shared smoke_c11_shared)
    endif()
endif()

# 3. Explicit static target (when installed) - strictly NO DLL copy POST_BUILD commands
if(TARGET arcx::libarcx_static)
    add_executable(smoke_c11_static consumer_c11.c)
    target_link_libraries(smoke_c11_static PRIVATE arcx::libarcx_static)
    arcx_smoke_apply_flags(smoke_c11_static)

    add_executable(smoke_cpp17_static consumer_cpp17.cpp)
    target_link_libraries(smoke_cpp17_static PRIVATE arcx::libarcx_static)
    arcx_smoke_apply_flags(smoke_cpp17_static)
endif()

if(WIN32 AND TARGET arcx::libarcx_shared AND NOT ARCX_USE_STATIC_LIBS)
    arcx_smoke_copy_runtime_dll(smoke_c11_default)
    arcx_smoke_copy_runtime_dll(smoke_cpp17_default)
    add_dependencies(smoke_cpp17_default smoke_c11_default)
    add_dependencies(smoke_c11_shared smoke_cpp17_default)
endif()
