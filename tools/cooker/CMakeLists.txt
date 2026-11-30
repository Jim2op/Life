# Cooker: source assets -> cooked binaries. Tools-only (desktop), never shipped.
find_package(Ktx CONFIG REQUIRED)
find_package(yyjson CONFIG REQUIRED)
find_package(Stb REQUIRED)
find_path(CGLTF_INCLUDE_DIR cgltf.h REQUIRED)

add_library(kiln_cook STATIC
  lib/src/cook.cpp
  lib/src/importers.cpp
  lib/src/driver.cpp
  lib/src/rig.cpp
  lib/src/fit.cpp
)
add_library(kiln::cook ALIAS kiln_cook)
target_include_directories(kiln_cook PUBLIC lib/include PRIVATE ${Stb_INCLUDE_DIR} ${CGLTF_INCLUDE_DIR})
target_link_libraries(kiln_cook PUBLIC kiln::asset kiln::core kiln::math PRIVATE KTX::ktx yyjson::yyjson)
target_compile_options(kiln_cook PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
target_compile_definitions(kiln_cook PRIVATE NOMINMAX)

add_executable(cooker src/main.cpp)
target_link_libraries(cooker PRIVATE kiln::cook)
target_compile_options(cooker PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
