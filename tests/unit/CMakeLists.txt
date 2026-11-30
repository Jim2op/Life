find_package(doctest CONFIG REQUIRED)

# One test executable per engine module keeps link times short and failures local.
add_executable(kiln_core_tests
  main.cpp
  core/test_version.cpp
  core/test_command_line.cpp
  core/test_assert_log.cpp
  core/test_allocators.cpp
  core/test_hash.cpp
  core/test_containers.cpp
  core/test_jobs.cpp
  core/test_file.cpp
)
target_link_libraries(kiln_core_tests PRIVATE kiln::core doctest::doctest)
target_compile_options(kiln_core_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
target_compile_definitions(kiln_core_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
add_test(NAME kiln_core_tests COMMAND kiln_core_tests)

add_executable(kiln_math_tests
  main.cpp
  math/test_vec.cpp
  math/test_quat_mat.cpp
  math/test_transform_geometry.cpp
)
target_link_libraries(kiln_math_tests PRIVATE kiln::math doctest::doctest)
target_compile_options(kiln_math_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
target_compile_definitions(kiln_math_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
add_test(NAME kiln_math_tests COMMAND kiln_math_tests)

if(KILN_ASAN AND MSVC)
  set_tests_properties(kiln_core_tests kiln_math_tests PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${KILN_MSVC_BIN}")
endif()

# GPU tests (client builds only): need a Vulkan 1.3 GPU.
if(NOT KILN_HEADLESS)
  add_executable(kiln_render_tests main.cpp render/test_frame_graph.cpp render/test_camera.cpp render/test_skinning.cpp)
  target_link_libraries(kiln_render_tests PRIVATE kiln::render kiln::anim doctest::doctest)
  if(TARGET sandbox_shaders)
    add_dependencies(kiln_render_tests sandbox_shaders)  # skin.cs.spv is built once, by the sandbox
  endif()
  target_compile_definitions(kiln_render_tests PRIVATE KILN_TEST_SHADER_DIR="${KILN_SHADER_DIR}")
  target_compile_options(kiln_render_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
  target_compile_definitions(kiln_render_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
  add_test(NAME kiln_render_tests COMMAND kiln_render_tests)
  set_tests_properties(kiln_render_tests PROPERTIES LABELS gpu)  # GPU skinning tests need a Vulkan 1.3 GPU

  add_executable(kiln_rhi_tests main.cpp rhi/test_device.cpp)
  target_link_libraries(kiln_rhi_tests PRIVATE kiln::rhi doctest::doctest)
  target_compile_options(kiln_rhi_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
  target_compile_definitions(kiln_rhi_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
  add_test(NAME kiln_rhi_tests COMMAND kiln_rhi_tests)
  set_tests_properties(kiln_rhi_tests PROPERTIES LABELS gpu)
endif()

# Asset formats + cooker library (desktop tools).
if(NOT KILN_HEADLESS)
  find_package(Ktx CONFIG REQUIRED)
  add_executable(kiln_asset_tests main.cpp asset/test_formats.cpp asset/test_cooker.cpp asset/test_stream.cpp)
  target_link_libraries(kiln_asset_tests PRIVATE kiln::asset kiln::cook KTX::ktx doctest::doctest)
  find_package(Stb REQUIRED)
  target_include_directories(kiln_asset_tests PRIVATE ${Stb_INCLUDE_DIR})
  target_compile_options(kiln_asset_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
  target_compile_definitions(kiln_asset_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS NOMINMAX)
  add_test(NAME kiln_asset_tests COMMAND kiln_asset_tests)
endif()

add_executable(kiln_scene_tests main.cpp scene/test_world.cpp scene/test_scene.cpp)
target_link_libraries(kiln_scene_tests PRIVATE kiln::scene doctest::doctest)
target_compile_options(kiln_scene_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
target_compile_definitions(kiln_scene_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
add_test(NAME kiln_scene_tests COMMAND kiln_scene_tests)

if(NOT KILN_HEADLESS)
  add_executable(kiln_anim_tests main.cpp anim/test_anim.cpp)
  target_link_libraries(kiln_anim_tests PRIVATE kiln::anim kiln::cook doctest::doctest)
  target_compile_options(kiln_anim_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
  target_compile_definitions(kiln_anim_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS NOMINMAX)
  add_test(NAME kiln_anim_tests COMMAND kiln_anim_tests)
endif()

add_executable(kiln_physics_tests main.cpp physics/test_physics.cpp physics/test_joints.cpp)
target_link_libraries(kiln_physics_tests PRIVATE kiln::physics doctest::doctest)
target_compile_options(kiln_physics_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
target_compile_definitions(kiln_physics_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
add_test(NAME kiln_physics_tests COMMAND kiln_physics_tests)

add_executable(kiln_character_tests main.cpp character/test_ragdoll.cpp character/test_jiggle.cpp character/test_reaction.cpp character/test_dna.cpp character/test_catalogue.cpp character/test_shape.cpp character/test_shape_mesh.cpp character/test_fit.cpp character/test_proxy.cpp character/test_skin.cpp character/test_garment.cpp
  character/test_proxy_fit.cpp)
find_package(yyjson CONFIG REQUIRED)
target_link_libraries(kiln_character_tests PRIVATE kiln::character yyjson::yyjson doctest::doctest)
target_compile_definitions(kiln_character_tests PRIVATE KILN_REPO_DIR="${CMAKE_SOURCE_DIR}")
target_compile_options(kiln_character_tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4 /WX /utf-8 /EHsc>)
target_compile_definitions(kiln_character_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS NOMINMAX)
add_test(NAME kiln_character_tests COMMAND kiln_character_tests)
