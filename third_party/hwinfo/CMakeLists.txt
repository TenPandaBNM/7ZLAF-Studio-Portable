cmake_minimum_required(VERSION 3.22)
project(zlaf_hwinfo LANGUAGES CXX)

option(ZLAF_HWINFO_BUILD_EXAMPLES "Build upstream lfreist/hwinfo example targets (system_info)" OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(HWINFO_STATIC ON CACHE BOOL "" FORCE)
set(HWINFO_SHARED OFF CACHE BOOL "" FORCE)
if(ZLAF_HWINFO_BUILD_EXAMPLES)
	set(BUILD_EXAMPLES ON CACHE BOOL "" FORCE)
else()
	set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
	foreach(component OS COMPUTER MAINBOARD DISK BATTERY NETWORK)
		set(HWINFO_${component} OFF CACHE BOOL "" FORCE)
	endforeach()
	set(HWINFO_GPU_BACKENDS OFF CACHE BOOL "" FORCE)
endif()
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)

include(FetchContent)
FetchContent_Declare(hwinfo
	GIT_REPOSITORY https://github.com/lfreist/hwinfo.git
	GIT_TAG 1a77a8088919b98b417ab3ffd0ac5d0eb3a6ba96
	GIT_PROGRESS TRUE
)
FetchContent_MakeAvailable(hwinfo)
add_executable(zlaf-hwinfo main.cpp)
target_link_libraries(zlaf-hwinfo PRIVATE lfreist-hwinfo::cpu lfreist-hwinfo::ram lfreist-hwinfo::gpu)
if(UNIX AND NOT APPLE)
	target_link_options(zlaf-hwinfo PRIVATE -static-libstdc++ -static-libgcc)
endif()
install(TARGETS zlaf-hwinfo RUNTIME DESTINATION .)
install(FILES "${hwinfo_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME lfreist-hwinfo-MIT.txt)
install(FILES "${hwinfo_SOURCE_DIR}/data/pci.ids" DESTINATION licenses RENAME pci.ids-source.txt)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/PCI-IDS-LICENSE.txt" DESTINATION licenses)
