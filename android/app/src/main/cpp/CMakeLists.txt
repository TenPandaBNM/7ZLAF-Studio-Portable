# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
project(zlaf_v7_jni LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)
find_library(ANDROID_LOG_LIB log REQUIRED)

set(ZLAF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../..")
set(ZLAF_MIN_LZMA_VERSION "5.8.5")

# Match root CMakeLists.txt liblzma >= 5.8.5 security floor (0BSD / public domain).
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
set(XZ_SANDBOX "no" CACHE STRING "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

if(EXISTS "${ZLAF_ROOT}/external/xz/CMakeLists.txt")
    message(STATUS "Using pre-staged xz v${ZLAF_MIN_LZMA_VERSION} at ${ZLAF_ROOT}/external/xz")
    FetchContent_Declare(
        xz_liblzma
        SOURCE_DIR "${ZLAF_ROOT}/external/xz"
    )
else()
    FetchContent_Declare(
        xz_liblzma
        GIT_REPOSITORY https://github.com/tukaani-project/xz.git
        GIT_TAG v5.8.5
        GIT_SHALLOW TRUE
    )
endif()
FetchContent_MakeAvailable(xz_liblzma)
set(ZLAF_LZMA_INCLUDE_DIR "${xz_liblzma_SOURCE_DIR}/src/liblzma/api")

# Zero desktop-only dependencies (no curl, hwinfo, WASAPI, ALSA, cd_optical, flac_reader).
add_library(7zlaf_v7_jni SHARED
    zlaf_v7_jni.cpp
    "${ZLAF_ROOT}/src/zlaf_v7_codec.cpp"
    "${ZLAF_ROOT}/src/zlaf_v7_container.cpp"
    "${ZLAF_ROOT}/src/zlaf_encoder.cpp"
    "${ZLAF_ROOT}/src/zlaf_decoder.cpp"
    "${ZLAF_ROOT}/src/xz_codec.cpp"
    "${ZLAF_ROOT}/src/sha256.cpp"
    "${ZLAF_ROOT}/src/zlaf_json.cpp"
    "${ZLAF_ROOT}/src/r128_replaygain.cpp"
    "${ZLAF_ROOT}/src/wav_io.cpp"
    "${ZLAF_ROOT}/src/budget.cpp"
    "${ZLAF_ROOT}/src/zlaf_path_util.cpp"
)

target_include_directories(7zlaf_v7_jni PRIVATE
    "${ZLAF_ROOT}/include"
    "${ZLAF_ROOT}/src"
    "${ZLAF_LZMA_INCLUDE_DIR}"
)

target_compile_definitions(7zlaf_v7_jni PRIVATE
    ZLAF_BUILD_SHARED
    _FILE_OFFSET_BITS=64
)

target_compile_options(7zlaf_v7_jni PRIVATE
    -Wall
    -Wextra
    -fvisibility=hidden
    $<$<COMPILE_LANGUAGE:CXX>:-fexperimental-library>
    $<$<NOT:$<CONFIG:Debug>>:-O3>
)

# Restrict DT_NEEDED to libc.so, libm.so, libdl.so, liblog.so (ANDROID_STL=c++_static).
# Enforce 16 KB ELF page alignment for Android 15+/16+ compatibility.
target_link_options(7zlaf_v7_jni PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--exclude-libs,ALL
    -fexperimental-library
)

target_link_libraries(7zlaf_v7_jni PRIVATE
    liblzma
    Threads::Threads
    m
    dl
    ${ANDROID_LOG_LIB}
)
