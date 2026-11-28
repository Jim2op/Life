# kiln::core: headless-safe. Must never depend on platform/rhi/render/audio/ui.
kiln_add_module(core
  SOURCES
    src/version.cpp
    src/command_line.cpp
    src/assert.cpp
    src/log.cpp
    src/allocator.cpp
    src/hash.cpp
    src/string_id.cpp
    src/jobs.cpp
    src/file.cpp
)
