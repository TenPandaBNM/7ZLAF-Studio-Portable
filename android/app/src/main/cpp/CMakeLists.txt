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

# Codec: libbamboozmr (PandaCo), vendored snapshot at
# ${ZLAF_ROOT}/third_party/pandaco-lzma (see its VENDORED.md). Replaces the
# FetchContent xz v5.8.5 block — no network fetch on any build host.
# Source list and defines replicate F:\PandaCo-LZMA\CMakeLists.txt /
# root cmake/BamboozmrVendored.cmake (this is an NDK clang/POSIX build, so
# the POSIX branch applies: _POSIX_C_SOURCE=200809L + pthread/m).
#
# GNU-stack note: the vendored SDK's Asm/ tree — including
# Asm/arm64/LzmaDecOpt.S, the one file carrying a
# `.section .note.GNU-stack,"",@progbits` note that would give this .so an
# executable-stack PT_GNU_STACK (SELinux rejection on some devices) — was
# pruned from the snapshot and is NOT named by any build: PandaCo's CMake
# compiles no assembly on any platform (every optimised path is a portable
# *Opt.c), and neither CMakeLists names an Asm/ file. If a future platform
# ever enables SDK assembly here, assemble those files with -Wa,--noexecstack.
set(BAMBOOZMR_ROOT "${ZLAF_ROOT}/third_party/pandaco-lzma")
set(BAMBOOZMR_SDK "${BAMBOOZMR_ROOT}/vendor/lzma-sdk-26.07/C")

if(NOT EXISTS "${BAMBOOZMR_SDK}/LzmaEnc.c")
    message(FATAL_ERROR
        "Vendored LZMA SDK sources not found at ${BAMBOOZMR_SDK} "
        "(see third_party/pandaco-lzma/VENDORED.md)")
endif()

# SDK sources — exactly the list PandaCo's CMake compiles (25 files, no Asm).
set(BAMBOOZMR_SDK_SOURCES
    "${BAMBOOZMR_SDK}/Alloc.c"
    "${BAMBOOZMR_SDK}/CpuArch.c"
    "${BAMBOOZMR_SDK}/Threads.c"
    "${BAMBOOZMR_SDK}/LzmaEnc.c"
    "${BAMBOOZMR_SDK}/LzmaDec.c"
    "${BAMBOOZMR_SDK}/LzFind.c"
    "${BAMBOOZMR_SDK}/LzFindMt.c"
    "${BAMBOOZMR_SDK}/LzFindOpt.c"
    "${BAMBOOZMR_SDK}/Lzma2Enc.c"
    "${BAMBOOZMR_SDK}/Lzma2Dec.c"
    "${BAMBOOZMR_SDK}/Delta.c"
    "${BAMBOOZMR_SDK}/Xz.c"
    "${BAMBOOZMR_SDK}/XzDec.c"
    "${BAMBOOZMR_SDK}/Bra.c"
    "${BAMBOOZMR_SDK}/Bra86.c"
    "${BAMBOOZMR_SDK}/MtDec.c"
    "${BAMBOOZMR_SDK}/MtCoder.c"
    "${BAMBOOZMR_SDK}/7zBuf2.c"
    "${BAMBOOZMR_SDK}/7zStream.c"
    "${BAMBOOZMR_SDK}/Sha256.c"
    "${BAMBOOZMR_SDK}/Sha256Opt.c"
    "${BAMBOOZMR_SDK}/7zCrc.c"
    "${BAMBOOZMR_SDK}/7zCrcOpt.c"
    "${BAMBOOZMR_SDK}/XzCrc64.c"
    "${BAMBOOZMR_SDK}/XzCrc64Opt.c"
)

add_library(bamboozmr STATIC
    "${BAMBOOZMR_ROOT}/src/bamboo.c"
    "${BAMBOOZMR_ROOT}/src/bzmr_alloc.c"
    ${BAMBOOZMR_SDK_SOURCES}
)

target_include_directories(bamboozmr
    PUBLIC  "${BAMBOOZMR_ROOT}/include"
    PRIVATE "${BAMBOOZMR_SDK}" "${BAMBOOZMR_ROOT}/src"
)

set_target_properties(bamboozmr PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_compile_definitions(bamboozmr PRIVATE _POSIX_C_SOURCE=200809L)
target_link_libraries(bamboozmr PUBLIC m)
if(NOT ANDROID)
    # Bionic (NDK r21+) folds pthread into libc and ships no libpthread.so;
    # -lpthread would fail with "unable to find library". Only link it where
    # a real libpthread exists.
    target_link_libraries(bamboozmr PUBLIC pthread)
endif()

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
    bamboozmr
    m
    dl
    ${ANDROID_LOG_LIB}
)
if(NOT ANDROID)
    target_link_libraries(7zlaf_v7_jni PRIVATE Threads::Threads)
endif()