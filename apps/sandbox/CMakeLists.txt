add_executable(sandbox src/main.cpp src/scenes.cpp src/character_demo.cpp)
target_link_libraries(sandbox PRIVATE kiln::core kiln::math kiln::asset kiln::anim kiln::physics kiln::character kiln::platform kiln::rhi kiln::render)
kiln_runtime_flags(sandbox)
kiln_add_shaders(sandbox SOURCES
  ${CMAKE_SOURCE_DIR}/shaders/triangle.vs.hlsl ${CMAKE_SOURCE_DIR}/shaders/triangle.ps.hlsl
  ${CMAKE_SOURCE_DIR}/shaders/mesh.vs.hlsl ${CMAKE_SOURCE_DIR}/shaders/mesh.ps.hlsl)
target_compile_definitions(sandbox PRIVATE KILN_SANDBOX_SHADER_DIR="${KILN_SHADER_DIR}" KILN_SANDBOX_CACHE_DIR="${CMAKE_BINARY_DIR}")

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
