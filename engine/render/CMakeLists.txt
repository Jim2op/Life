# kiln::render: frame graph, passes, materials. CLIENT_ONLY.
kiln_add_module(render CLIENT_ONLY
  SOURCES
    src/frame_graph.cpp
    src/camera.cpp
  PUBLIC_DEPS kiln::core kiln::rhi kiln::math
)
