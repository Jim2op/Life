# kiln::math: headless-safe SIMD math. Conventions are documented in include/kiln/math/scalar.h.
kiln_add_module(math
  SOURCES
    src/quat.cpp
    src/mat.cpp
    src/transform.cpp
    src/geometry.cpp
  PUBLIC_DEPS kiln::core
)
