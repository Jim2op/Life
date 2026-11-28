// Frame graph compile tests: no GPU needed (imported images use fake handles).
#include <doctest/doctest.h>
#include <kiln/render/frame_graph.h>

using namespace kiln::render;

namespace {

VkImage fake_image(uintptr_t v) { return reinterpret_cast<VkImage>(v); }

void noop(PassContext&, void*) {}

const BarrierRecord* find(const FrameGraph& g, uint32_t pass, ResourceId res) {
  for (const BarrierRecord& b : g.barriers()) {
    if (b.pass == pass && b.resource == res) return &b;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("frame graph: access states map to the right layouts") {
  CHECK(state_for(Access::ColorWrite).layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  CHECK(state_for(Access::DepthWrite).layout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
  CHECK(state_for(Access::DepthRead).layout == VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
  CHECK(state_for(Access::ShaderRead).layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  CHECK(state_for(Access::StorageWrite).layout == VK_IMAGE_LAYOUT_GENERAL);
  CHECK(state_for(Access::TransferSrc).layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  CHECK(state_for(Access::Present).layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  CHECK(state_for(Access::None).layout == VK_IMAGE_LAYOUT_UNDEFINED);
}

TEST_CASE("frame graph: single pass writes the swapchain then it is presented") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {640, 480},
                                       Access::None, Access::Present);
  g.add_pass("clear", &noop, nullptr).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  CHECK(g.active_pass_count() == 1);
  const BarrierRecord* before = find(g, 0, sc);
  REQUIRE(before != nullptr);
  CHECK(before->old_layout == VK_IMAGE_LAYOUT_UNDEFINED);
  CHECK(before->new_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  const BarrierRecord* final_b = find(g, FrameGraph::kFinalPass, sc);
  REQUIRE(final_b != nullptr);
  CHECK(final_b->old_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  CHECK(final_b->new_layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  CHECK((final_b->src_access & VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT) != 0);
}

TEST_CASE("frame graph: an acquired swapchain image's first transition waits on color-attachment output") {
  // The acquire semaphore is waited on at COLOR_ATTACHMENT_OUTPUT; the layout transition must chain
  // to it (sync validation: WRITE_AFTER_READ against vkAcquireNextImageKHR otherwise).
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {640, 480},
                                       Access::Acquired, Access::Present);
  g.add_pass("clear", &noop, nullptr).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  const BarrierRecord* before = find(g, 0, sc);
  REQUIRE(before != nullptr);
  CHECK(before->old_layout == VK_IMAGE_LAYOUT_UNDEFINED);
  CHECK((before->src_stage & VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT) != 0);
}

TEST_CASE("frame graph: write then read inserts a write-to-read barrier with a layout change") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  const ResourceId tex = g.import_image("hdr", fake_image(2), VK_NULL_HANDLE, VK_FORMAT_R16G16B16A16_SFLOAT, {64, 64},
                                        Access::None, Access::None);
  g.add_pass("scene", &noop, nullptr).write(tex, Access::ColorWrite);
  g.add_pass("tonemap", &noop, nullptr).read(tex, Access::ShaderRead).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  const BarrierRecord* b = find(g, 1, tex);
  REQUIRE(b != nullptr);
  CHECK(b->old_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  CHECK(b->new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  CHECK(b->src_stage == VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
  CHECK(b->src_access == VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  CHECK((b->dst_access & VK_ACCESS_2_SHADER_SAMPLED_READ_BIT) != 0);
}

TEST_CASE("frame graph: read after read in the same layout needs no barrier") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  const ResourceId tex = g.import_image("lut", fake_image(2), VK_NULL_HANDLE, VK_FORMAT_R8G8B8A8_UNORM, {64, 64},
                                        Access::ShaderRead, Access::ShaderRead);
  g.add_pass("a", &noop, nullptr).read(tex, Access::ShaderRead).write(sc, Access::ColorWrite);
  g.add_pass("b", &noop, nullptr).read(tex, Access::ShaderRead).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  CHECK(find(g, 0, tex) == nullptr);
  CHECK(find(g, 1, tex) == nullptr);
  CHECK(find(g, FrameGraph::kFinalPass, tex) == nullptr);
}

TEST_CASE("frame graph: write after write in the same layout still synchronises") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  g.add_pass("opaque", &noop, nullptr).write(sc, Access::ColorWrite);
  g.add_pass("ui", &noop, nullptr).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  const BarrierRecord* b = find(g, 1, sc);
  REQUIRE(b != nullptr);
  CHECK(b->old_layout == b->new_layout);
  CHECK(b->src_access == VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

TEST_CASE("frame graph: read then write (WAR) waits on the reading stage") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  const ResourceId buf = g.import_image("history", fake_image(3), VK_NULL_HANDLE, VK_FORMAT_R16G16B16A16_SFLOAT,
                                        {64, 64}, Access::ShaderRead, Access::None);
  g.add_pass("taa", &noop, nullptr).read(buf, Access::ShaderRead).write(sc, Access::ColorWrite);
  g.add_pass("store history", &noop, nullptr).write(buf, Access::StorageWrite).side_effect();
  REQUIRE(g.compile(nullptr));
  const BarrierRecord* b = find(g, 1, buf);
  REQUIRE(b != nullptr);
  CHECK((b->src_stage & (VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT)) != 0);
  CHECK(b->src_access == VK_ACCESS_2_NONE);  // nothing to make visible, only execution order
  CHECK(b->new_layout == VK_IMAGE_LAYOUT_GENERAL);
}

TEST_CASE("frame graph: passes whose output nobody uses are culled") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  const ResourceId unused = g.create_image("debug overlay", {VK_FORMAT_R8G8B8A8_UNORM, {64, 64}});
  const ResourceId used = g.create_image("bloom", {VK_FORMAT_R16G16B16A16_SFLOAT, {32, 32}});
  g.add_pass("debug", &noop, nullptr).write(unused, Access::ColorWrite);
  g.add_pass("bloom", &noop, nullptr).write(used, Access::ColorWrite);
  g.add_pass("composite", &noop, nullptr).read(used, Access::ShaderRead).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));  // nullptr device: transients get no memory, fine for compile tests
  CHECK(g.active_pass_count() == 2);
  CHECK_FALSE(g.pass_active(0));
  CHECK(g.pass_active(1));
  CHECK(g.pass_active(2));
}

TEST_CASE("frame graph: side-effect passes are never culled") {
  FrameGraph g;
  const ResourceId t = g.create_image("readback", {VK_FORMAT_R8G8B8A8_UNORM, {8, 8}});
  g.add_pass("capture", &noop, nullptr).write(t, Access::TransferDst).side_effect();
  REQUIRE(g.compile(nullptr));
  CHECK(g.pass_active(0));
}

TEST_CASE("frame graph: transient usage flags are derived from accesses") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  const ResourceId hdr = g.create_image("hdr", {VK_FORMAT_R16G16B16A16_SFLOAT, {64, 64}});
  g.add_pass("scene", &noop, nullptr).write(hdr, Access::ColorWrite);
  g.add_pass("post", &noop, nullptr).read(hdr, Access::ShaderRead).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  const VkImageUsageFlags usage = g.image_usage(hdr);
  CHECK((usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0);
  CHECK((usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0);
  CHECK((usage & VK_IMAGE_USAGE_STORAGE_BIT) == 0);
}

TEST_CASE("frame graph: depth attachment uses the depth aspect") {
  FrameGraph g;
  const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                       Access::None, Access::Present);
  const ResourceId depth = g.create_image("depth", {VK_FORMAT_D32_SFLOAT, {64, 64}});
  g.add_pass("scene", &noop, nullptr).write(depth, Access::DepthWrite).write(sc, Access::ColorWrite);
  REQUIRE(g.compile(nullptr));
  const BarrierRecord* b = find(g, 0, depth);
  REQUIRE(b != nullptr);
  CHECK(b->aspect == VK_IMAGE_ASPECT_DEPTH_BIT);
  CHECK(b->new_layout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
  // Pooled transients are reused by frames still in flight: the first use waits on prior writes.
  CHECK(b->src_stage == VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
  CHECK((b->src_access & VK_ACCESS_2_MEMORY_WRITE_BIT) != 0);
}

TEST_CASE("frame graph: reset keeps capacity so steady-state frames don't allocate") {
  kiln::core::HeapAllocator heap;
  FrameGraph g(heap);
  auto build = [&] {
    g.reset();
    const ResourceId sc = g.import_image("swapchain", fake_image(1), VK_NULL_HANDLE, VK_FORMAT_B8G8R8A8_SRGB, {64, 64},
                                         Access::None, Access::Present);
    const ResourceId hdr = g.create_image("hdr", {VK_FORMAT_R16G16B16A16_SFLOAT, {64, 64}});
    g.add_pass("scene", &noop, nullptr).write(hdr, Access::ColorWrite);
    g.add_pass("post", &noop, nullptr).read(hdr, Access::ShaderRead).write(sc, Access::ColorWrite);
    REQUIRE(g.compile(nullptr));
  };
  build();  // warm-up
  const uint64_t before = heap.total_allocations();
  for (int i = 0; i < 10; ++i) build();
  CHECK(heap.total_allocations() == before);
}
