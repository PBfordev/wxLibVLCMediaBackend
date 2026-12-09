###############################################################################
# Name:        CMakeLists.txt
# Purpose:     Build script of the wxLibVLCMediaBackend test application
# Author:      PB
# Created:     2020-09-16
# Copyright:   (c) 2020-2026 PB
# Licence:     MIT licence
###############################################################################

# 3.26 for copy_directory_if_different
cmake_minimum_required(VERSION 3.26)
project(wxTestLibVLC)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# wxMediaCtrl lives in the "media" library
find_package(wxWidgets 3.2.0 COMPONENTS media core base REQUIRED)
include(${wxWidgets_USE_FILE})

set(SOURCES
  libvlc-app.cpp
  libvlc-frame.cpp
  libvlc-frame.h
  mediactrl_libvlc.cpp
  mediactrl_libvlc.h
)

# The backend uses the libVLC 3 API, libVLC 4 changed it.
if (WIN32 OR APPLE)
  # Uses cmake/FindlibVLC.cmake; set vlcLIB_DIR (env) or libVLC_ROOT to the SDK.
  # On macOS it also finds the libVLC inside VLC.app (never tested).
  find_package(libVLC 3.0...<4 REQUIRED)
  set(LIBVLC_TARGET libVLC::libVLC)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LIBVLC REQUIRED IMPORTED_TARGET libvlc>=3.0)
  if (LIBVLC_VERSION VERSION_GREATER_EQUAL 4)
    message(FATAL_ERROR "libVLC ${LIBVLC_VERSION} found, but only libVLC 3 is supported.")
  endif()
  set(LIBVLC_TARGET PkgConfig::LIBVLC)
endif()

if (WIN32)
  list(APPEND SOURCES minimal.rc)
endif()

# Libraries the backend uses directly, depending on the wxWidgets port.
# On Unix, FindwxWidgets takes wxWidgets_DEFINITIONS from wx-config. There is no
# wx-config on Windows, so set WX_PORT there for anything but wxMSW (e.g. qt).
set(WX_PORT "" CACHE STRING "wxWidgets port (qt or gtk), empty to detect it from wx-config")
set(PORT_LIBRARIES)
if (WX_PORT STREQUAL "qt" OR (NOT WX_PORT AND wxWidgets_DEFINITIONS MATCHES "__WXQT__"))
  # never tested; must be the Qt version wxWidgets was built with
  find_package(Qt6 QUIET COMPONENTS Widgets)
  if (Qt6_FOUND)
    list(APPEND PORT_LIBRARIES Qt6::Widgets)
  else()
    find_package(Qt5 REQUIRED COMPONENTS Widgets)
    list(APPEND PORT_LIBRARIES Qt5::Widgets)
  endif()
elseif (WX_PORT STREQUAL "gtk" OR (NOT WX_PORT AND wxWidgets_DEFINITIONS MATCHES "__WXGTK__"))
  # never tested; must be the GTK version wxWidgets was built with
  find_package(PkgConfig REQUIRED)
  set(WX_GTK_PKG "gtk+-3.0" CACHE STRING "pkg-config module of the GTK used by wxWidgets")
  pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET ${WX_GTK_PKG})
  list(APPEND PORT_LIBRARIES PkgConfig::GTK3)
endif()
if (APPLE)
  # CFRunLoop, see CallLibVLCSafely()
  list(APPEND PORT_LIBRARIES "-framework CoreFoundation")
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT ${PROJECT_NAME})

add_executable(${PROJECT_NAME} WIN32 MACOSX_BUNDLE ${SOURCES})
target_link_libraries(${PROJECT_NAME} PRIVATE ${wxWidgets_LIBRARIES} ${LIBVLC_TARGET} ${PORT_LIBRARIES})

if (WIN32)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    wxUSE_RC_MANIFEST
    wxUSE_DPI_AWARE_MANIFEST=2)

  if (MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE /MANIFEST:NO)
  endif()

  # libvlc.dll, libvlccore.dll and plugins/ must sit next to the exe at run time
  if (libVLC_DLL_DIR AND EXISTS "${libVLC_DLL_DIR}/plugins")
    # Generates plugins/plugins.dat, without which libVLC loads all its plugins
    # at every start. Built into the same folder as the application, so that it
    # uses the copied libVLC runtime.
    add_executable(libvlc-cache-gen tools/libvlc-cache-gen.cpp)
    target_link_libraries(libvlc-cache-gen PRIVATE libVLC::libVLC)
    set_target_properties(libvlc-cache-gen PROPERTIES
      FOLDER tools
      RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
    add_dependencies(${PROJECT_NAME} libvlc-cache-gen)

    # The cache is generated only when it is missing or older than a plugin,
    # loading all the plugins takes a few seconds.
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${libVLC_DLL_DIR}/libvlc.dll" "${libVLC_DLL_DIR}/libvlccore.dll"
              "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
              "${libVLC_DLL_DIR}/plugins" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/plugins"
      COMMAND ${CMAKE_COMMAND}
              "-DCACHE_GEN=$<TARGET_FILE:libvlc-cache-gen>"
              "-DAPP_DIR=$<TARGET_FILE_DIR:${PROJECT_NAME}>"
              "-DSDK_PLUGINS=${libVLC_DLL_DIR}/plugins"
              -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/LibVLCPluginCache.cmake"
      WORKING_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
      COMMENT "Copying libVLC runtime and updating its plugin cache")
  endif()
  set_property(TARGET ${PROJECT_NAME} PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
elseif (APPLE)
  # never tested: use libVLC where it is (e.g. inside VLC.app), it finds its
  # plugins relative to libvlccore.dylib
  get_filename_component(_vlc_libdir "${libVLC_LIBRARY}" DIRECTORY)
  set_target_properties(${PROJECT_NAME} PROPERTIES BUILD_RPATH "${_vlc_libdir}")
endif()
