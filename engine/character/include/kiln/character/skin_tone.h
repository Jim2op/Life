#pragma once

// Skin tone model (sub-plan 01 M9 skin compositor, first part). Headless-safe (pure math).
//
// Two pigment parameters from the DNA drive skin colour: melanin (0 light .. 1 deep) and hemoglobin
// (0 pale .. 1 flushed). A two-layer model at three wavelengths (R 610 nm, G 550 nm, B 465 nm):
//   epidermis: melanin absorbs, much more at short wavelengths (sigma ~ lambda^-3.33, Jacques);
//              light crosses it twice (in and out);
//   dermis:    a bright, slightly warm scattering base, tinted by blood (hemoglobin absorbs green and
//              blue far more than red).
// Output: linear-RGB diffuse albedo. The skin texture then adds only detail (pores, freckles,
// redness) on top of this colour, so any face can take any tone.

#include <kiln/math/math.h>

namespace kiln::character {

math::Vec3 skin_albedo(float melanin, float hemoglobin);

// Hair colour (sub-plan 01 M10): eumelanin (0 platinum .. 1 black) moves along a ramp of reference
// hair colours; pheomelanin (0 none .. 1 vivid) reddens it (ginger, auburn); `grey` is the fraction
// of unpigmented (white) hairs. Linear-RGB albedo of a hair bundle; the hair texture adds detail.
math::Vec3 hair_albedo(float eumelanin, float pheomelanin, float grey);

}  // namespace kiln::character
