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
option(KILN_ASAN "Build with AddressSanitizer (MSVC /fsanitize=address)" OFF)
option(KILN_TSAN "Build with ThreadSanitizer (Clang/GCC on Linux)" OFF)

if(KILN_TSAN AND NOT MSVC)
  add_compile_options(-fsanitize=thread -g)
  add_link_options(-fsanitize=thread)
endif()

if(KILN_ASAN AND MSVC)
  # ASan is incompatible with the /RTC runtime checks CMake adds to Debug.
  string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
  string(REPLACE "/RTC1" "" CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_DEBUG}")
  add_compile_options(/fsanitize=address /Zi)
  add_link_options(/INCREMENTAL:NO /DEBUG)
  # Tests need the ASan runtime DLL that sits next to cl.exe.
  get_filename_component(KILN_MSVC_BIN "${CMAKE_CXX_COMPILER}" DIRECTORY)
endif()

list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake)
include(KilnModule)
if(NOT KILN_HEADLESS)
  include(KilnShaders)
endif()

enable_testing()

add_subdirectory(engine)
if(NOT KILN_HEADLESS)
  add_subdirectory(tools)  # before apps: the sandbox's golden tests run the cooker
endif()
add_subdirectory(apps)
if(KILN_BUILD_TESTS)
  add_subdirectory(tests)
endif()
