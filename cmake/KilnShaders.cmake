# HLSL -> SPIR-V with DXC (from the Vulkan SDK on Windows and Linux, or a distro `dxc` package).
#
# kiln_add_shaders(<target> SOURCES a.vs.hlsl b.ps.hlsl c.cs.hlsl ...)
#   The stage comes from the second extension (vs, ps, cs); the entry point is `main`.
#   Output: ${KILN_SHADER_DIR}/<name>.<stage>.spv. <target> gets a dependency on all of them.
#   Every shader depends on all shared headers (shaders/*.hlsli): few headers, cheap rebuilds.

set(KILN_SHADER_DIR "${CMAKE_BINARY_DIR}/shaders" CACHE INTERNAL "")

# Prefer the Vulkan SDK's dxc: the one in the Windows SDK (often first on PATH in a VS shell) is
# built without SPIR-V support.
file(GLOB _kiln_vk_sdks "C:/VulkanSDK/*/Bin")
find_program(KILN_DXC dxc
  HINTS "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" ${_kiln_vk_sdks}
  PATHS /usr/bin /usr/local/bin
  NO_SYSTEM_ENVIRONMENT_PATH)
if(NOT KILN_DXC)
  find_program(KILN_DXC dxc)
endif()
if(KILN_DXC)
  execute_process(COMMAND "${KILN_DXC}" --help OUTPUT_VARIABLE _kiln_dxc_help ERROR_QUIET)
  if(NOT _kiln_dxc_help MATCHES "spirv")
    message(WARNING "${KILN_DXC} has no SPIR-V code generator; install the Vulkan SDK.")
    set(KILN_DXC "" CACHE FILEPATH "" FORCE)
  endif()
endif()
if(NOT KILN_DXC)
  message(WARNING "dxc not found: shaders will not be built. Install the Vulkan SDK (Windows/Linux) or a dxc package.")
else()
  message(STATUS "Shader compiler: ${KILN_DXC}")
endif()

function(kiln_add_shaders target)
  cmake_parse_arguments(S "" "" "SOURCES" ${ARGN})
  if(NOT KILN_DXC)
    return()
  endif()
  set(outputs)
  file(GLOB headers CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*.hlsli")
  foreach(src ${S_SOURCES})
    get_filename_component(abs "${src}" ABSOLUTE)
    get_filename_component(file "${src}" NAME)
    string(REGEX MATCH "\\.(vs|ps|cs)\\.hlsl$" m "${file}")
    if(NOT m)
      message(FATAL_ERROR "shader ${file}: name must end in .vs.hlsl, .ps.hlsl or .cs.hlsl")
    endif()
    set(stage "${CMAKE_MATCH_1}")
    string(REGEX REPLACE "\\.hlsl$" ".spv" out_name "${file}")
    set(out "${KILN_SHADER_DIR}/${out_name}")
    set(flags -spirv -T ${stage}_6_7 -E main -HV 2021 -fspv-target-env=vulkan1.3 -WX
              -fvk-use-scalar-layout -I "${CMAKE_SOURCE_DIR}/shaders")
    # Debug: no optimisation + source-level debug info (RenderDoc); release: full optimisation.
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
      list(APPEND flags -Od -fspv-debug=vulkan-with-source)
    else()
      list(APPEND flags -O3)
    endif()
    add_custom_command(
      OUTPUT "${out}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${KILN_SHADER_DIR}"
      COMMAND "${KILN_DXC}" ${flags} -Fo "${out}" "${abs}"
      DEPENDS "${abs}" ${headers}
      COMMENT "dxc ${file}"
      VERBATIM)
    list(APPEND outputs "${out}")
  endforeach()
  add_custom_target(${target}_shaders DEPENDS ${outputs})
  add_dependencies(${target} ${target}_shaders)
endfunction()
