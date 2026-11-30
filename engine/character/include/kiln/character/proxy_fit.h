#pragma once

// Proxy meshes on a shaped body (sub-plan 01 M10): hair cards, eyebrows, eyelashes (MakeHuman .mhclo
// proxies cooked to .kfit, asset::FitHeader). Each proxy vertex is a weighted sum of three body
// vertices plus an offset scaled by how much the body grew along each axis, so the proxy follows
// every body and face slider exactly as MakeHuman fits it. Headless-safe.

#include <kiln/asset/views.h>
#include <kiln/math/math.h>

#include <cstdint>

namespace kiln::character {

// `body`: shaped body positions (fit.body_vertex_count()). `out`: fit.vertex_count() positions.
void fit_proxy(const asset::FitView& fit, const math::Vec3* body, math::Vec3* out);

// The body vertex with the largest weight for each proxy vertex (its skinning source).
uint32_t fit_dominant_vertex(const asset::FitBinding& binding);

}  // namespace kiln::character
