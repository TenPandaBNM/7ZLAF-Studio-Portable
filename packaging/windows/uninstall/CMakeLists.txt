# 7ZLAF-Studio-Uninstall.exe: elevated cleanup utility shipped as a standalone optional
# release asset beside the per-user MSI. It is not an installer and not a Burn bundle.
#
# Builds as part of the root project (add_subdirectory) or standalone:
#   cmake -S packaging/windows/uninstall -B build-uninstall -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake_minimum_required(VERSION 3.22)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(zlaf_uninstall LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

if(NOT WIN32)
    message(FATAL_ERROR "7ZLAF-Studio-Uninstall is a Windows-only utility.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "7ZLAF-Studio-Uninstall must be built for 64-bit Windows (x64 MSI registry view).")
endif()

# Product identity comes from the WiX sources so the cleanup targets can never drift
# from what build_msi.ps1 actually ships.
set(_zlaf_wix_dir "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(_zlaf_msi_wxs "${_zlaf_wix_dir}/build_msi.wxs")
set(_zlaf_bundle_wxs "${_zlaf_wix_dir}/build_bundle.wxs")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_zlaf_msi_wxs}" "${_zlaf_bundle_wxs}")

file(READ "${_zlaf_msi_wxs}" _zlaf_msi_text)
string(REGEX MATCH "<Package[^>]*UpgradeCode=\"([0-9A-Fa-f-]+)\"" _zlaf_match "${_zlaf_msi_text}")
if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "Could not read <Package UpgradeCode> from ${_zlaf_msi_wxs}")
endif()
string(TOUPPER "${CMAKE_MATCH_1}" ZLAF_MSI_UPGRADE_CODE)

string(REGEX MATCH "<Package[^>]*Manufacturer=\"([^\"]+)\"" _zlaf_match "${_zlaf_msi_text}")
if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "Could not read <Package Manufacturer> from ${_zlaf_msi_wxs}")
endif()
set(ZLAF_MSI_MANUFACTURER "${CMAKE_MATCH_1}")

string(REGEX MATCH "<Package[^>]*Name=\"([^\"]+) ([0-9][^\" ]*)\"" _zlaf_match "${_zlaf_msi_text}")
if(NOT CMAKE_MATCH_1 OR NOT CMAKE_MATCH_2)
    message(FATAL_ERROR "Could not read '<Package Name=\"<product> <version>\">' from ${_zlaf_msi_wxs}")
endif()
set(ZLAF_MSI_PRODUCT_PREFIX "${CMAKE_MATCH_1}")
set(ZLAF_MSI_DISPLAY_VERSION "${CMAKE_MATCH_2}")
if(ZLAF_MSI_DISPLAY_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)\\.([0-9]+)")
    set(ZLAF_UNINSTALL_RC_VERSION "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},${CMAKE_MATCH_4}")
else()
    set(ZLAF_UNINSTALL_RC_VERSION "0,0,0,0")
endif()

file(READ "${_zlaf_bundle_wxs}" _zlaf_bundle_text)
string(REGEX MATCH "<Bundle[^>]*UpgradeCode=\"([0-9A-Fa-f-]+)\"" _zlaf_match "${_zlaf_bundle_text}")
if(NOT CMAKE_MATCH_1)
    message(FATAL_ERROR "Could not read <Bundle UpgradeCode> from ${_zlaf_bundle_wxs}")
endif()
string(TOUPPER "${CMAKE_MATCH_1}" ZLAF_BUNDLE_UPGRADE_CODE)

get_filename_component(ZLAF_UNINSTALL_ICON "${CMAKE_CURRENT_SOURCE_DIR}/../../../assets/7zlaf-studio.ico" ABSOLUTE)
message(STATUS "7ZLAF-Studio-Uninstall targets MSI UpgradeCode {${ZLAF_MSI_UPGRADE_CODE}}, bundle UpgradeCode {${ZLAF_BUNDLE_UPGRADE_CODE}}, publisher '${ZLAF_MSI_MANUFACTURER}'")

configure_file(zlaf_uninstall_codes.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/zlaf_uninstall_codes.hpp" @ONLY)
configure_file(zlaf_uninstall.rc.in "${CMAKE_CURRENT_BINARY_DIR}/zlaf_uninstall.rc" @ONLY)

add_executable(7ZLAF-Studio-Uninstall
    zlaf_uninstall.cpp
    zlaf_uninstall_guid.hpp
    zlaf_uninstall.manifest
    "${CMAKE_CURRENT_BINARY_DIR}/zlaf_uninstall.rc"
)
target_include_directories(7ZLAF-Studio-Uninstall PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
target_compile_definitions(7ZLAF-Studio-Uninstall PRIVATE NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(7ZLAF-Studio-Uninstall PRIVATE msi advapi32 shell32 ole32 uuid user32)
# Dynamic CRT (/MD) matches 7ZLAF-Studio.exe, 7zlaf_core.dll, and the VC++ 2015-2022 Redistributable x64 prerequisite.
# Drop to the binary dir root so build_msi.ps1 finds it beside 7ZLAF-Studio.exe.
set_target_properties(7ZLAF-Studio-Uninstall PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}>"
)
if(MSVC)
    target_compile_options(7ZLAF-Studio-Uninstall PRIVATE /W4 /utf-8 $<$<NOT:$<CONFIG:Debug>>:/O2> /EHsc)
    # The embedded manifest supplies requireAdministrator; stop link.exe adding its own asInvoker block.
    target_link_options(7ZLAF-Studio-Uninstall PRIVATE /MANIFESTUAC:NO)
endif()

# The tool needs elevation, so CTest covers its packed-GUID logic through a separate binary.
if(ZLAF_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()
    add_executable(test_uninstall_guid test_uninstall_guid.cpp zlaf_uninstall_guid.hpp)
    target_include_directories(test_uninstall_guid PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(test_uninstall_guid PRIVATE NOMINMAX UNICODE _UNICODE)
    if(MSVC)
        target_compile_options(test_uninstall_guid PRIVATE /W4 /utf-8 /EHsc)
    endif()
    add_test(NAME test_uninstall_guid COMMAND test_uninstall_guid)
endif()
