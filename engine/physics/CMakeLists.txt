# kiln::physics: our own rigid-body engine (sub-plan 01 §1). Headless-safe and deterministic.
kiln_add_module(physics
  SOURCES
    src/shapes.cpp
    src/collide.cpp
    src/broadphase.cpp
    src/world.cpp
    src/joints.cpp
  PUBLIC_DEPS kiln::core kiln::math
)
