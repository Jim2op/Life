# kiln::character: ragdolls, active ragdolls, Verlet chains (M7); DNA, shape solver, skeleton fitter
# and physics proxy builder arrive in M8. Headless-safe.
kiln_add_module(character
  SOURCES
    src/ragdoll.cpp
    src/verlet.cpp
    src/jiggle.cpp
    src/reaction.cpp
  PUBLIC_DEPS kiln::core kiln::math kiln::anim kiln::physics
)
