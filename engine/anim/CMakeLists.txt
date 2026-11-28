# kiln::anim: skeletons, clips, blending, IK, CPU reference skinning, procedural test rig, life
# layer. Headless-safe (the server poses skeletons for hit detection). GPU skinning lives in render.
kiln_add_module(anim
  SOURCES
    src/skeleton.cpp
    src/ik.cpp
    src/skinning.cpp
    src/procedural.cpp
    src/life.cpp
  PUBLIC_DEPS kiln::core kiln::math kiln::asset
)
