cmake_minimum_required(VERSION 3.28)

# --- vcpkg toolchain discovery (before project()) ---------------------------
# Order: explicit -DCMAKE_TOOLCHAIN_FILE, $VCPKG_ROOT, the copy bundled with Visual Studio.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "")
  elseif(DEFINED ENV{VSINSTALLDIR} AND EXISTS "$ENV{VSINSTALLDIR}VC/vcpkg/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VSINSTALLDIR}VC/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "")
  else()
    message(FATAL_ERROR "vcpkg not found. Set VCPKG_ROOT, or configure from a Visual Studio developer shell (tools/scripts/dev-shell.ps1).")
  endif()
endif()

project(Kiln VERSION 0.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Engine runtime code is built without exceptions. CMake adds /EHsc by default; strip it and let
# each target opt in (tests and tools may use exceptions).
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

# KILN_HEADLESS builds only what the dedicated server needs (no platform/rhi/render/audio/ui).
option(KILN_HEADLESS "Build only headless-safe modules (server build)" OFF)
option(KILN_BUILD_TESTS "Build unit tests" ON)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
include(KilnModule)

enable_testing()

add_subdirectory(engine)
add_subdirectory(apps)
if(KILN_BUILD_TESTS)
  add_subdirectory(tests)
endif()
