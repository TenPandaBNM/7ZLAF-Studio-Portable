# ---------------------------------------------------------------------------
# libbamboozmr (PandaCo) — vendored static library target.
#
# Source snapshot: third_party/pandaco-lzma/ (see VENDORED.md there).
# Mirrors F:\PandaCo-LZMA\CMakeLists.txt (Phase 1 tree): same SDK source
# list, same defines/options, C11, no extensions. Static only (7ZLAF links
# one object set; the PandaCo shared build is not replicated).
# POSITION_INDEPENDENT_CODE is set explicitly (Android .so, PIC toolchains)
# in addition to any project-level setting.
#
# No assembly: PandaCo's CMake names no Asm/ files on any platform; every
# optimised path is a portable *Opt.c. (Consequence: the SDK's
# Asm/arm64/LzmaDecOpt.S GNU-stack note never reaches a 7ZLAF object.)
# ---------------------------------------------------------------------------

set(BAMBOOZMR_ROOT "${CMAKE_CURRENT_LIST_DIR}/../third_party/pandaco-lzma")
set(BAMBOOZMR_SDK "${BAMBOOZMR_ROOT}/vendor/lzma-sdk-26.07/C")

if(NOT EXISTS "${BAMBOOZMR_SDK}/LzmaEnc.c")
    message(FATAL_ERROR
        "Vendored LZMA SDK sources not found at ${BAMBOOZMR_SDK} "
        "(see third_party/pandaco-lzma/VENDORED.md)")
endif()

# SDK sources — exactly the list PandaCo's CMake compiles (25 files).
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

# pandaco/pandaco.h is the public include (consumers); SDK + internal src
# headers are private to the library build.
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

if(MSVC)
    target_compile_definitions(bamboozmr PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_definitions(bamboozmr PRIVATE _POSIX_C_SOURCE=200809L)
    target_link_libraries(bamboozmr PUBLIC pthread m)
endif()