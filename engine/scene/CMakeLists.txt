# kiln::scene: ECS, transform hierarchy, system scheduler, render snapshot, fixed-step clock.
# Headless-safe: the dedicated server runs the same simulation.
kiln_add_module(scene
  SOURCES
    src/world.cpp
    src/hierarchy.cpp
    src/scheduler.cpp
    src/snapshot.cpp
  PUBLIC_DEPS kiln::core kiln::math
)
