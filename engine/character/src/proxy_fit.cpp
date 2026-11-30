#include <kiln/character/proxy_fit.h>

#include <cmath>

namespace kiln::character {

void fit_proxy(const asset::FitView& fit, const math::Vec3* body, math::Vec3* out) {
  const asset::FitHeader& h = fit.header();
  float scale[3];
  for (int a = 0; a < 3; ++a) {
    const math::Vec3 p = body[h.scale_body[a][0]], q = body[h.scale_body[a][1]];
    const float d = a == 0 ? p.x - q.x : a == 1 ? p.y - q.y : p.z - q.z;
    scale[a] = std::fabs(d) / h.scale_base[a];
  }
  const asset::ArrayView<asset::FitBinding> b = fit.bindings();
  for (uint32_t v = 0; v < b.count; ++v) {
    const asset::FitBinding& f = b.data[v];
    const math::Vec3 p = body[f.body[0]] * f.weight[0] + body[f.body[1]] * f.weight[1] + body[f.body[2]] * f.weight[2];
    out[v] = p + math::Vec3{f.offset[0] * scale[0], f.offset[1] * scale[1], f.offset[2] * scale[2]};
  }
}

uint32_t fit_dominant_vertex(const asset::FitBinding& f) {
  uint32_t best = 0;
  for (uint32_t k = 1; k < 3; ++k)
    if (f.weight[k] > f.weight[best]) best = k;
  return f.body[best];
}

}  // namespace kiln::character
