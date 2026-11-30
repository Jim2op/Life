add_executable(sandbox src/main.cpp src/scenes.cpp src/character_demo.cpp src/creator_preview.cpp
  src/dev_ui.cpp src/creator_panel.cpp)
# Dear ImGui (dev GUI): the library file and headers only. Its package also links the Vulkan
# loader (for its own Vulkan backend, unused here), whose vk* exports would take over volk's
# function-pointer symbols of the same names; the engine draws ImGui itself (dev_ui.cpp).
find_package(imgui CONFIG REQUIRED)
find_package(SDL3 CONFIG REQUIRED)
get_target_property(KILN_IMGUI_INCLUDES imgui::imgui INTERFACE_INCLUDE_DIRECTORIES)
target_include_directories(sandbox PRIVATE ${KILN_IMGUI_INCLUDES})
target_link_libraries(sandbox PRIVATE $<TARGET_FILE:imgui::imgui> SDL3::SDL3 kiln::core kiln::math kiln::asset kiln::anim kiln::physics kiln::character kiln::platform kiln::rhi kiln::render)
kiln_runtime_flags(sandbox)
kiln_add_shaders(sandbox SOURCES
  ${CMAKE_SOURCE_DIR}/shaders/triangle.vs.hlsl ${CMAKE_SOURCE_DIR}/shaders/triangle.ps.hlsl
  ${CMAKE_SOURCE_DIR}/shaders/mesh.vs.hlsl ${CMAKE_SOURCE_DIR}/shaders/mesh.ps.hlsl
  ${CMAKE_SOURCE_DIR}/shaders/skin.cs.hlsl ${CMAKE_SOURCE_DIR}/shaders/lit.ps.hlsl
  ${CMAKE_SOURCE_DIR}/shaders/hair.ps.hlsl ${CMAKE_SOURCE_DIR}/shaders/shadow_alpha.ps.hlsl
  ${CMAKE_SOURCE_DIR}/shaders/ui.vs.hlsl ${CMAKE_SOURCE_DIR}/shaders/ui.ps.hlsl)
target_compile_definitions(sandbox PRIVATE KILN_SANDBOX_SHADER_DIR="${KILN_SHADER_DIR}" KILN_SANDBOX_CACHE_DIR="${CMAKE_BINARY_DIR}"
  KILN_SANDBOX_COOKED_DIR="${CMAKE_SOURCE_DIR}/data/cooked/makehuman" KILN_SANDBOX_SPECS_DIR="${CMAKE_SOURCE_DIR}/data/specs" KILN_SANDBOX_HDRI_DIR="${CMAKE_SOURCE_DIR}/data/source/hdri")

# Smoke test: open a hidden window, run 10 frames, exit 0.
add_test(NAME sandbox_smoke_10_frames COMMAND sandbox --frames 10 --hidden --scene clear)
# GPU: render 300 frames with a resize in the middle and capture a screenshot.
add_test(NAME sandbox_300_frames_resize COMMAND sandbox --frames 300 --resize-at 150 --scene pbr --screenshot ${CMAKE_BINARY_DIR}/out/sandbox_pbr.png)
set_tests_properties(sandbox_300_frames_resize PROPERTIES LABELS gpu)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/out)

# Golden images (M2 done-when): render, then compare with docs/screenshots/ within a tolerance.
# The PBR scene shows the generated torus knot after a real glTF -> cooker -> .kmesh round trip.
if(TARGET cooker)
  add_test(NAME cook_test_mesh COMMAND cooker --manifest ${CMAKE_SOURCE_DIR}/data/cook.json
           --source ${CMAKE_SOURCE_DIR}/data/source --out ${CMAKE_BINARY_DIR}/cooked)
  set_tests_properties(cook_test_mesh PROPERTIES FIXTURES_SETUP cooked_test_mesh)
  add_test(NAME sandbox_golden_pbr_gltf COMMAND sandbox --frames 120 --hidden --scene pbr
           --mesh ${CMAKE_BINARY_DIR}/cooked/meshes/torus_knot.kmesh
           --screenshot ${CMAKE_BINARY_DIR}/out/golden_pbr_gltf.png
           --compare ${CMAKE_SOURCE_DIR}/docs/screenshots/m2_pbr_gltf.png)
  set_tests_properties(sandbox_golden_pbr_gltf PROPERTIES LABELS gpu FIXTURES_REQUIRED cooked_test_mesh)
endif()
add_test(NAME sandbox_golden_triangle COMMAND sandbox --frames 30 --hidden --scene triangle
         --screenshot ${CMAKE_BINARY_DIR}/out/golden_triangle.png
         --compare ${CMAKE_SOURCE_DIR}/docs/screenshots/m2_triangle.png)
set_tests_properties(sandbox_golden_triangle PROPERTIES LABELS gpu)
# The character demo runs its scripted sequence (shoves, fall, get-up, kneel) with validation on.
add_test(NAME sandbox_character_demo COMMAND sandbox --frames 900 --hidden --scene character --demo-script)
set_tests_properties(sandbox_character_demo PROPERTIES LABELS gpu)

# M3 done-when on the real MakeHuman body (only when the CC0 data has been fetched:
# python -I tools/scripts/fetch_makehuman.py). Cooks into the build folder (a no-op after the
# first run), streams the body with at most 2 ms of streaming work per frame (optimised builds), and checks a
# live texture hot reload.
if(TARGET cooker AND EXISTS ${CMAKE_SOURCE_DIR}/data/source/makehuman/mpfb2_data/3dobjs/base.obj)
  set(KILN_MH_COOKED ${CMAKE_BINARY_DIR}/cooked_makehuman)
  set(KILN_MH_RELOAD ${CMAKE_BINARY_DIR}/out/hotreload)
  if(CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    set(KILN_MH_BUDGET --max-stream-ms 2)  # streaming work per frame (the M3 hitch criterion)
  else()
    set(KILN_MH_BUDGET)
  endif()
  add_test(NAME cook_makehuman COMMAND cooker --manifest ${CMAKE_SOURCE_DIR}/data/cook_makehuman.json
           --source ${CMAKE_SOURCE_DIR}/data/source --out ${KILN_MH_COOKED})
  set_tests_properties(cook_makehuman PROPERTIES FIXTURES_SETUP cooked_makehuman TIMEOUT 600)
  add_test(NAME sandbox_m3_stream_body COMMAND sandbox --frames 240 --hidden --scene body --cooked ${KILN_MH_COOKED}
           ${KILN_MH_BUDGET} --screenshot ${CMAKE_BINARY_DIR}/out/m3_body.png)
  set_tests_properties(sandbox_m3_stream_body PROPERTIES LABELS gpu FIXTURES_REQUIRED cooked_makehuman)
  # Creator preview: DNA -> shaped body + fitted skeleton -> GPU skinning, with validation on.
  add_test(NAME sandbox_creator_preview COMMAND sandbox --frames 60 --hidden --scene creator --dna-seed 5
           --cooked ${KILN_MH_COOKED} --screenshot ${CMAKE_BINARY_DIR}/out/creator_preview.png)
  set_tests_properties(sandbox_creator_preview PROPERTIES LABELS gpu FIXTURES_REQUIRED cooked_makehuman)
  add_test(NAME prepare_hot_reload COMMAND ${CMAKE_COMMAND} -E copy_directory ${KILN_MH_COOKED} ${KILN_MH_RELOAD})
  set_tests_properties(prepare_hot_reload PROPERTIES FIXTURES_REQUIRED cooked_makehuman FIXTURES_SETUP hot_reload_copy)
  add_test(NAME sandbox_m3_texture_hot_reload COMMAND sandbox --frames 200 --hidden --scene body --cooked ${KILN_MH_RELOAD}
           --swap-texture-at 90 --swap-from ${KILN_MH_RELOAD}/textures/skin_young_dark_female.ktex --expect-reload
           ${KILN_MH_BUDGET} --screenshot ${CMAKE_BINARY_DIR}/out/m3_hot_reload.png)
  set_tests_properties(sandbox_m3_texture_hot_reload PROPERTIES LABELS gpu FIXTURES_REQUIRED hot_reload_copy)
endif()
