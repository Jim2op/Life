#include <kiln/character/skin_tone.h>

#include <algorithm>
#include <cmath>

namespace kiln::character {

math::Vec3 skin_albedo(float melanin, float hemoglobin) {
  const float m = std::min(1.0f, std::max(0.0f, melanin));
  const float hb = std::min(1.0f, std::max(0.0f, hemoglobin));
  // Melanin volume fraction in the epidermis: ~1% (very light) to ~43% (very deep) (Jacques).
  const float f_mel = 0.01f + 0.42f * m * m * 0.6f + 0.42f * m * 0.4f;
  // Absorption of eumelanin (mm^-1) at 610 / 550 / 465 nm: 6.6e10 * lambda^-3.33.
  const float sigma[3] = {34.9f, 49.6f, 86.8f};
  constexpr float kEpidermis = 0.048f;  // mm
  // Dermis: scattering base (linear) tinted by blood; hemoglobin absorbs G and B most.
  const float base[3] = {0.80f, 0.62f, 0.52f};
  const float blood[3] = {0.10f, 0.62f, 0.48f};
  const float blood_amount = 0.12f + 0.55f * hb;
  float out[3];
  for (int c = 0; c < 3; ++c) {
    const float t = std::exp(-sigma[c] * f_mel * kEpidermis);  // one way through the epidermis
    const float dermis = base[c] * std::exp(-blood[c] * blood_amount);
    out[c] = t * t * dermis;
  }
  return {out[0], out[1], out[2]};
}

}  // namespace kiln::character
