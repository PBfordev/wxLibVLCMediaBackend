###############################################################################
# Name:        LibVLCPluginCache.cmake
# Purpose:     Generates libVLC's plugin cache only when it is missing or stale
# Author:      PB
# Created:     2026-12-09
# Copyright:   (c) 2026 PB
# Licence:     MIT licence
###############################################################################
#
# Run as a script after copying the libVLC runtime next to the application:
#
#   cmake -DCACHE_GEN=<libvlc-cache-gen.exe> -DAPP_DIR=<application folder>
#         -DSDK_PLUGINS=<the SDK's plugins folder> -P LibVLCPluginCache.cmake
#
# Generating the cache loads all the 300+ plugins, which takes a few seconds,
# so it is done only when APP_DIR/plugins/plugins.dat does not exist yet or a
# plugin in the SDK is newer than it.

foreach(_v CACHE_GEN APP_DIR SDK_PLUGINS)
  if(NOT ${_v})
    message(FATAL_ERROR "LibVLCPluginCache.cmake: ${_v} is not set.")
  endif()
endforeach()

set(_cache "${APP_DIR}/plugins/plugins.dat")
set(_reason)

if(NOT EXISTS "${_cache}")
  set(_reason "it does not exist yet")
else()
  file(GLOB_RECURSE _plugins "${SDK_PLUGINS}/*.dll")
  foreach(_p IN LISTS _plugins)
    if("${_p}" IS_NEWER_THAN "${_cache}")
      set(_reason "${_p} is newer")
      break()
    endif()
  endforeach()
endif()

if(NOT _reason)
  message(STATUS "libVLC plugin cache is up to date")
  return()
endif()

message(STATUS "Generating the libVLC plugin cache, ${_reason}")
execute_process(COMMAND "${CACHE_GEN}"
                WORKING_DIRECTORY "${APP_DIR}"
                RESULT_VARIABLE _result)
if(NOT _result EQUAL 0)
  message(FATAL_ERROR "libvlc-cache-gen failed (${_result})")
endif()
