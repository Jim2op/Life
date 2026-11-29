// GPU morph + skinning compute pass vs the CPU reference (sub-plan 01 M5). Needs a Vulkan 1.3 GPU
// and the compiled skin.cs.spv (built with the sandbox's shaders).

#include <doctest/doctest.h>
#include <kiln/anim/skinning.h>
#include <kiln/asset/packing.h>
#include <kiln/render/skinning.h>
#include <kiln/rhi/bindless.h>
#include <kiln/rhi/device.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace kiln;
using math::Mat4;
using math::Quat;
using math::Transform;
using math::Vec3;

namespace {

struct Rng {
  uint64_t s;
  uint64_t next() {
    uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  float unit() { return static_cast<float>(next() >> 40) / static_cast<float>(1u << 24); }
  float sym() { return unit() * 2.0f - 1.0f; }
};

struct Gpu {
  rhi::Device device;
  rhi::BindlessHeap bindless;
  render::GpuSkinner skinner;
  bool ok = false;
  Gpu() {
    rhi::DeviceDesc desc;
    desc.app_name = "kiln_render_tests";
    REQUIRE(device.init(desc));
    REQUIRE(bindless.init(device));
    const std::string spv = std::string(KILN_TEST_SHADER_DIR) + "/skin.cs.spv";
    if (!std::filesystem::exists(spv)) {
      MESSAGE("skin.cs.spv not built (no dxc?): skipped");
      return;
    }
    REQUIRE(skinner.init(device, bindless.layout(), KILN_TEST_SHADER_DIR));
    ok = true;
  }
  ~Gpu() {
    skinner.shutdown();
    bindless.shutdown();
  }
};

struct Mesh {
  std::vector<render::GpuVertex> rest;
  std::vector<asset::PackedSkin> skin;
  std::vector<anim::SkinVertex> cpu;  // same data in CPU form (quantised weights)
  std::vector<asset::MorphTarget> targets;
  std::vector<asset::MorphDelta> deltas;
};

Mesh make_mesh(uint32_t vertices, uint32_t joints, uint32_t targets, float coverage, Rng& r) {
  Mesh m;
  m.rest.resize(vertices);
  m.skin.resize(vertices);
  m.cpu.resize(vertices);
  for (uint32_t v = 0; v < vertices; ++v) {
    const Vec3 p{r.sym(), r.sym() * 1.0f, r.sym() * 0.3f};
    const Vec3 n = math::normalize_or(Vec3{r.sym(), r.sym(), r.sym()}, Vec3::unit_y());
    m.rest[v] = {{p.x, p.y, p.z}, {n.x, n.y, n.z}, {r.unit(), r.unit()}};
    // 1-4 influences, unorm8 summing to 255 (like the cooker).
    const int count = 1 + static_cast<int>(r.next() % 4);
    float w[4] = {0, 0, 0, 0}, sum = 0;
    for (int k = 0; k < count; ++k) sum += w[k] = 0.1f + r.unit();
    uint32_t total = 0;
    for (int k = 0; k < 4; ++k) {
      m.skin[v].joints[k] = static_cast<uint8_t>(r.next() % joints);
      m.skin[v].weights[k] = static_cast<uint8_t>(std::lround(w[k] / sum * 255.0f));
      total += m.skin[v].weights[k];
    }
    m.skin[v].weights[0] = static_cast<uint8_t>(m.skin[v].weights[0] + (255 - static_cast<int>(total)));
    m.cpu[v].position = p;
    m.cpu[v].normal = n;
    for (int k = 0; k < 4; ++k) {
      m.cpu[v].joints[k] = m.skin[v].joints[k];
      m.cpu[v].weights[k] = static_cast<float>(m.skin[v].weights[k]) / 255.0f;
    }
  }
  for (uint32_t t = 0; t < targets; ++t) {
    asset::MorphTarget mt{};
    mt.name = t + 1;
    mt.first_delta = static_cast<uint32_t>(m.deltas.size());
    mt.position_scale = 0.05f;
    mt.normal_scale = 0.2f;
    for (uint32_t v = 0; v < vertices; ++v) {
      if (r.unit() >= coverage) continue;
      asset::MorphDelta d{};
      d.vertex = v;
      for (int a = 0; a < 3; ++a) {
        d.dpos[a] = asset::to_snorm16(r.sym());
        d.dnrm[a] = asset::to_snorm16(r.sym());
      }
      m.deltas.push_back(d);
    }
    mt.delta_count = static_cast<uint32_t>(m.deltas.size()) - mt.first_delta;
    m.targets.push_back(mt);
  }
  return m;
}

std::vector<Transform> random_pose(uint32_t joints, Rng& r) {
  std::vector<Transform> t(joints);
  for (Transform& x : t) {
    x.rotation = Quat::from_axis_angle(math::normalize_or(Vec3{r.sym(), r.sym(), r.sym()}, Vec3::unit_x()), r.sym() * 2.5f);
    x.translation = Vec3{r.sym(), r.sym(), r.sym()} * 0.5f;
  }
  return t;
}

// Runs the pass once and reads the output back. Returns GPU milliseconds of the dispatch.
double run(Gpu& g, render::SkinnedMesh& sm, render::SkinMode mode, bool morphs, std::vector<render::GpuVertex>& out) {
  rhi::Device& d = g.device;
  rhi::Buffer readback;
  const size_t bytes = size_t{sm.vertex_count} * sizeof(render::GpuVertex);
  REQUIRE(rhi::create_buffer(d, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, rhi::MemoryUsage::Readback, readback));
  VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
  qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
  qi.queryCount = 2;
  VkQueryPool pool = VK_NULL_HANDLE;
  REQUIRE(vkCreateQueryPool(d.device(), &qi, nullptr, &pool) == VK_SUCCESS);
  REQUIRE(d.immediate([&](VkCommandBuffer cmd) {
    vkCmdResetQueryPool(cmd, pool, 0, 2);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, pool, 0);
    g.skinner.record(cmd, sm, 0, mode, morphs);
    vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, pool, 1);
    VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    b.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    b.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
    const VkBufferCopy copy{0, 0, bytes};
    vkCmdCopyBuffer(cmd, sm.out.buffer, readback.buffer, 1, &copy);
  }));
  uint64_t ts[2] = {0, 0};
  vkGetQueryPoolResults(d.device(), pool, 0, 2, sizeof(ts), ts, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
  vkDestroyQueryPool(d.device(), pool, nullptr);
  VkPhysicalDeviceProperties props;
  vkGetPhysicalDeviceProperties(d.physical(), &props);
  rhi::invalidate_buffer(d, readback);
  out.resize(sm.vertex_count);
  std::memcpy(out.data(), readback.mapped, bytes);
  rhi::destroy_buffer(d, readback);
  return static_cast<double>(ts[1] - ts[0]) * props.limits.timestampPeriod * 1e-6;
}

float max_error(const std::vector<render::GpuVertex>& gpu, const std::vector<Vec3>& cpu_pos) {
  float e = 0;
  for (size_t v = 0; v < gpu.size(); ++v) {
    const Vec3 g{gpu[v].position[0], gpu[v].position[1], gpu[v].position[2]};
    e = std::max(e, math::length(g - cpu_pos[v]));
  }
  return e;
}

}  // namespace

TEST_CASE("gpu skinning: linear blend and dual quaternion match the CPU reference (M5)") {
  Gpu g;
  if (!g.ok) return;
  Rng r{42};
  const uint32_t nv = 20000, nj = 77;
  Mesh m = make_mesh(nv, nj, 0, 0, r);
  render::SkinMeshDesc desc;
  desc.rest = m.rest.data();
  desc.skin = m.skin.data();
  desc.vertex_count = nv;
  desc.joint_count = nj;
  render::SkinnedMesh sm;
  REQUIRE(g.skinner.create(desc, sm));
  for (int trial = 0; trial < 3; ++trial) {
    const std::vector<Transform> pose = random_pose(nj, r);
    std::vector<Mat4> mats(nj);
    std::vector<anim::DualQuat> dqs(nj);
    for (uint32_t j = 0; j < nj; ++j) {
      mats[j] = pose[j].to_mat4();
      dqs[j] = anim::dual_quat_from_matrix(mats[j]);
    }
    std::vector<Vec3> cp(nv), cn(nv);
    std::vector<render::GpuVertex> out;
    // Linear blend.
    g.skinner.set_pose_linear(sm, 0, mats.data());
    run(g, sm, render::SkinMode::Linear, false, out);
    anim::skin_lbs(m.cpu.data(), nv, mats.data(), cp.data(), cn.data());
    const float e_lbs = max_error(out, cp);
    // Dual quaternion.
    std::vector<float> packed(nj * 8);
    for (uint32_t j = 0; j < nj; ++j) {
      const float v[8] = {dqs[j].real.x, dqs[j].real.y, dqs[j].real.z, dqs[j].real.w,
                          dqs[j].dual.x, dqs[j].dual.y, dqs[j].dual.z, dqs[j].dual.w};
      std::memcpy(&packed[j * 8], v, sizeof(v));
    }
    g.skinner.set_pose_dual_quat(sm, 0, packed.data());
    run(g, sm, render::SkinMode::DualQuaternion, false, out);
    anim::skin_dqs(m.cpu.data(), nv, dqs.data(), cp.data(), cn.data());
    const float e_dqs = max_error(out, cp);
    MESSAGE("trial " << trial << ": max |GPU - CPU| LBS " << e_lbs * 1000 << " mm, DQS " << e_dqs * 1000 << " mm");
    CHECK(e_lbs < 1e-4f);
    CHECK(e_dqs < 1e-4f);
  }
  g.skinner.destroy(sm);
  CHECK(g.device.validation_errors() == 0);
}

TEST_CASE("gpu morphs: 50 active sparse targets match the CPU reference and stay under 0.5 ms (M5 done-when)") {
  Gpu g;
  if (!g.ok) return;
  Rng r{7};
  // The real body's size (14,517 vertices, 77 joints) with 80 expression-like targets, each moving a
  // third of the vertices, 50 of them active.
  const uint32_t nv = 14517, nj = 77, nt = 80;
  Mesh m = make_mesh(nv, nj, nt, 0.33f, r);
  render::SkinMeshDesc desc;
  desc.rest = m.rest.data();
  desc.skin = m.skin.data();
  desc.vertex_count = nv;
  desc.joint_count = nj;
  desc.targets = m.targets.data();
  desc.deltas = m.deltas.data();
  desc.target_count = nt;
  render::SkinnedMesh sm;
  REQUIRE(g.skinner.create(desc, sm));
  std::vector<float> w(nt, 0.0f);
  for (uint32_t t = 0; t < 50; ++t) w[t * nt / 50] = r.sym();
  g.skinner.set_morph_weights(sm, 0, w.data());
  const std::vector<Transform> pose = random_pose(nj, r);
  std::vector<Mat4> mats(nj);
  for (uint32_t j = 0; j < nj; ++j) mats[j] = pose[j].to_mat4();
  g.skinner.set_pose_linear(sm, 0, mats.data());
  std::vector<render::GpuVertex> out;
  double best_ms = 1e9;
  for (int i = 0; i < 5; ++i) best_ms = std::min(best_ms, run(g, sm, render::SkinMode::Linear, true, out));
  // CPU: morphs on the rest pose, then linear blend skinning.
  std::vector<Vec3> pos(nv), nrm(nv);
  for (uint32_t v = 0; v < nv; ++v) {
    pos[v] = m.cpu[v].position;
    nrm[v] = m.cpu[v].normal;
  }
  const anim::MorphInput in{m.targets.data(), m.deltas.data(), nt};
  anim::apply_morphs(in, w.data(), pos.data(), nrm.data());
  std::vector<anim::SkinVertex> morphed = m.cpu;
  for (uint32_t v = 0; v < nv; ++v) {
    morphed[v].position = pos[v];
    morphed[v].normal = nrm[v];
  }
  std::vector<Vec3> cp(nv), cn(nv);
  anim::skin_lbs(morphed.data(), nv, mats.data(), cp.data(), cn.data());
  const float e = max_error(out, cp);
  MESSAGE("14,517 vertices, " << m.deltas.size() << " deltas over 80 targets (50 active): max |GPU - CPU| " << e * 1000
                              << " mm, GPU time " << best_ms << " ms");
  CHECK(e < 1e-4f);
  CHECK(best_ms < 0.5);
  g.skinner.destroy(sm);
  CHECK(g.device.validation_errors() == 0);
}
