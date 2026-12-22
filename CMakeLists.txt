###############################################################################
# Name:        CMakeLists.txt
# Purpose:     Build script of wxLibVLCMediaBackend and its test application
# Author:      PB
# Created:     2020-09-16
# Copyright:   (c) 2020-2026 PB
# Licence:     MIT licence
###############################################################################

# 3.26 for copy_directory_if_different
cmake_minimum_required(VERSION 3.26)
project(wxTestLibVLC)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

###############################################################################
# The backend: add this folder with add_subdirectory() and link the target
# wxLibVLCMediaBackend (PRIVATE), it is the same on all platforms.
###############################################################################

# wxMediaCtrl lives in the "media" library
find_package(wxWidgets 3.2.0 COMPONENTS media core base REQUIRED)

# The backend uses the libVLC 3 API, libVLC 4 changed it.
# Uses cmake/FindlibVLC.cmake; on Windows set vlcLIB_DIR (env) or libVLC_ROOT to
# the SDK. On macOS it also finds the libVLC inside VLC.app (never tested).
# GLOBAL: the imported targets are needed also in the folder adding this one.
find_package(libVLC 3.0...<4 REQUIRED GLOBAL)

# Libraries the backend uses directly, depending on the wxWidgets port.
# On Unix, FindwxWidgets takes wxWidgets_DEFINITIONS from wx-config. There is no
# wx-config on Windows, so set WX_PORT there for anything but wxMSW (e.g. qt).
set(WX_PORT "" CACHE STRING "wxWidgets port (qt or gtk), empty to detect it from wx-config")
set(PORT_LIBRARIES)
if (WX_PORT STREQUAL "qt" OR (NOT WX_PORT AND wxWidgets_DEFINITIONS MATCHES "__WXQT__"))
  # Must be the Qt version wxWidgets was built with, which nothing here can
  # tell (tested only with Qt 6): set WX_QT_MAJOR when both Qt 5 and Qt 6 are installed
  set(WX_QT_MAJOR "" CACHE STRING "Qt major version wxWidgets was built with (5 or 6), empty for the newest found")
  if (WX_QT_MAJOR)
    find_package(Qt${WX_QT_MAJOR} REQUIRED COMPONENTS Widgets GLOBAL)
    list(APPEND PORT_LIBRARIES Qt${WX_QT_MAJOR}::Widgets)
  else()
    find_package(Qt6 QUIET COMPONENTS Widgets GLOBAL)
    if (Qt6_FOUND)
      list(APPEND PORT_LIBRARIES Qt6::Widgets)
    else()
      find_package(Qt5 REQUIRED COMPONENTS Widgets GLOBAL)
      list(APPEND PORT_LIBRARIES Qt5::Widgets)
    endif()
  endif()
elseif (WX_PORT STREQUAL "gtk" OR (NOT WX_PORT AND wxWidgets_DEFINITIONS MATCHES "__WXGTK__"))
  # Must be the GTK version wxWidgets was built with: wx-config's include
  # folder is named after it (e.g. .../wx/include/gtk3-unicode-3.2).
  find_package(PkgConfig REQUIRED)
  set(WX_GTK_PKG "" CACHE STRING "pkg-config module of the GTK used by wxWidgets, empty to detect it")
  set(_wx_gtk_pkg "${WX_GTK_PKG}")
  if (NOT _wx_gtk_pkg)
    if (wxWidgets_INCLUDE_DIRS MATCHES "/gtk2-")
      set(_wx_gtk_pkg "gtk+-2.0")
    else()
      set(_wx_gtk_pkg "gtk+-3.0")
    endif()
  endif()
  # Xlib for XInitThreads(), see mediactrl_libvlc.cpp
  pkg_check_modules(WXGTK REQUIRED IMPORTED_TARGET GLOBAL ${_wx_gtk_pkg} x11)
  list(APPEND PORT_LIBRARIES PkgConfig::WXGTK)
endif()
if (APPLE)
  # CFRunLoop, see CallLibVLCSafely()
  list(APPEND PORT_LIBRARIES "-framework CoreFoundation")
endif()

# The sources are compiled as a part of the target linking it. So the linker
# cannot discard the backend, as it could if it were in a static library.
add_library(wxLibVLCMediaBackend INTERFACE)
target_sources(wxLibVLCMediaBackend INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/mediactrl_libvlc.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/mediactrl_libvlc.h")
target_compile_features(wxLibVLCMediaBackend INTERFACE cxx_std_11)
target_include_directories(wxLibVLCMediaBackend INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}" ${wxWidgets_INCLUDE_DIRS})
# the same as what ${wxWidgets_USE_FILE} sets for a folder
target_compile_definitions(wxLibVLCMediaBackend INTERFACE
  ${wxWidgets_DEFINITIONS} "$<$<CONFIG:Debug>:${wxWidgets_DEFINITIONS_DEBUG}>")
target_compile_options(wxLibVLCMediaBackend INTERFACE ${wxWidgets_CXX_FLAGS})
target_link_directories(wxLibVLCMediaBackend INTERFACE ${wxWidgets_LIBRARY_DIRS})
target_link_libraries(wxLibVLCMediaBackend INTERFACE
  ${wxWidgets_LIBRARIES} libVLC::libVLC ${PORT_LIBRARIES})

# libvlc_deploy_runtime()
include(LibVLCDeployRuntime)

###############################################################################
# The test application
###############################################################################

option(WXLIBVLC_BUILD_TEST_APP "Build the test application of wxLibVLCMediaBackend" ${PROJECT_IS_TOP_LEVEL})
if (NOT WXLIBVLC_BUILD_TEST_APP)
  return()
endif()

set(SOURCES
  libvlc-app.cpp
  libvlc-frame.cpp
  libvlc-frame.h
)
if (WIN32)
  list(APPEND SOURCES minimal.rc)
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT ${PROJECT_NAME})

add_executable(${PROJECT_NAME} WIN32 MACOSX_BUNDLE ${SOURCES})
target_link_libraries(${PROJECT_NAME} PRIVATE wxLibVLCMediaBackend)
libvlc_deploy_runtime(${PROJECT_NAME})

if (WIN32)
  target_compile_definitions(${PROJECT_NAME} PRIVATE
    wxUSE_RC_MANIFEST
    wxUSE_DPI_AWARE_MANIFEST=2)

  if (MSVC)
    target_link_options(${PROJECT_NAME} PRIVATE /MANIFEST:NO)
  endif()

  set_property(TARGET ${PROJECT_NAME} PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()
