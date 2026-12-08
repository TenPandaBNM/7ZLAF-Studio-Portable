cmake_minimum_required(VERSION 3.22)
project(zlaf_c_major VERSION 0.1.0 LANGUAGES C CXX)

option(ZLAF_BUILD_CLI "Build standalone 7zlaf-cli native executable" ON)
option(ZLAF_BUILD_TESTS "Build native C++23 CTest verification suite" ON)
option(ZLAF_USE_SYSTEM_LZMA "Prefer system-installed liblzma before FetchContent" OFF)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

find_package(Threads REQUIRED)

set(ZLAF_LZMA_TARGET "")
if(ZLAF_USE_SYSTEM_LZMA)
    find_package(LibLZMA QUIET)
    if(LibLZMA_FOUND)
        set(ZLAF_LZMA_TARGET LibLZMA::LibLZMA)
    endif()
endif()

if(NOT ZLAF_LZMA_TARGET)
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(XZ_DOC OFF CACHE BOOL "" FORCE)
    set(XZ_NLS OFF CACHE BOOL "" FORCE)
    set(XZ_TOOL_XZ OFF CACHE BOOL "" FORCE)
    set(XZ_TOOL_XZDEC OFF CACHE BOOL "" FORCE)
    set(XZ_TOOL_LZMADEC OFF CACHE BOOL "" FORCE)
    set(XZ_TOOL_LZMAINFO OFF CACHE BOOL "" FORCE)
    set(XZ_TOOL_SYMLINKS OFF CACHE BOOL "" FORCE)
    set(XZ_TOOL_SYMLINKS_LZMA OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
        xz_liblzma
        GIT_REPOSITORY https://github.com/tukaani-project/xz.git
        GIT_TAG v5.8.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(xz_liblzma)
    set(ZLAF_LZMA_TARGET liblzma)
    set(ZLAF_LZMA_INCLUDE_DIR "${xz_liblzma_SOURCE_DIR}/src/liblzma/api")
endif()

set(ZLAF_CORE_SOURCES
    src/sha256.cpp
    src/xz_codec.cpp
    src/budget.cpp
    src/wav_io.cpp
    src/zlaf_decoder.cpp
    src/zlaf_encoder.cpp
    src/media_tags.cpp
    src/spectrum.cpp
    src/audio_ring.cpp
    src/audio_backend.cpp
    src/cd_optical.cpp
    src/jni_bridge.cpp
)

set(ZLAF_PLATFORM_LIBS "")
if(WIN32)
    list(APPEND ZLAF_PLATFORM_LIBS ole32 avrt)
elseif(UNIX AND NOT APPLE AND NOT ANDROID)
    list(APPEND ZLAF_PLATFORM_LIBS ${CMAKE_DL_LIBS})
endif()

# Static library for native C++ tools, Qt 6 native app, and CTest suite
add_library(7zlaf_static STATIC ${ZLAF_CORE_SOURCES})
target_include_directories(7zlaf_static
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR}
)
target_link_libraries(7zlaf_static PUBLIC ${ZLAF_LZMA_TARGET} Threads::Threads ${ZLAF_PLATFORM_LIBS})
if(MSVC)
    target_compile_definitions(7zlaf_static PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_compile_options(7zlaf_static PRIVATE /W4 /utf-8 /O2 /EHsc)
else()
    target_compile_options(7zlaf_static PRIVATE -Wall -Wextra -O3)
endif()

# Shared library (7zlaf_core.dll / lib7zlaf_core.so) for desktop FFI & Android NDK JNI
add_library(7zlaf_core SHARED ${ZLAF_CORE_SOURCES})
target_compile_definitions(7zlaf_core PRIVATE ZLAF_BUILD_SHARED)
target_include_directories(7zlaf_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR}
)
target_link_libraries(7zlaf_core PRIVATE ${ZLAF_LZMA_TARGET} Threads::Threads ${ZLAF_PLATFORM_LIBS})
set_target_properties(7zlaf_core PROPERTIES PREFIX "")
if(UNIX AND NOT APPLE AND NOT ANDROID)
    set_target_properties(7zlaf_core PROPERTIES PREFIX "lib")
endif()
if(MSVC)
    target_compile_definitions(7zlaf_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_compile_options(7zlaf_core PRIVATE /W4 /utf-8 /O2 /EHsc)
else()
    target_compile_options(7zlaf_core PRIVATE -Wall -Wextra -O3)
endif()

if(ZLAF_BUILD_CLI)
    add_executable(7zlaf-cli tools/zlaf_cli.cpp)
    target_link_libraries(7zlaf-cli PRIVATE 7zlaf_static)
    if(MSVC)
        target_compile_definitions(7zlaf-cli PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(7zlaf-cli PRIVATE /W4 /utf-8 /O2 /EHsc)
    else()
        target_compile_options(7zlaf-cli PRIVATE -Wall -Wextra -O3)
    endif()
endif()

if(ZLAF_BUILD_TESTS)
    enable_testing()
    add_executable(test_lib7zlaf tests/test_lib7zlaf.cpp)
    target_link_libraries(test_lib7zlaf PRIVATE 7zlaf_static)
    if(MSVC)
        target_compile_definitions(test_lib7zlaf PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(test_lib7zlaf PRIVATE /W4 /utf-8 /O2 /EHsc)
    else()
        target_compile_options(test_lib7zlaf PRIVATE -Wall -Wextra -O3)
    endif()
    add_test(NAME test_lib7zlaf COMMAND test_lib7zlaf)
endif()
