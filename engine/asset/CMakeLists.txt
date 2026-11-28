# kiln::asset: asset ids, cooked formats and readers, streaming. Headless-safe (the server loads
# collision meshes, skeletons and clips too).
kiln_add_module(asset
  SOURCES
    src/asset.cpp
    src/manager.cpp
  PUBLIC_DEPS kiln::core kiln::math
)
