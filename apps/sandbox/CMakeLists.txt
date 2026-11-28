add_executable(sandbox src/main.cpp)
target_link_libraries(sandbox PRIVATE kiln::core kiln::platform kiln::rhi kiln::render)
kiln_runtime_flags(sandbox)

# Smoke test: open a hidden window, run 10 frames, exit 0.
add_test(NAME sandbox_smoke_10_frames COMMAND sandbox --frames 10 --hidden)
# GPU: render 300 frames with a resize in the middle and capture a screenshot.
add_test(NAME sandbox_300_frames_resize COMMAND sandbox --frames 300 --resize-at 150 --screenshot ${CMAKE_BINARY_DIR}/out/sandbox_clear.png)
set_tests_properties(sandbox_300_frames_resize PROPERTIES LABELS gpu)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/out)
