cmake_minimum_required(VERSION 3.22)
project(PlaybackHarnessHardwareInfo LANGUAGES CXX)

include(FetchContent)
set(HWINFO_SHARED OFF CACHE BOOL "" FORCE)
set(HWINFO_STATIC ON CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES ON CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
FetchContent_Declare(hwinfo
	GIT_REPOSITORY https://github.com/lfreist/hwinfo.git
	GIT_TAG 1a77a8088919b98b417ab3ffd0ac5d0eb3a6ba96
)
FetchContent_MakeAvailable(hwinfo)
