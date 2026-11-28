add_executable(sandbox src/main.cpp)
target_link_libraries(sandbox PRIVATE kiln::core kiln::platform)
kiln_runtime_flags(sandbox)

# Smoke test: open a hidden window, run 10 frames, exit 0.
add_test(NAME sandbox_smoke_10_frames COMMAND sandbox --frames 10 --hidden)
