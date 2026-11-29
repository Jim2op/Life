# kiln::render: frame graph, passes, materials, GPU asset streaming. CLIENT_ONLY.
if(NOT KILN_HEADLESS)
  find_package(Ktx CONFIG REQUIRED)  # KTX2 + Basis transcoding (approved in sub-plan 01 §1)
endif()
kiln_add_module(render CLIENT_ONLY
  SOURCES
    src/frame_graph.cpp
    src/camera.cpp
    src/gpu_assets.cpp
    src/skinning.cpp
    src/ibl.cpp
  PUBLIC_DEPS kiln::core kiln::rhi kiln::math kiln::asset
  DEPS KTX::ktx
)
