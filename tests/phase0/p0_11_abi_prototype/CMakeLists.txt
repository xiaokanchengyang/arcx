cmake_minimum_required(VERSION 3.20)
project(arcx_p0_11_abi_prototype LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ARCX_ASAN "Enable ASan+UBSan" OFF)

set(PROTO_MAP "${CMAKE_CURRENT_SOURCE_DIR}/src/libarcx_proto.map")

# 1. C11 Shared library (hidden visibility + ELF version script)
add_library(arcx_proto_shared SHARED src/arcx_proto.c)
set_target_properties(arcx_proto_shared PROPERTIES
    OUTPUT_NAME "arcx_proto"
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    VERSION 0.0.1
    SOVERSION 0
)
target_include_directories(arcx_proto_shared PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(arcx_proto_shared PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
target_link_options(arcx_proto_shared PRIVATE
    "-Wl,--version-script=${PROTO_MAP}"
    "-Wl,--exclude-libs,ALL"
)

# 2. C11 Static library
add_library(arcx_proto_static STATIC src/arcx_proto.c)
set_target_properties(arcx_proto_static PROPERTIES
    OUTPUT_NAME "arcx_proto_static"
    C_VISIBILITY_PRESET hidden
)
target_compile_definitions(arcx_proto_static PUBLIC ARCX_PROTO_STATIC)
target_include_directories(arcx_proto_static PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(arcx_proto_static PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)

# 3. C++17 Implementation exposed exclusively via extern "C" ABI (to validate C11 -> C++17 boundary)
add_library(arcx_proto_cpp_shared SHARED src/arcx_proto_cpp_impl.cpp)
set_target_properties(arcx_proto_cpp_shared PROPERTIES
    OUTPUT_NAME "arcx_proto_cpp"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    VERSION 0.0.1
    SOVERSION 0
)
target_include_directories(arcx_proto_cpp_shared PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_options(arcx_proto_cpp_shared PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)
target_link_options(arcx_proto_cpp_shared PRIVATE
    "-Wl,--version-script=${PROTO_MAP}"
    "-Wl,--exclude-libs,ALL"
)

# Consumers
add_executable(consumer_c11_shared tests/consumer_c11.c)
target_link_libraries(consumer_c11_shared PRIVATE arcx_proto_shared)
target_compile_options(consumer_c11_shared PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)

add_executable(consumer_c11_static tests/consumer_c11.c)
target_link_libraries(consumer_c11_static PRIVATE arcx_proto_static)
target_compile_options(consumer_c11_static PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)

add_executable(consumer_cpp17_shared tests/consumer_cpp17.cpp)
target_link_libraries(consumer_cpp17_shared PRIVATE arcx_proto_shared)
target_compile_options(consumer_cpp17_shared PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)

add_executable(consumer_c11_calls_cpp17 tests/consumer_c11.c)
target_link_libraries(consumer_c11_calls_cpp17 PRIVATE arcx_proto_cpp_shared)
target_compile_options(consumer_c11_calls_cpp17 PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror)

if(ARCX_ASAN)
    foreach(t arcx_proto_shared arcx_proto_static arcx_proto_cpp_shared
              consumer_c11_shared consumer_c11_static consumer_cpp17_shared consumer_c11_calls_cpp17)
        target_compile_options(${t} PRIVATE -fsanitize=address,undefined -g -O1)
        target_link_options(${t} PRIVATE -fsanitize=address,undefined)
    endforeach()
endif()
