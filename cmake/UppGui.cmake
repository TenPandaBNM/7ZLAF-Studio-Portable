# Ultimate++ (U++) v2026.1 CMake build integration for 7ZLAF Studio (Unified Windows & Linux pure-C++ frontend)
# Important U++ v2026.1 rules validated in Phase 0 (ADR-001):
#  1. Never pass /utf-8 to U++ TUs on MSVC (Core/Defs.h uses #pragma setlocale("C") -> MSVC C3436).
#  2. Define flagUSEMALLOC and flagSTD_NEWDELETE so U++ shares the standard CRT heap on Windows & Linux.
#  3. Compile .icpp registration units directly into the GUI executable so linkers preserve INITBLOCKs.

set(ZLAF_UPP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/upp/uppsrc")
if(NOT EXISTS "${ZLAF_UPP_ROOT}/CtrlLib/CtrlLib.upp")
    message(FATAL_ERROR "Vendored Ultimate++ sources not found at ${ZLAF_UPP_ROOT}")
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(ZLAF_ASSET_PYTHON "${Python3_EXECUTABLE}")
if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.windows-build-venv/Scripts/python.exe")
    set(ZLAF_ASSET_PYTHON "${CMAKE_CURRENT_SOURCE_DIR}/.windows-build-venv/Scripts/python.exe")
endif()

set(ZLAF_UPP_CFG_DIR "${CMAKE_CURRENT_BINARY_DIR}/upp_cfg")
file(MAKE_DIRECTORY "${ZLAF_UPP_CFG_DIR}")

set(ZLAF_UPP_CONFIG_H "${ZLAF_UPP_CFG_DIR}/uppconfig.h")
if(WIN32)
    set(ZLAF_UPP_CONFIG_CONTENT
        "#ifndef flagGUI\n#define flagGUI\n#endif\n"
        "#ifndef flagMT\n#define flagMT\n#endif\n"
        "#ifndef flagWIN32\n#define flagWIN32\n#endif\n"
        "#ifndef flagWIN10\n#define flagWIN10\n#endif\n"
        "#ifndef flagMSC\n#define flagMSC\n#endif\n"
        "#ifndef flagUSEMALLOC\n#define flagUSEMALLOC\n#endif\n"
        "#ifndef flagSTD_NEWDELETE\n#define flagSTD_NEWDELETE\n#endif\n"
    )
else()
    set(ZLAF_UPP_CONFIG_CONTENT
        "#ifndef flagGUI\n#define flagGUI\n#endif\n"
        "#ifndef flagMT\n#define flagMT\n#endif\n"
        "#ifndef flagPOSIX\n#define flagPOSIX\n#endif\n"
        "#ifndef flagLINUX\n#define flagLINUX\n#endif\n"
        "#ifndef flagGCC\n#define flagGCC\n#endif\n"
        "#ifndef flagWAYLAND\n#define flagWAYLAND\n#endif\n"
        "#ifndef flagUSEMALLOC\n#define flagUSEMALLOC\n#endif\n"
        "#ifndef flagSTD_NEWDELETE\n#define flagSTD_NEWDELETE\n#endif\n"
    )
endif()
string(CONCAT ZLAF_UPP_CONFIG_TEXT ${ZLAF_UPP_CONFIG_CONTENT})
set(_zlaf_upp_write_cfg TRUE)
if(EXISTS "${ZLAF_UPP_CONFIG_H}")
    file(READ "${ZLAF_UPP_CONFIG_H}" _zlaf_upp_cur_cfg)
    if(_zlaf_upp_cur_cfg STREQUAL ZLAF_UPP_CONFIG_TEXT)
        set(_zlaf_upp_write_cfg FALSE)
    endif()
endif()
if(_zlaf_upp_write_cfg)
    file(WRITE "${ZLAF_UPP_CONFIG_H}" "${ZLAF_UPP_CONFIG_TEXT}")
endif()

set(ZLAF_UPP_GUIPLATFORM_H "${ZLAF_UPP_CFG_DIR}/guiplatform.h")
if(NOT EXISTS "${ZLAF_UPP_GUIPLATFORM_H}")
    file(WRITE "${ZLAF_UPP_GUIPLATFORM_H}" "// Default Ultimate++ guiplatform.h\n")
endif()

set(ZLAF_UPP_EMBEDDED_ASSETS_H "${ZLAF_UPP_CFG_DIR}/zlaf_upp_embedded_assets.hpp")
file(GLOB ZLAF_UPP_SVG_ICON_INPUTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/*.svg"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/svgrepo/*.svg"
)
set(ZLAF_UPP_ASSET_INPUTS
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/default-album-art.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/7zlaf-studio-icon-512.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/full-changelog.html"
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/NOTICE"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/UltimatePP-BSD-2-Clause.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/SVGRepo-Orchid-MIT.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/liblzma-COPYING.0BSD.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/licenses/lfreist-hwinfo-MIT.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/hwinfo/PCI-IDS-LICENSE.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_studio_assets.py"
    ${ZLAF_UPP_SVG_ICON_INPUTS}
)

add_custom_command(
    OUTPUT "${ZLAF_UPP_EMBEDDED_ASSETS_H}"
    COMMAND "${ZLAF_ASSET_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed_studio_assets.py"
            "${CMAKE_CURRENT_SOURCE_DIR}" "${ZLAF_UPP_EMBEDDED_ASSETS_H}"
    DEPENDS ${ZLAF_UPP_ASSET_INPUTS}
    COMMENT "Generating embedded assets & licence texts header for 7ZLAF-Studio (Ultimate++)"
    VERBATIM
)

function(zlaf_collect_upp_package pkg_rel out_srcs_var out_icpps_var)
    set(pkg_dir "${ZLAF_UPP_ROOT}/${pkg_rel}")
    get_filename_component(pkg_name "${pkg_rel}" NAME)
    file(READ "${pkg_dir}/${pkg_name}.upp" upp_raw)
    string(REPLACE "\r\n" "\n" upp_norm "${upp_raw}")
    string(REPLACE ";" "__SEMI__" upp_safe "${upp_norm}")
    string(REGEX MATCHALL "\nfile[\n\t ]+([^_]|_[^_])*__SEMI__" file_blocks "${upp_safe}")

    set(collected_srcs "")
    set(collected_icpps "")
    foreach(block IN LISTS file_blocks)
        string(REGEX REPLACE "^\nfile[\n\t ]+" "" body "${block}")
        string(REGEX REPLACE "__SEMI__$" "" body "${body}")
        string(REPLACE "\n" ";" lines "${body}")
        foreach(raw_line IN LISTS lines)
            string(STRIP "${raw_line}" token)
            string(REGEX REPLACE ",$" "" token "${token}")
            string(REGEX REPLACE "[ \t]+options.*$" "" token "${token}")
            string(REGEX REPLACE "[ \t]+charset.*$" "" token "${token}")
            string(REGEX REPLACE "[ \t]+optimize_speed.*$" "" token "${token}")
            string(REGEX REPLACE "[ \t]+separator.*$" "" token "${token}")
            string(REPLACE "\\" "/" token "${token}")
            string(STRIP "${token}" token)
            # Exclude unused TrayIcon backends so Linux builds never require libnotify
            if(token MATCHES "^TrayIcon.*\\.cpp$")
                continue()
            endif()
            if(token MATCHES "\\.(cpp|c)$")
                if(EXISTS "${pkg_dir}/${token}")
                    list(APPEND collected_srcs "${pkg_dir}/${token}")
                endif()
            elseif(token MATCHES "\\.icpp$")
                if(EXISTS "${pkg_dir}/${token}")
                    list(APPEND collected_icpps "${pkg_dir}/${token}")
                endif()
            endif()
        endforeach()
    endforeach()

    set(${out_srcs_var} ${collected_srcs} PARENT_SCOPE)
    set(${out_icpps_var} ${collected_icpps} PARENT_SCOPE)
endfunction()

set(ZLAF_UPP_PACKAGES
    Core
    Draw
    Painter
    PdfDraw
    RichText
    CtrlCore
    CtrlLib
    plugin/png
    plugin/bmp
)
if(WIN32)
    list(APPEND ZLAF_UPP_PACKAGES plugin/z)
endif()

set(ZLAF_UPP_LIB_SRCS "")
set(ZLAF_UPP_EXE_ICPPS "")
foreach(upkg IN LISTS ZLAF_UPP_PACKAGES)
    zlaf_collect_upp_package("${upkg}" pkg_srcs pkg_icpps)
    list(APPEND ZLAF_UPP_LIB_SRCS ${pkg_srcs})
    list(APPEND ZLAF_UPP_EXE_ICPPS ${pkg_icpps})
endforeach()

set_source_files_properties(${ZLAF_UPP_EXE_ICPPS} PROPERTIES LANGUAGE CXX)

if(WIN32)
    set(ZLAF_UPP_COMMON_DEFS
        flagGUI
        flagMT
        flagWIN32
        flagWIN10
        flagMSC
        flagUSEMALLOC
        flagSTD_NEWDELETE
        NOMINMAX
        _CRT_SECURE_NO_WARNINGS
    )
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(ZLAF_UPP_GTK REQUIRED
        gtk+-3.0
        gdk-pixbuf-2.0
        freetype2
        fontconfig
        libpng
        zlib
        x11
        xinerama
        xrender
        xft
        xext
    )
    set(ZLAF_UPP_COMMON_DEFS
        flagGUI
        flagMT
        flagPOSIX
        flagLINUX
        flagGCC
        flagWAYLAND
        flagUSEMALLOC
        flagSTD_NEWDELETE
    )
endif()

add_library(upp_toolkit STATIC ${ZLAF_UPP_LIB_SRCS})
target_include_directories(upp_toolkit PUBLIC
    "${ZLAF_UPP_CFG_DIR}"
    "${ZLAF_UPP_ROOT}"
)
target_compile_definitions(upp_toolkit PUBLIC ${ZLAF_UPP_COMMON_DEFS})
if(WIN32)
    set_target_properties(upp_toolkit PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    )
    if(MSVC)
        target_compile_options(upp_toolkit PRIVATE /EHsc /bigobj /W0 $<$<NOT:$<CONFIG:Debug>>:/O2>)
    endif()
else()
    target_include_directories(upp_toolkit SYSTEM PUBLIC ${ZLAF_UPP_GTK_INCLUDE_DIRS})
    target_compile_options(upp_toolkit PRIVATE -w -ffunction-sections -fdata-sections $<$<NOT:$<CONFIG:Debug>>:-O2>)
    target_link_libraries(upp_toolkit PUBLIC ${ZLAF_UPP_GTK_LIBRARIES} Threads::Threads ${CMAKE_DL_LIBS})
    target_link_directories(upp_toolkit PUBLIC ${ZLAF_UPP_GTK_LIBRARY_DIRS})
endif()

set(ZLAF_UPP_APP_SRCS
    apps/studio/upp/zlaf_upp_main.cpp
    apps/studio/upp/zlaf_upp_window.cpp
    apps/studio/upp/zlaf_upp_pages.cpp
    apps/studio/upp/zlaf_upp_dialogs.cpp
    "${ZLAF_UPP_EMBEDDED_ASSETS_H}"
    ${ZLAF_UPP_EXE_ICPPS}
)
set_source_files_properties(apps/studio/upp/zlaf_upp_main.cpp PROPERTIES COMPILE_DEFINITIONS "flagMAIN")

if(WIN32)
    add_executable(7ZLAF-Studio WIN32
        ${ZLAF_UPP_APP_SRCS}
        apps/studio/win32/zlaf_studio.rc
        apps/studio/win32/app.manifest
    )
    set_target_properties(7ZLAF-Studio PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    )
    target_include_directories(7ZLAF-Studio PRIVATE
        "${ZLAF_UPP_CFG_DIR}"
        "${ZLAF_UPP_ROOT}"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
    )
    target_compile_definitions(7ZLAF-Studio PRIVATE
        ZLAF_USE_SHARED
        ${ZLAF_UPP_COMMON_DEFS}
    )
    if(MSVC)
        target_compile_options(7ZLAF-Studio PRIVATE /EHsc /bigobj /W3 $<$<NOT:$<CONFIG:Debug>>:/O2>)
    endif()
    target_link_libraries(7ZLAF-Studio PRIVATE
        upp_toolkit
        zlaf_studio_logic
        zlaf_studio_platform
        7zlaf_core
        kernel32
        user32
        gdi32
        advapi32
        shell32
        winmm
        ole32
        oleaut32
        imm32
        comdlg32
        comctl32
        uxtheme
        msimg32
        dwmapi
        runtimeobject
        windowscodecs
        ws2_32
        usp10
        mpr
    )
else()
    add_executable(7zlaf-studio ${ZLAF_UPP_APP_SRCS})
    target_include_directories(7zlaf-studio PRIVATE
        "${ZLAF_UPP_CFG_DIR}"
        "${ZLAF_UPP_ROOT}"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/apps/studio"
    )
    target_compile_definitions(7zlaf-studio PRIVATE ${ZLAF_UPP_COMMON_DEFS})
    target_compile_options(7zlaf-studio PRIVATE -Wall -Wextra -Wno-psabi $<$<NOT:$<CONFIG:Debug>>:-O3>)
    target_link_options(7zlaf-studio PRIVATE -Wl,--gc-sections)
    target_link_libraries(7zlaf-studio PRIVATE
        upp_toolkit
        zlaf_studio_logic
        zlaf_studio_platform
        7zlaf_static
        ${ZLAF_UPP_GTK_LIBRARIES}
        Threads::Threads
        ${CMAKE_DL_LIBS}
    )
    target_link_directories(7zlaf-studio PRIVATE ${ZLAF_UPP_GTK_LIBRARY_DIRS})
endif()
