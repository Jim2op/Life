# kiln::character: ragdolls, active ragdolls, Verlet chains, jiggle, reactions (M7); character DNA,
# slider catalogues, shape solver, skeleton fitter and physics proxy builder (M8). Headless-safe.
find_package(yyjson CONFIG REQUIRED)
kiln_add_module(character
  SOURCES
    src/ragdoll.cpp
    src/verlet.cpp
    src/jiggle.cpp
    src/reaction.cpp
    src/dna.cpp
    src/catalogue.cpp
    src/shape.cpp
    src/body.cpp
    src/fit.cpp
    src/proxy.cpp
    src/garment.cpp
    src/skin_tone.cpp
    src/proxy_fit.cpp
  PUBLIC_DEPS kiln::core kiln::math kiln::anim kiln::physics
  DEPS yyjson::yyjson
)
