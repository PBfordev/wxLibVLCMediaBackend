###############################################################################
# Name:        FindlibVLC.cmake
# Purpose:     Finds the libVLC SDK
# Author:      PB
# Created:     2026-11-06
# Copyright:   (c) 2026 PB
# Licence:     MIT licence
###############################################################################
#
# Search hints (first match wins):
#   libVLC_ROOT / LIBVLC_ROOT   CMake variable or environment variable
#   vlcLIB_DIR                  environment variable (set by !cmake-*.bat)
#   VLC_SDK_DIR                 CMake variable
#   pkg-config                  on Linux and other Unix systems
#
# The root may be either a directory containing include/ and the .lib directly,
# or a NuGet-style layout with per-architecture subdirectories (x64, x86, arm64),
# e.g. VideoLAN.LibVLC.Windows: <root>/x64/include/vlc/libvlc.h, <root>/x64/libvlc.lib
#
# Result:
#   libVLC_FOUND, libVLC_VERSION, libVLC_INCLUDE_DIR, libVLC_LIBRARY, libVLC_DLL_DIR
#   Imported target libVLC::libVLC

include(FindPackageHandleStandardArgs)

# Architecture subdirectory matching the target platform
if(CMAKE_GENERATOR_PLATFORM)
  string(TOLOWER "${CMAKE_GENERATOR_PLATFORM}" _vlc_plat)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
  # e.g. Ninja on Windows on ARM, which has no generator platform
  set(_vlc_plat "arm64")
elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(_vlc_plat "x64")
else()
  set(_vlc_plat "x86")
endif()
if(_vlc_plat STREQUAL "win32")
  set(_vlc_plat "x86")
endif()

set(_vlc_roots)
foreach(_v libVLC_ROOT LIBVLC_ROOT VLC_SDK_DIR)
  if(${_v})
    list(APPEND _vlc_roots "${${_v}}")
  endif()
endforeach()
foreach(_v libVLC_ROOT LIBVLC_ROOT vlcLIB_DIR)
  if(DEFINED ENV{${_v}})
    file(TO_CMAKE_PATH "$ENV{${_v}}" _p)
    list(APPEND _vlc_roots "${_p}")
  endif()
endforeach()
if(WIN32)
  list(APPEND _vlc_roots "C:/Program Files/VideoLAN/VLC/sdk")
elseif(APPLE)
  # never tested: VLC.app contains libVLC (lib/libvlc.dylib) and its headers (include/)
  list(APPEND _vlc_roots "/Applications/VLC.app/Contents/MacOS" "$ENV{HOME}/Applications/VLC.app/Contents/MacOS")
endif()

set(_vlc_hints)
foreach(_r IN LISTS _vlc_roots)
  list(APPEND _vlc_hints "${_r}/${_vlc_plat}" "${_r}" "${_r}/sdk")
endforeach()

if(UNIX AND NOT APPLE)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(_vlc_pc QUIET libvlc)
  endif()
endif()

find_path(libVLC_INCLUDE_DIR
  NAMES vlc/vlc.h
  HINTS ${_vlc_hints} ${_vlc_pc_INCLUDEDIR} ${_vlc_pc_INCLUDE_DIRS}
  PATH_SUFFIXES include)

find_library(libVLC_LIBRARY
  NAMES libvlc vlc
  HINTS ${_vlc_hints} ${_vlc_pc_LIBDIR} ${_vlc_pc_LIBRARY_DIRS}
  PATH_SUFFIXES lib .)

# Windows only: the folder with the DLLs and plugins/, to copy next to the application
if(WIN32 AND libVLC_LIBRARY)
  get_filename_component(_vlc_libdir "${libVLC_LIBRARY}" DIRECTORY)
  find_path(libVLC_DLL_DIR NAMES libvlc.dll
    HINTS "${_vlc_libdir}" "${_vlc_libdir}/.." "${_vlc_libdir}/../.." "${_vlc_libdir}/../bin"
    NO_DEFAULT_PATH)

  if(NOT libVLC_DLL_DIR)
    message(WARNING "libVLC: libvlc.dll not found near ${libVLC_LIBRARY}, copy the runtime yourself.")
  elseif(NOT EXISTS "${libVLC_DLL_DIR}/plugins")
    message(WARNING "libVLC: no plugins folder in ${libVLC_DLL_DIR}, media will not play without it.")
  endif()
endif()

if(libVLC_INCLUDE_DIR AND EXISTS "${libVLC_INCLUDE_DIR}/vlc/libvlc_version.h")
  file(STRINGS "${libVLC_INCLUDE_DIR}/vlc/libvlc_version.h" _vlc_ver
       REGEX "^# *define +LIBVLC_VERSION_(MAJOR|MINOR|REVISION) +\\(?[0-9]+")
  foreach(_part MAJOR MINOR REVISION)
    string(REGEX MATCH "LIBVLC_VERSION_${_part} +\\(?([0-9]+)" _m "${_vlc_ver}")
    set(_vlc_${_part} "${CMAKE_MATCH_1}")
  endforeach()
  set(libVLC_VERSION "${_vlc_MAJOR}.${_vlc_MINOR}.${_vlc_REVISION}")
endif()

find_package_handle_standard_args(libVLC
  REQUIRED_VARS libVLC_LIBRARY libVLC_INCLUDE_DIR
  VERSION_VAR libVLC_VERSION
  HANDLE_VERSION_RANGE)

if(libVLC_FOUND AND NOT TARGET libVLC::libVLC)
  add_library(libVLC::libVLC UNKNOWN IMPORTED)
  set_target_properties(libVLC::libVLC PROPERTIES
    IMPORTED_LOCATION "${libVLC_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${libVLC_INCLUDE_DIR}")
endif()

mark_as_advanced(libVLC_INCLUDE_DIR libVLC_LIBRARY libVLC_DLL_DIR)
