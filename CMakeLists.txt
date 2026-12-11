cmake_minimum_required(VERSION 3.16)
cmake_policy(SET CMP0091 NEW)

# Global build parameters. Optional features are configurable via additional
# BESPOKE_* variables defined in their respective subdirs.
set(BESPOKE_IOS FALSE)
set(BESPOKE_ANDROID FALSE)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(BESPOKE_IOS TRUE)
    set(BESPOKE_DESKTOP FALSE)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Android")
    # configured by gradle (scripts/android), not directly
    set(BESPOKE_ANDROID TRUE)
    set(BESPOKE_DESKTOP FALSE)
else()
    set(BESPOKE_DESKTOP TRUE)
endif()

option(BESPOKE_NIGHTLY "Automated build from github" OFF)
option(BESPOKE_PORTABLE "Create a self-contained build that ships all dependencies" OFF)
set(BESPOKE_JUCE_LOCATION "${CMAKE_SOURCE_DIR}/libs/JUCE" CACHE STRING "Path to JUCE library source tree")
set(BESPOKE_PYTHON_ROOT "" CACHE STRING "Python search path. Override as needed.")
set(BESPOKE_VST2_SDK_LOCATION "" CACHE STRING "Steinberg VST2 SDK directory for non-FOSS builds")
set(BESPOKE_ASIO_SDK_LOCATION "" CACHE STRING "Steinberg ASIO SDK directory for non-FOSS builds")
set(BESPOKE_SPACEMOUSE_SDK_LOCATION "" CACHE STRING "3Dxware SpaceMouse SDK directory for non-FOSS builds")
option(BESPOKE_SYSTEM_JUCE "Use system installation of juce" OFF)
option(BESPOKE_DEVENDORED_SYSTEM_JUCE "Use system libraries when using system installation of juce" OFF)
option(BESPOKE_SYSTEM_PYBIND11 "Use a system installation of pybind11" OFF)
option(BESPOKE_SYSTEM_JSONCPP "Use system-wide installation of jsoncpp" OFF)
option(BESPOKE_SYSTEM_TUNING_LIBRARY "Use system installation of tuning-library" OFF)
option(BESPOKE_SYSTEM_ABLETONLINK "Use system installation of abletonlink" OFF)
option(BESPOKE_SYSTEM_READERWRITERQUEUE "Use system installation of readerwriterqueue" OFF)
option(BESPOKE_USE_ASAN "Build with ASAN" OFF)
option(BESPOKE_ENABLE_PYTHON "Embed Python for the script module. When off, script modules load but don't run." ${BESPOKE_DESKTOP})
# on iOS only AUv3 (and Apple's built-in AUs) can be hosted, so VST/VST3/LV2 stay desktop only
option(BESPOKE_ENABLE_PLUGIN_HOSTING "Enable hosting VST/VST3/LV2/AU plugins (AU only on iOS)" ON)
if(BESPOKE_ENABLE_PLUGIN_HOSTING AND BESPOKE_DESKTOP)
    set(BESPOKE_HOST_DESKTOP_PLUGIN_FORMATS TRUE)
else()
    set(BESPOKE_HOST_DESKTOP_PLUGIN_FORMATS FALSE)
endif()

# Global CMake options
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # clangd/LSP support
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT BespokeSynth)
if(BESPOKE_IOS)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 13.0 CACHE STRING "Minimum iOS version")
else()
    set(CMAKE_OSX_DEPLOYMENT_TARGET 10.13 CACHE STRING "Minimum macOS version")
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)
endif ()

# use ccache for faster rebuilds when it's installed (only affects Makefile/Ninja generators).
# an explicitly set CMAKE_<LANG>_COMPILER_LAUNCHER takes priority.
option(BESPOKE_USE_CCACHE "Use ccache to speed up rebuilds, if it is installed" ON)
if(BESPOKE_USE_CCACHE)
    find_program(BESPOKE_CCACHE_PROGRAM ccache)
    if(BESPOKE_CCACHE_PROGRAM)
        # ccache only caches files built with a precompiled header (BESPOKE_USE_PCH) with these sloppiness settings.
        # time_macros is safe because the build date comes from the generated VersionInfoBld.cpp, not __DATE__.
        # ccache takes settings ahead of the compiler from 4.8 on, older versions just don't cache those files.
        set(bespokeCcacheLauncher "${BESPOKE_CCACHE_PROGRAM}")
        execute_process(COMMAND "${BESPOKE_CCACHE_PROGRAM}" --version OUTPUT_VARIABLE bespokeCcacheVersionText ERROR_QUIET)
        if(bespokeCcacheVersionText MATCHES "version ([0-9]+\\.[0-9]+)" AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL 4.8)
            list(APPEND bespokeCcacheLauncher "sloppiness=pch_defines,time_macros")
        endif()
        foreach(lang C CXX)
            if(NOT CMAKE_${lang}_COMPILER_LAUNCHER)
                set(CMAKE_${lang}_COMPILER_LAUNCHER "${bespokeCcacheLauncher}")
            endif()
        endforeach()
        message(STATUS "Using ccache: ${BESPOKE_CCACHE_PROGRAM}")
    endif()
endif()

project(BespokeSynth VERSION 1.3.0 LANGUAGES C CXX ASM)

message(STATUS "Build Type: ${CMAKE_BUILD_TYPE}")
math(EXPR BESPOKE_BITNESS "${CMAKE_SIZEOF_VOID_P} * 8" OUTPUT_FORMAT DECIMAL)
message(STATUS "Targeting ${BESPOKE_BITNESS} bit configuration")

# older visual studios (2017, 2019) default to the 32 bit compiler even when targeting x64. its address space is too
# small to map the precompiled header, which fails with C3859 "Failed to create virtual memory for PCH" and C1076
# "internal heap limit reached", so ask for the 64 bit compiler unless a host was picked with -T host=...
if(CMAKE_GENERATOR MATCHES "Visual Studio" AND NOT CMAKE_GENERATOR_TOOLSET MATCHES "host=")
    list(APPEND CMAKE_VS_GLOBALS "PreferredToolArchitecture=x64")
endif()

# Global compile options
add_compile_options(
    # Build with Multiple Processes on Visual Studio
    $<$<CXX_COMPILER_ID:MSVC>:/MP>
    # Set source and executable charsets to UTF-8. Required for building on CJK Windows.
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8>
    )

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(WIN32 AND ${BESPOKE_BITNESS} EQUAL 32)
    add_link_options(
        # Windows 32-bit: Extended address space
        $<$<CXX_COMPILER_ID:MSVC>:/LARGEADDRESSAWARE>
        $<$<BOOL:${MINGW}>:LINKER:--large-address-aware>
        )
endif()

if (BESPOKE_USE_ASAN)
    message( STATUS "BUILDING with ASAN" )
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address)
endif()

if(BESPOKE_NIGHTLY)
    message(STATUS "Nightly build")
endif()

if(BESPOKE_PORTABLE)
    message(STATUS "Portable build enabled")
    if(MINGW)
        message(WARNING "Portable MinGW builds don't ship the runtime DLLs \
        (libgcc_s_seh-1.dll, libstdc++-6.dll, libwinpthread-1.dll). Make sure \
        to copy them to the .exe's directory before distributing this build.")
    endif()
endif()

if(BESPOKE_ENABLE_PYTHON)
    if(BESPOKE_PYTHON_ROOT)
        set(Python_ROOT "${BESPOKE_PYTHON_ROOT}")
        message(STATUS "Overriding Python_ROOT to ${Python_ROOT}")
    endif()
    find_package (Python 3.6 COMPONENTS Interpreter Development REQUIRED)
    message(STATUS "Python version: ${Python_VERSION}")
    message(STATUS "Python executable: ${Python_EXECUTABLE}")
    message(STATUS "Python library: ${Python_LIBRARIES}")
else()
    message(STATUS "Python support disabled")
endif()

if(NOT BESPOKE_ENABLE_PLUGIN_HOSTING)
    message(STATUS "Plugin hosting disabled")
endif()

if(NOT BESPOKE_SYSTEM_JUCE)
  message(STATUS "Using JUCE from ${BESPOKE_JUCE_LOCATION}")
  if(APPLE AND NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
    # JUCE builds its juceaide helper in a separate host configure that doesn't inherit our
    # deployment target. Without one, newer SDKs target the current macOS, where JUCE 7 uses
    # APIs that are obsoleted (a hard error) rather than just deprecated.
    set(ENV{MACOSX_DEPLOYMENT_TARGET} 10.13)
  endif()
  add_subdirectory(${BESPOKE_JUCE_LOCATION} ${CMAKE_BINARY_DIR}/JUCE EXCLUDE_FROM_ALL)
else()
  message(STATUS "Using system provided JUCE")
  find_package(JUCE COMPONENTS REQUIRED)
  if(BESPOKE_DEVENDORED_SYSTEM_JUCE)
    message(STATUS "Using devendored system provided JUCE")
    include(FindPkgConfig)
    pkg_search_module(flac REQUIRED flac)
    pkg_search_module(ogg REQUIRED ogg)
    pkg_search_module(vorbis REQUIRED vorbis vorbisenc vorbisfile)
  endif()
endif()

if(BESPOKE_SYSTEM_JSONCPP)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(JSONCPP REQUIRED jsoncpp)
    include_directories(${JSONCPP_INCLUDE_DIRS})
endif()

if (BESPOKE_VST2_SDK_LOCATION)
    juce_set_vst2_sdk_path(${BESPOKE_VST2_SDK_LOCATION})
    message(STATUS "Enabling VST2 - caution, non FOSS build")
endif()

add_subdirectory(libs)
add_subdirectory(Source)
