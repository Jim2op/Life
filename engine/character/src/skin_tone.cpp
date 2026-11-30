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

math::Vec3 hair_albedo(float eumelanin, float pheomelanin, float grey) {
  const float e = std::min(1.0f, std::max(0.0f, eumelanin));
  const float p = std::min(1.0f, std::max(0.0f, pheomelanin));
  const float g = std::min(1.0f, std::max(0.0f, grey));
  // Eumelanin ramp through reference hair colours (linear RGB of rendered hair, which scatters
  // and is far less saturated than a single fibre's absorption suggests).
  constexpr float kRamp[5][3] = {
      {0.80f, 0.72f, 0.55f},  // 0.00 platinum blond
      {0.55f, 0.40f, 0.22f},  // 0.25 golden blond
      {0.25f, 0.15f, 0.08f},  // 0.50 light brown
      {0.08f, 0.05f, 0.03f},  // 0.75 dark brown
      {0.02f, 0.018f, 0.016f} // 1.00 black
  };
  const float x = e * 4.0f;
  const int k = std::min(3, static_cast<int>(x));
  const float t = x - static_cast<float>(k);
  // Pheomelanin: red-orange pigment, absorbs green and blue (ginger at low eumelanin, auburn above).
  constexpr float kRed[3] = {1.1f, 0.45f, 0.25f};
  const float white[3] = {0.78f, 0.77f, 0.74f};  // unpigmented hair: slightly warm
  float out[3];
  for (int c = 0; c < 3; ++c) {
    const float base = kRamp[k][c] + (kRamp[k + 1][c] - kRamp[k][c]) * t;
    const float pigmented = base * (1.0f + (kRed[c] - 1.0f) * p);
    out[c] = pigmented * (1.0f - g) + white[c] * g;
  }
  return {out[0], out[1], out[2]};
}

}  // namespace kiln::character
