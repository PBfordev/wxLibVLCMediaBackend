###############################################################################
# Name:        LibVLCDeployRuntime.cmake
# Purpose:     Lets an application run with libVLC from its build folder
# Author:      PB
# Created:     2026-12-22
# Copyright:   (c) 2026 PB
# Licence:     MIT licence
###############################################################################
#
#   libvlc_deploy_runtime(<executable target>)
#
# Call it after find_package(libVLC), on any platform:
#   Windows  after each build, copies libvlc.dll, libvlccore.dll and plugins/ next
#            to the executable and generates the plugin cache when it is stale
#   macOS    (never tested) makes the executable use libVLC where it was found
#   others   does nothing, libVLC is installed in the system

function(libvlc_deploy_runtime target)
  if(WIN32)
    if(NOT libVLC_DLL_DIR OR NOT EXISTS "${libVLC_DLL_DIR}/plugins")
      return() # FindlibVLC.cmake warned about it
    endif()

    set(_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")

    # Generates plugins/plugins.dat, without which libVLC loads all its plugins
    # at every start. Built into the same folder as the application, so that it
    # uses the copied libVLC runtime.
    set(_gen "libvlc-cache-gen-${target}")
    add_executable(${_gen} "${_dir}/../tools/libvlc-cache-gen.cpp")
    target_link_libraries(${_gen} PRIVATE libVLC::libVLC)
    set_target_properties(${_gen} PROPERTIES
      FOLDER tools
      OUTPUT_NAME libvlc-cache-gen
      RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${target}>")
    add_dependencies(${target} ${_gen})

    # The cache is generated only when it is missing or older than a plugin,
    # loading all the plugins takes a few seconds.
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${libVLC_DLL_DIR}/libvlc.dll" "${libVLC_DLL_DIR}/libvlccore.dll"
              "$<TARGET_FILE_DIR:${target}>"
      COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
              "${libVLC_DLL_DIR}/plugins" "$<TARGET_FILE_DIR:${target}>/plugins"
      COMMAND ${CMAKE_COMMAND}
              "-DCACHE_GEN=$<TARGET_FILE:${_gen}>"
              "-DAPP_DIR=$<TARGET_FILE_DIR:${target}>"
              "-DSDK_PLUGINS=${libVLC_DLL_DIR}/plugins"
              -P "${_dir}/LibVLCPluginCache.cmake"
      WORKING_DIRECTORY "$<TARGET_FILE_DIR:${target}>"
      COMMENT "Copying libVLC runtime and updating its plugin cache")
  elseif(APPLE)
    # libVLC finds its plugins relative to libvlccore.dylib
    get_filename_component(_vlc_libdir "${libVLC_LIBRARY}" DIRECTORY)
    set_property(TARGET ${target} APPEND PROPERTY BUILD_RPATH "${_vlc_libdir}")
  endif()
endfunction()
