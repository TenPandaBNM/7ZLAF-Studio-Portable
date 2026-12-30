# Slint 1.x CMake integration for 7ZLAF Studio (ADR-002 Royalty-Free Desktop 2.0)
# Prefer an installed package; otherwise FetchContent release/1 (requires rustc + cargo).

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio/slint/zlaf_slint_main.cpp")
    message(FATAL_ERROR "Slint Studio sources missing under apps/studio/slint/")
endif()
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio/slint/studio_shell.slint")
    message(FATAL_ERROR "Missing apps/studio/slint/studio_shell.slint")
endif()
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio/slint/album_scrubber.slint")
    message(FATAL_ERROR "Missing apps/studio/slint/album_scrubber.slint")
endif()
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio/slint/album_dialogs.slint")
    message(FATAL_ERROR "Missing apps/studio/slint/album_dialogs.slint")
endif()

find_package(Slint QUIET)
set(ZLAF_SLINT_VIA_FETCH FALSE)
if(NOT Slint_FOUND)
    option(ZLAF_SLINT_FETCH "FetchContent Slint (GIT_TAG release/1) when find_package fails" ON)
    if(NOT ZLAF_SLINT_FETCH)
        find_package(Slint REQUIRED)
    else()
        find_program(ZLAF_RUSTC rustc)
        find_program(ZLAF_CARGO cargo)
        if(NOT ZLAF_RUSTC OR NOT ZLAF_CARGO)
            message(FATAL_ERROR
                "ZLAF_STUDIO_UI=slint requires either an installed Slint package "
                "(find_package(Slint)) or rustc+cargo for FetchContent. "
                "Install Rust from https://rustup.rs/ or set CMAKE_PREFIX_PATH to a Slint install.")
        endif()
        include(FetchContent)
        # Keep FetchContent quiet about already-populated trees on reconfigure.
        FetchContent_Declare(
            Slint
            GIT_REPOSITORY https://github.com/slint-ui/slint.git
            GIT_TAG release/1
            SOURCE_SUBDIR api/cpp
        )
        FetchContent_MakeAvailable(Slint)
        set(ZLAF_SLINT_VIA_FETCH TRUE)
        if(NOT TARGET Slint::Slint)
            message(FATAL_ERROR "FetchContent Slint completed but Slint::Slint target is missing.")
        endif()
    endif()
endif()

if(Slint_FOUND)
    message(STATUS "Building Studio against installed Slint ${Slint_VERSION}")
elseif(ZLAF_SLINT_VIA_FETCH)
    message(STATUS "Building Studio against FetchContent Slint (GIT_TAG release/1)")
endif()

set(ZLAF_SLINT_SOURCES
    apps/studio/slint/zlaf_slint_main.cpp
    apps/studio/slint/zlaf_slint_bridge.cpp
    apps/studio/slint/zlaf_slint_bridge.hpp
    apps/studio/slint/zlaf_slint_cd_rip.cpp
    apps/studio/slint/zlaf_slint_cd_rip.hpp
    apps/studio/slint/zlaf_slint_v6_library.cpp
    apps/studio/slint/zlaf_slint_v6_library.hpp
)

if(WIN32)
    add_executable(7ZLAF-Studio WIN32
        ${ZLAF_SLINT_SOURCES}
        apps/studio/win32/zlaf_studio.rc
        apps/studio/win32/app.manifest
    )
    set_target_properties(7ZLAF-Studio PROPERTIES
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
    target_link_libraries(7ZLAF-Studio PRIVATE
        zlaf_studio_logic
        zlaf_studio_platform
        7zlaf_core
        Slint::Slint
        # winit (Slint backend) needs Imm* from imm32 on Windows static link
        imm32
        shell32
    )
    if(MSVC)
        target_compile_options(7ZLAF-Studio PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
    endif()
    # mini_player.slint, album_scrubber.slint, and album_dialogs.slint are imported and
    # re-exported by studio_shell.slint (one compilation unit). Do not add them as extra
    # roots or Theme/Palette will split.
    if(SLINT_FEATURE_SYSTEM_TESTING)
        set(SLINT_COMPILER_ENV_VARS "SLINT_EMIT_DEBUG_INFO=1")
    endif()
    slint_target_sources(7ZLAF-Studio
        apps/studio/slint/studio_shell.slint
        NAMESPACE zlaf::slint_ui
        COMPILATION_UNITS 16
    )
    # Embed @image-url assets (original app logo PNG, Orchid icons) so title-bar /
    # taskbar icons work without the source-tree path surviving into MSI builds.
    set_property(TARGET 7ZLAF-Studio PROPERTY SLINT_EMBED_RESOURCES embed-files)
    # Copy Slint (and other) runtime DLLs next to the executable on Windows.
    add_custom_command(TARGET 7ZLAF-Studio POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:7ZLAF-Studio>
            $<TARGET_FILE_DIR:7ZLAF-Studio>
        COMMAND_EXPAND_LISTS
    )
else()
    find_package(Fontconfig REQUIRED)
    # Attach Fontconfig to the corrosion static target so GNU ld sees
    # -lfontconfig *after* libslint_cpp.a (fontique Fc* refs). Linking
    # Fontconfig only on 7zlaf-studio lets CMake place it before the archive.
    if(TARGET slint_cpp)
        target_link_libraries(slint_cpp INTERFACE Fontconfig::Fontconfig)
    endif()
    add_executable(7zlaf-studio ${ZLAF_SLINT_SOURCES})
    target_include_directories(7zlaf-studio PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
    )
    target_link_libraries(7zlaf-studio PRIVATE
        zlaf_studio_logic
        zlaf_studio_platform
        7zlaf_static
        Slint::Slint
    )
    if(NOT TARGET slint_cpp)
        # Installed Slint package path: keep an explicit trailing link.
        target_link_libraries(7zlaf-studio PRIVATE Fontconfig::Fontconfig)
    endif()
    target_compile_options(7zlaf-studio PRIVATE -Wall -Wextra $<$<NOT:$<CONFIG:Debug>>:-O2;-g0>)
    # mini_player.slint, album_scrubber.slint, and album_dialogs.slint are re-exported by studio_shell.slint (one compilation unit).
    if(SLINT_FEATURE_SYSTEM_TESTING)
        set(SLINT_COMPILER_ENV_VARS "SLINT_EMIT_DEBUG_INFO=1")
    endif()
    slint_target_sources(7zlaf-studio
        apps/studio/slint/studio_shell.slint
        NAMESPACE zlaf::slint_ui
        COMPILATION_UNITS 16
    )
    set(_zlaf_slint_gen_shards "")
    foreach(_idx RANGE 1 16)
        list(APPEND _zlaf_slint_gen_shards "${CMAKE_CURRENT_BINARY_DIR}/slint_generated_studio_shell_${_idx}.cpp")
    endforeach()
    set_source_files_properties(${_zlaf_slint_gen_shards} PROPERTIES
        COMPILE_OPTIONS "$<$<NOT:$<CONFIG:Debug>>:-O1;-g0>"
    )
    set_property(TARGET 7zlaf-studio PROPERTY SLINT_EMBED_RESOURCES embed-files)
endif()
