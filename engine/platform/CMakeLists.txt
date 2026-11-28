# kiln::platform: SDL3 window, input, timing. CLIENT_ONLY (the headless server has no window).
find_package(SDL3 CONFIG REQUIRED)
kiln_add_module(platform CLIENT_ONLY
  SOURCES
    src/window.cpp
  PUBLIC_DEPS kiln::core
  DEPS SDL3::SDL3
)
