cmake_minimum_required(VERSION 3.22)
project(zlaf_c_major VERSION 0.0.7.0 LANGUAGES C CXX)

option(ZLAF_BUILD_CLI "Build standalone 7zlaf-cli native executable" ON)
option(ZLAF_BUILD_GUI "Build standalone C++23 7ZLAF-Studio desktop GUI" ON)
option(ZLAF_BUILD_TESTS "Build native C++23 CTest verification suite" ON)
option(ZLAF_ENABLE_SANITIZERS "Enable ASan/UBSan on non-MSVC toolchains" OFF)
option(ZLAF_ENABLE_FUZZING "Build LibFuzzer container parser target (Clang only)" OFF)
option(ZLAF_USE_SYSTEM_LZMA "Prefer system-installed liblzma before FetchContent" OFF)
set(ZLAF_STUDIO_UI "auto" CACHE STRING "Desktop Studio UI frontend: auto, slint, qt, or win32")
set_property(CACHE ZLAF_STUDIO_UI PROPERTY STRINGS auto slint qt win32)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

find_package(Threads REQUIRED)
include(GNUInstallDirs)

set(ZLAF_LZMA_TARGET "")
# Security floor: desktop AppImage/MSI FetchContent and Flatpak /app module
# must ship liblzma >= 5.8.5 (matches tests/cpp/test_lib7zlaf.cpp gate).
set(ZLAF_MIN_LZMA_VERSION "5.8.5")
if(ZLAF_USE_SYSTEM_LZMA)
    find_package(LibLZMA QUIET)
    if(LibLZMA_FOUND)
        if(NOT DEFINED LibLZMA_VERSION)
            message(WARNING
                "System liblzma found but version unknown; falling back to FetchContent "
                "xz ${ZLAF_MIN_LZMA_VERSION} so the security floor cannot be skipped.")
        elseif(LibLZMA_VERSION VERSION_LESS ZLAF_MIN_LZMA_VERSION)
            message(FATAL_ERROR
                "System liblzma ${LibLZMA_VERSION} is older than required ${ZLAF_MIN_LZMA_VERSION}. "
                "Upgrade the system package or configure with -DZLAF_USE_SYSTEM_LZMA=OFF "
                "to FetchContent xz ${ZLAF_MIN_LZMA_VERSION}.")
        else()
            set(ZLAF_LZMA_TARGET LibLZMA::LibLZMA)
            message(STATUS "Using system liblzma ${LibLZMA_VERSION} (>= ${ZLAF_MIN_LZMA_VERSION})")
        endif()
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
    set(XZ_SANDBOX "no" CACHE STRING "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/xz/CMakeLists.txt")
        message(STATUS "Using pre-staged xz v5.8.5 source tree at ${CMAKE_CURRENT_SOURCE_DIR}/external/xz")
        FetchContent_Declare(
            xz_liblzma
            SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/xz"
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
    set(ZLAF_LZMA_TARGET liblzma)
    set(ZLAF_LZMA_INCLUDE_DIR "${xz_liblzma_SOURCE_DIR}/src/liblzma/api")
endif()

# Permissively licensed Ogg Opus decoder (xiph/opus, BSD-3-Clause)
set(ZLAF_OPUS_TARGET "")
set(ZLAF_OPUS_INCLUDE_DIR "")
set(ZLAF_HAS_OPUS_DEF "")
include(FetchContent)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
set(OPUS_FORTIFY_SOURCE OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/opus/CMakeLists.txt")
    message(STATUS "Using pre-staged libopus v1.5.2 source tree at ${CMAKE_CURRENT_SOURCE_DIR}/external/opus")
    FetchContent_Declare(
        xiph_opus
        SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/opus"
    )
    FetchContent_MakeAvailable(xiph_opus)
    set(ZLAF_OPUS_TARGET opus)
    set(ZLAF_OPUS_INCLUDE_DIR "${xiph_opus_SOURCE_DIR}/include")
    set(ZLAF_HAS_OPUS_DEF "ZLAF_HAS_LIBOPUS=1")
elseif(NOT FETCHCONTENT_FULLY_DISCONNECTED)
    FetchContent_Declare(
        xiph_opus
        GIT_REPOSITORY https://github.com/xiph/opus.git
        GIT_TAG 5ec2f3c915d0529b94a3a302969c673531654824
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(xiph_opus)
    set(ZLAF_OPUS_TARGET opus)
    set(ZLAF_OPUS_INCLUDE_DIR "${xiph_opus_SOURCE_DIR}/include")
    set(ZLAF_HAS_OPUS_DEF "ZLAF_HAS_LIBOPUS=1")
else()
    message(WARNING "FETCHCONTENT_FULLY_DISCONNECTED=ON and external/opus not found; Ogg Opus decode disabled.")
endif()

set(ZLAF_CORE_SOURCES
    src/sha256.cpp
    src/xz_codec.cpp
    src/budget.cpp
    src/wav_io.cpp
    src/zlaf_decoder.cpp
    src/zlaf_encoder.cpp
    src/zlaf_path_util.cpp
    src/media_tags.cpp
    src/spectrum.cpp
    src/audio_ring.cpp
    src/audio_backend.cpp
    src/cd_optical.cpp
    src/system_hwinfo.cpp
    src/audio_decode_any.cpp
    src/encoder_benchmark.cpp
    src/online_lookup.cpp
    src/ctdb_verify.cpp
    src/jni_bridge.cpp
    src/license_notice.cpp
    src/zlaf_json.cpp
    src/zlaf_v6_chunk.cpp
    src/zlaf_v7_codec.cpp
    src/zlaf_v7_container.cpp
    src/r128_replaygain.cpp
    src/flac_reader.cpp
    src/aiff_reader.cpp
    src/ogg_reader.cpp
    src/stb_vorbis.c
    src/cue_wav_codec.cpp
    src/zlaf_album_container.cpp
)

set_source_files_properties(src/stb_vorbis.c PROPERTIES
    COMPILE_DEFINITIONS "STB_VORBIS_NO_PUSHDATA_API=1"
    COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>"
)

set(ZLAF_PLATFORM_LIBS "")
if(WIN32)
    list(APPEND ZLAF_PLATFORM_LIBS ole32 avrt winhttp mfplat mfreadwrite mfuuid dxgi)
elseif(UNIX AND NOT APPLE AND NOT ANDROID)
    list(APPEND ZLAF_PLATFORM_LIBS ${CMAKE_DL_LIBS})
endif()

set(ZLAF_HWINFO_LIBS "")
set(ZLAF_HAS_HWINFO_DEF "")
set(ZLAF_VENDORED_HWINFO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/hwinfo/prebuilt/lib/cmake")
set(ZLAF_HWINFO_PREBUILT_READY FALSE)
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/hwinfo/prebuilt/lib/hwinfo_cpu.lib")
    # Prebuilt hwinfo_cpu.lib is Release /MT; skip in single-config Debug and guard multi-config Debug via generator expressions.
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(ZLAF_HWINFO_PREBUILT_READY TRUE)
    endif()
elseif(UNIX AND NOT APPLE AND NOT ANDROID AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/hwinfo/prebuilt/lib/libhwinfo_cpu.a")
    set(ZLAF_HWINFO_PREBUILT_READY TRUE)
endif()

if(NOT ANDROID)
    if(ZLAF_HWINFO_PREBUILT_READY)
        find_package(lfreist-hwinfo CONFIG QUIET PATHS "${ZLAF_VENDORED_HWINFO_DIR}" NO_DEFAULT_PATH)
    elseif(NOT (WIN32 AND CMAKE_BUILD_TYPE STREQUAL "Debug"))
        find_package(lfreist-hwinfo CONFIG QUIET)
    endif()
    if(lfreist-hwinfo_FOUND)
        if(WIN32 AND ZLAF_HWINFO_PREBUILT_READY)
            list(APPEND ZLAF_HWINFO_LIBS
                "$<$<NOT:$<CONFIG:Debug>>:lfreist-hwinfo::cpu>"
                "$<$<NOT:$<CONFIG:Debug>>:lfreist-hwinfo::ram>"
            )
            set(ZLAF_HAS_HWINFO_DEF "$<$<NOT:$<CONFIG:Debug>>:ZLAF_HAS_HWINFO=1>")
        else()
            list(APPEND ZLAF_HWINFO_LIBS lfreist-hwinfo::cpu lfreist-hwinfo::ram)
            set(ZLAF_HAS_HWINFO_DEF "ZLAF_HAS_HWINFO=1")
        endif()
    endif()
endif()

# Static library for native C++ tools, desktop GUI apps, and CTest suite
add_library(7zlaf_static STATIC ${ZLAF_CORE_SOURCES})
target_include_directories(7zlaf_static
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR} ${ZLAF_OPUS_INCLUDE_DIR}
)
target_link_libraries(7zlaf_static PUBLIC ${ZLAF_LZMA_TARGET} Threads::Threads ${ZLAF_PLATFORM_LIBS} ${ZLAF_HWINFO_LIBS} PRIVATE ${ZLAF_OPUS_TARGET})
if(ZLAF_HAS_OPUS_DEF)
    target_compile_definitions(7zlaf_static PRIVATE ${ZLAF_HAS_OPUS_DEF})
endif()
if(ZLAF_HAS_HWINFO_DEF)
    target_compile_definitions(7zlaf_static PRIVATE ${ZLAF_HAS_HWINFO_DEF})
endif()
if(MSVC)
    target_compile_definitions(7zlaf_static PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_compile_options(7zlaf_static PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
else()
    target_compile_options(7zlaf_static PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
endif()

# Shared library (7zlaf_core.dll / lib7zlaf_core.so) for desktop FFI & Android NDK JNI
add_library(7zlaf_core SHARED ${ZLAF_CORE_SOURCES})
target_compile_definitions(7zlaf_core PRIVATE ZLAF_BUILD_SHARED)
if(ZLAF_HAS_OPUS_DEF)
    target_compile_definitions(7zlaf_core PRIVATE ${ZLAF_HAS_OPUS_DEF})
endif()
if(ZLAF_HAS_HWINFO_DEF)
    target_compile_definitions(7zlaf_core PRIVATE ${ZLAF_HAS_HWINFO_DEF})
endif()
target_include_directories(7zlaf_core
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR} ${ZLAF_OPUS_INCLUDE_DIR}
)
target_link_libraries(7zlaf_core PRIVATE ${ZLAF_LZMA_TARGET} ${ZLAF_OPUS_TARGET} Threads::Threads ${ZLAF_PLATFORM_LIBS} ${ZLAF_HWINFO_LIBS})
set_target_properties(7zlaf_core PROPERTIES PREFIX "")
if(UNIX AND NOT APPLE AND NOT ANDROID)
    set_target_properties(7zlaf_core PROPERTIES PREFIX "lib")
endif()
if(MSVC)
    target_compile_definitions(7zlaf_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_compile_options(7zlaf_core PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
else()
    target_compile_options(7zlaf_core PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
endif()

if(ZLAF_BUILD_CLI)
    add_executable(7zlaf-cli apps/cli/zlaf_cli.cpp)
    target_link_libraries(7zlaf-cli PRIVATE 7zlaf_static)
    if(MSVC)
        target_compile_definitions(7zlaf-cli PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(7zlaf-cli PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
    else()
        target_compile_options(7zlaf-cli PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
    endif()
    # Phase 5.3: playback harness aliases the CLI (--headless-playback-test / --sink null).
    add_custom_target(7zlaf-playback-harness DEPENDS 7zlaf-cli)
endif()

# Toolkit-free C++23 Studio domain logic & OS platform bridges (built whenever GUI or Tests are enabled)
if((ZLAF_BUILD_GUI OR ZLAF_BUILD_TESTS) AND NOT ANDROID)
    add_library(zlaf_studio_logic STATIC
        apps/studio/logic/studio_json.cpp
        apps/studio/logic/studio_settings.cpp
        apps/studio/logic/studio_track_readout.cpp
        apps/studio/logic/studio_hydrator.cpp
        apps/studio/logic/studio_encoder_log.cpp
        apps/studio/logic/studio_diagnostics.cpp
        apps/studio/logic/aero_backdrop_renderer.cpp
        apps/studio/logic/studio_image_blur.cpp
        apps/studio/logic/studio_album.cpp
        apps/studio/logic/studio_player.cpp
        apps/studio/logic/studio_cd_rip.cpp
    )
    target_include_directories(zlaf_studio_logic PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
    )
    if(WIN32)
        set_target_properties(zlaf_studio_logic PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
        )
        target_compile_definitions(zlaf_studio_logic
            PUBLIC ZLAF_USE_SHARED
            PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
        )
        target_link_libraries(zlaf_studio_logic PUBLIC 7zlaf_core PRIVATE shell32 ole32 advapi32 user32)
        if(MSVC)
            target_compile_options(zlaf_studio_logic PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
        endif()
    else()
        target_link_libraries(zlaf_studio_logic PUBLIC 7zlaf_static Threads::Threads)
        target_compile_options(zlaf_studio_logic PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
    endif()

    add_library(zlaf_studio_platform STATIC
        apps/studio/platform/win_platform_bridge.cpp
        apps/studio/platform/linux_platform_bridge.cpp
        apps/studio/platform/linux_mpris.cpp
    )
    target_include_directories(zlaf_studio_platform PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
    )
    target_link_libraries(zlaf_studio_platform PUBLIC zlaf_studio_logic)
    if(WIN32)
        set_target_properties(zlaf_studio_platform PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
        )
        target_compile_definitions(zlaf_studio_platform PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(zlaf_studio_platform PUBLIC dwmapi shell32 ole32 oleaut32 runtimeobject windowscodecs user32 gdi32)
        if(MSVC)
            target_compile_options(zlaf_studio_platform PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
        endif()
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(ZLAF_GDK_PIXBUF QUIET gdk-pixbuf-2.0)
        endif()
        if(ZLAF_GDK_PIXBUF_FOUND)
            message(STATUS "Linux studio artwork decode: gdk-pixbuf-2.0")
            target_include_directories(zlaf_studio_platform SYSTEM PRIVATE ${ZLAF_GDK_PIXBUF_INCLUDE_DIRS})
            target_compile_definitions(zlaf_studio_platform PRIVATE ZLAF_HAS_GDK_PIXBUF=1)
            target_link_libraries(zlaf_studio_platform PUBLIC ${ZLAF_GDK_PIXBUF_LIBRARIES})
            target_link_directories(zlaf_studio_platform PUBLIC ${ZLAF_GDK_PIXBUF_LIBRARY_DIRS})
        else()
            message(WARNING "gdk-pixbuf-2.0 not found; Linux cover-art decode (and --self-test) will fail. Install libgdk-pixbuf2.0-dev.")
        endif()
        if(PkgConfig_FOUND)
            pkg_check_modules(ZLAF_GIO QUIET gio-2.0)
        endif()
        if(ZLAF_GIO_FOUND)
            message(STATUS "Linux file pickers: xdg-desktop-portal FileChooser fallback via gio-2.0")
            target_include_directories(zlaf_studio_platform SYSTEM PRIVATE ${ZLAF_GIO_INCLUDE_DIRS})
            target_compile_definitions(zlaf_studio_platform PRIVATE ZLAF_HAS_GIO=1)
            target_link_libraries(zlaf_studio_platform PUBLIC ${ZLAF_GIO_LIBRARIES})
            target_link_directories(zlaf_studio_platform PUBLIC ${ZLAF_GIO_LIBRARY_DIRS})
        endif()
        target_link_libraries(zlaf_studio_platform PUBLIC ${CMAKE_DL_LIBS})
        target_compile_options(zlaf_studio_platform PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
    endif()
endif()

if(ZLAF_BUILD_GUI AND NOT ANDROID)
    string(TOLOWER "${ZLAF_STUDIO_UI}" ZLAF_EFF_STUDIO_UI)
    if(ZLAF_EFF_STUDIO_UI STREQUAL "auto")
        # Prefer Slint (ADR-002) when package or FetchContent prerequisites are available.
        set(_zlaf_slint_ready FALSE)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio/slint/zlaf_slint_main.cpp" AND
           EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio/slint/studio_shell.slint")
            find_package(Slint QUIET)
            if(Slint_FOUND)
                set(_zlaf_slint_ready TRUE)
            else()
                find_program(_zlaf_auto_rustc rustc)
                find_program(_zlaf_auto_cargo cargo)
                if(_zlaf_auto_rustc AND _zlaf_auto_cargo)
                    set(_zlaf_slint_ready TRUE)
                endif()
            endif()
        endif()
        if(_zlaf_slint_ready)
            set(ZLAF_EFF_STUDIO_UI "slint")
        else()
            message(FATAL_ERROR
                "ZLAF_STUDIO_UI=auto requires Slint (installed package via find_package(Slint), or rustc+cargo "
                "for FetchContent). Install Rust from https://rustup.rs/ or set CMAKE_PREFIX_PATH to a Slint "
                "install. Optional dual-track: -DZLAF_STUDIO_UI=qt or win32.")
        endif()
    endif()
    if(ZLAF_EFF_STUDIO_UI STREQUAL "upp")
        message(FATAL_ERROR
            "ZLAF_STUDIO_UI=upp has been removed. Ultimate++ is retired; use slint (default) or qt/win32.")
    endif()
    message(STATUS "Selected 7ZLAF Studio UI frontend: ${ZLAF_EFF_STUDIO_UI} (from ZLAF_STUDIO_UI=${ZLAF_STUDIO_UI})")

    if(ZLAF_EFF_STUDIO_UI STREQUAL "slint")
        include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SlintGui.cmake")
    elseif(ZLAF_EFF_STUDIO_UI STREQUAL "qt")
        find_package(Qt6 COMPONENTS Widgets REQUIRED)
        message(STATUS "Building Studio against Qt ${Qt6_VERSION}")
        set(ZLAF_QT_SOURCES
            apps/studio/zlaf_qt_studio.cpp
            apps/studio/zlaf_qt_widgets.cpp
            apps/studio/zlaf_qt_media.cpp
            apps/studio/zlaf_qt_track_readout.cpp
            apps/studio/zlaf_qt_pages.cpp
            apps/studio/zlaf_qt_setup.cpp
            apps/studio/zlaf_qt_window.cpp
            apps/studio/zlaf_qt_encoder_log.cpp
            apps/studio/zlaf_qt_hydrator.cpp
            apps/studio/zlaf_qt_resources.qrc
            apps/studio/zlaf_qt_styles.hpp
            apps/studio/zlaf_qt_ui_guard.hpp
            apps/studio/zlaf_qt_encoder_log.hpp
            apps/studio/zlaf_qt_hydrator.hpp
            apps/studio/zlaf_qt_widgets.hpp
            apps/studio/zlaf_qt_media.hpp
            apps/studio/zlaf_qt_track_readout.hpp
            apps/studio/zlaf_qt_pages.hpp
            apps/studio/zlaf_qt_setup.hpp
            apps/studio/zlaf_qt_window.hpp
        )
        if(WIN32)
            add_executable(7ZLAF-Studio WIN32
                ${ZLAF_QT_SOURCES}
                apps/studio/zlaf_qt_win_media.cpp
                apps/studio/zlaf_qt_win_media.hpp
                apps/studio/win32/zlaf_studio.rc
                apps/studio/win32/app.manifest
            )
            set_target_properties(7ZLAF-Studio PROPERTIES
                AUTOMOC ON
                AUTORCC ON
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
            )
            target_compile_definitions(7ZLAF-Studio PRIVATE
                ZLAF_USE_SHARED
                NOMINMAX
                WIN32_LEAN_AND_MEAN
                _CRT_SECURE_NO_WARNINGS
            )
            target_include_directories(7ZLAF-Studio PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
                "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
            )
            target_link_libraries(7ZLAF-Studio PRIVATE zlaf_studio_logic zlaf_studio_platform 7zlaf_core Qt6::Widgets dwmapi shell32 ole32 oleaut32 runtimeobject user32)
            if(MSVC)
                target_compile_options(7ZLAF-Studio PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
            endif()
        else()
            add_executable(7zlaf-studio ${ZLAF_QT_SOURCES})
            set_target_properties(7zlaf-studio PROPERTIES
                AUTOMOC ON
                AUTORCC ON
            )
            target_include_directories(7zlaf-studio PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/include"
                "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
            )
            target_link_libraries(7zlaf-studio PRIVATE zlaf_studio_logic zlaf_studio_platform 7zlaf_static Qt6::Widgets)
            target_compile_options(7zlaf-studio PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
        endif()
    elseif(ZLAF_EFF_STUDIO_UI STREQUAL "win32" AND WIN32)
        add_executable(7ZLAF-Studio WIN32
            apps/studio/win32/zlaf_win32_studio.cpp
            apps/studio/win32/zlaf_studio.rc
            apps/studio/win32/app.manifest
        )
        target_include_directories(7ZLAF-Studio PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/include"
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
        )
        target_link_libraries(7ZLAF-Studio PRIVATE
            7zlaf_static
            comctl32
            uxtheme
            dwmapi
            windowscodecs
            msimg32
            gdi32
            user32
            shell32
            comdlg32
            ole32
        )
        if(MSVC)
            target_compile_definitions(7ZLAF-Studio PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
            target_compile_options(7ZLAF-Studio PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
        endif()
    else()
        message(FATAL_ERROR "Unsupported ZLAF_STUDIO_UI='${ZLAF_STUDIO_UI}' for current platform.")
    endif()
endif()

if(ZLAF_BUILD_TESTS)
    enable_testing()
    add_executable(test_lib7zlaf tests/cpp/test_lib7zlaf.cpp)
    target_include_directories(test_lib7zlaf PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR})
    target_link_libraries(test_lib7zlaf PRIVATE 7zlaf_static)
    if(MSVC)
        target_compile_definitions(test_lib7zlaf PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(test_lib7zlaf PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
    else()
        target_compile_options(test_lib7zlaf PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
    endif()
    add_test(NAME test_lib7zlaf COMMAND test_lib7zlaf)

    add_executable(test_album_container tests/cpp/test_album_container.cpp)
    target_include_directories(test_album_container PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR})
    target_link_libraries(test_album_container PRIVATE 7zlaf_static)
    if(MSVC)
        target_compile_definitions(test_album_container PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(test_album_container PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
    else()
        target_compile_options(test_album_container PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
        if(ZLAF_ENABLE_SANITIZERS)
            target_compile_options(test_album_container PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(test_album_container PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
    add_test(NAME test_album_container COMMAND test_album_container)

    add_executable(test_v7_codec tests/cpp/test_v7_codec.cpp)
    target_include_directories(test_v7_codec PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR})
    target_link_libraries(test_v7_codec PRIVATE 7zlaf_static)
    if(MSVC)
        target_compile_definitions(test_v7_codec PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
        target_compile_options(test_v7_codec PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
    else()
        target_compile_options(test_v7_codec PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
        if(ZLAF_ENABLE_SANITIZERS)
            target_compile_options(test_v7_codec PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(test_v7_codec PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
    add_test(NAME test_v7_codec COMMAND test_v7_codec)

    if(TARGET zlaf_studio_logic AND TARGET zlaf_studio_platform)
        add_executable(test_studio_logic tests/cpp/test_studio_logic.cpp)
        target_link_libraries(test_studio_logic PRIVATE zlaf_studio_logic zlaf_studio_platform)
        if(WIN32)
            set_target_properties(test_studio_logic PROPERTIES
                MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
            )
            if(MSVC)
                target_compile_definitions(test_studio_logic PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
                target_compile_options(test_studio_logic PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
            endif()
        else()
            target_compile_options(test_studio_logic PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O3>)
        endif()
        add_test(NAME test_studio_logic COMMAND test_studio_logic)
    endif()

    if(TARGET 7ZLAF-Studio AND NOT ZLAF_EFF_STUDIO_UI STREQUAL "win32")
        add_test(NAME test_7zlaf_studio_gui COMMAND 7ZLAF-Studio --self-test)
        # Changelog / license assets live under the source tree; CTest's default
        # cwd is the build dir, so pin WORKING_DIRECTORY for asset discovery.
        set_tests_properties(test_7zlaf_studio_gui PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        )
    elseif(TARGET 7zlaf-studio)
        add_test(NAME test_7zlaf_studio_gui COMMAND 7zlaf-studio --self-test)
        set_tests_properties(test_7zlaf_studio_gui PROPERTIES
            WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        )
    endif()
endif()

if(ZLAF_ENABLE_FUZZING AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_executable(fuzz_container_parser tests/cpp/fuzz_container_parser.cpp)
    target_include_directories(fuzz_container_parser PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" ${ZLAF_LZMA_INCLUDE_DIR})
    target_link_libraries(fuzz_container_parser PRIVATE 7zlaf_static)
    target_compile_options(fuzz_container_parser PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer -O1)
    target_link_options(fuzz_container_parser PRIVATE -fsanitize=fuzzer,address,undefined)
endif()

if(WIN32)
    if(TARGET 7ZLAF-Studio)
        install(TARGETS 7ZLAF-Studio RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
    if(TARGET 7zlaf_core)
        install(TARGETS 7zlaf_core
            RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
            LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        )
    endif()
    if(TARGET 7zlaf-cli)
        install(TARGETS 7zlaf-cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
elseif(UNIX AND NOT APPLE AND NOT ANDROID)
    if(TARGET 7zlaf-studio)
        install(TARGETS 7zlaf-studio RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
    if(TARGET 7zlaf-cli)
        install(TARGETS 7zlaf-cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    endif()
    install(PROGRAMS
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/flatpak/zlaf-studio-launcher"
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
        RENAME zlaf-studio
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/full-changelog.html"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/default-album-art.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zlaf-studio"
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/flatpak/com.github.TenPandaBNM.ZLAFStudio.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications"
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/flatpak/com.github.TenPandaBNM.ZLAFStudio.appdata.xml"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo"
        RENAME com.github.TenPandaBNM.ZLAFStudio.metainfo.xml
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/linux/flatpak/com.github.TenPandaBNM.ZLAFStudio.xml"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/mime/packages"
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/7zlaf-studio-icon-512.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/apps"
        RENAME com.github.TenPandaBNM.ZLAFStudio.png
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/7zlaf-studio-icon-512.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/512x512/mimetypes"
        RENAME com.github.TenPandaBNM.ZLAFStudio.png
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/com.github.TenPandaBNM.ZLAFStudio"
        RENAME LICENSE.txt
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/com.github.TenPandaBNM.ZLAFStudio"
        RENAME NOTICE.txt
    )
    install(FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/liblzma-COPYING.0BSD.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/lfreist-hwinfo-MIT.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/SVGRepo-Orchid-MIT.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/hwinfo/PCI-IDS-LICENSE.txt"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/com.github.TenPandaBNM.ZLAFStudio"
    )
    if(ZLAF_EFF_STUDIO_UI STREQUAL "slint")
        install(FILES
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/Slint-Royalty-Free-2.0.txt"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/com.github.TenPandaBNM.ZLAFStudio"
        )
    elseif(ZLAF_EFF_STUDIO_UI STREQUAL "qt")
        install(FILES
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/LGPL-3.0.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/GPL-3.0.txt"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/Qt6-LGPL-NOTICE.txt"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/com.github.TenPandaBNM.ZLAFStudio"
        )
    endif()
endif()
