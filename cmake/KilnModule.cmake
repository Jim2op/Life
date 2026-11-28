# Shared compile settings and the kiln_add_module() helper.

find_package(Tracy CONFIG REQUIRED)

# Compile flags for engine runtime code: no exceptions, no RTTI, warnings as errors.
function(kiln_runtime_flags target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX /permissive- /Zc:__cplusplus /utf-8 /EHs-c- /GR-)
    target_compile_definitions(${target} PRIVATE _HAS_EXCEPTIONS=0 NOMINMAX WIN32_LEAN_AND_MEAN)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
  endif()
endfunction()

# kiln_add_module(<name> [CLIENT_ONLY] SOURCES ... [DEPS ...] [PUBLIC_DEPS ...])
# Creates target kiln_<name> with alias kiln::<name>. Public headers live in include/kiln/<name>/.
# Every module links Tracy so systems can add profiling zones.
function(kiln_add_module name)
  cmake_parse_arguments(M "CLIENT_ONLY" "" "SOURCES;DEPS;PUBLIC_DEPS" ${ARGN})
  if(M_CLIENT_ONLY AND KILN_HEADLESS)
    return()
  endif()
  add_library(kiln_${name} STATIC ${M_SOURCES})
  add_library(kiln::${name} ALIAS kiln_${name})
  target_include_directories(kiln_${name} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_link_libraries(kiln_${name} PUBLIC Tracy::TracyClient ${M_PUBLIC_DEPS} PRIVATE ${M_DEPS})
  kiln_runtime_flags(kiln_${name})
endfunction()
