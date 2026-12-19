# Strict warning configuration for C11 targets (GCC, Clang, MSVC / clang-cl)

function(arcx_apply_warnings target_name)
    if(NOT TARGET "${target_name}")
        message(FATAL_ERROR "arcx_apply_warnings: unknown target '${target_name}'")
    endif()

    set(_arcx_msvc_frontend FALSE)
    if(CMAKE_C_COMPILER_ID STREQUAL "MSVC" OR CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        set(_arcx_msvc_frontend TRUE)
    endif()

    if(_arcx_msvc_frontend)
        target_compile_options("${target_name}" PRIVATE /W4 /utf-8)
        if(ARCX_WARNINGS_AS_ERRORS)
            target_compile_options("${target_name}" PRIVATE /WX)
        endif()
    elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options("${target_name}" PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wshadow
            -Wcast-qual
            -Werror=implicit-function-declaration
        )
        if(ARCX_WARNINGS_AS_ERRORS)
            target_compile_options("${target_name}" PRIVATE -Werror)
        endif()
    else()
        message(WARNING "arcx_apply_warnings: unrecognized compiler '${CMAKE_C_COMPILER_ID}'; using default flags")
    endif()
endfunction()
