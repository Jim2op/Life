# STATUS

Progress log for the Kiln engine + "Getaway". The current sub-plan is **`docs/plans/01-engine-and-character-creator.md`**.

| Milestone | State |
|---|---|
| M0: Toolchain and skeleton project | **Done** (2026-11-28) |
| M1: Core and math | **Done** (2026-11-28) |
| M2: Vulkan RHI | Next (needs the Vulkan SDK installed first) |
| M3–M13 | Not started |

## Environment

- Windows 11, Visual Studio 18 (2026) Community with MSVC, CMake 4.4.3, Ninja (bundled with VS), Git 2.55.
- vcpkg: the copy bundled with Visual Studio (`<VS>\VC\vcpkg`), manifest mode, baseline pinned in `vcpkg-configuration.json`.
- Vulkan SDK: **not installed yet**. Needed before M2.

## M1: Core and math

Started and finished 2026-11-28. One commit per task (`git log --oneline`).

### What was built
- `kiln::core`
  - `assert.h`: `KILN_ASSERT`, `KILN_ASSERT_MSG`, `KILN_VERIFY`, swappable handler (on in Debug/RelWithDebInfo).
  - `log.h`: thread-safe logger, up to 8 sinks, level filter, stack-only formatting (no heap).
  - `allocator.h`: `HeapAllocator` (live + monotonic counters for the per-frame zero-allocation check), `LinearAllocator` (markers), `FrameArena` (double-buffered), `PoolAllocator` (free list, leak assert). The general allocator is the "simple" option from the plan (tracked OS heap); TLSF can replace it later behind the same interface.
  - `handle.h`: `Handle<T>` (index + generation) and `HandlePool<T>` slot map.
  - `array.h` / `small_vector.h` / `hash_map.h`: explicit-allocator containers. HashMap is linear probing with backward-shift erase and deterministic iteration order.
  - `hash.h` / `string_id.h`: FNV-1a (constexpr), xxHash64 (own implementation, reference vectors), `StringId` + `_sid` literal + debug interning.
  - `jobs.h`: work-stealing job system (per-worker queues, owner LIFO / thief FIFO), `JobCounter`, waiting threads run jobs, `parallel_for` (function pointer or lambda), Tracy zones + thread names, no allocations after `init`.
  - `file.h`: `read_file` / atomic `write_file` (tmp + flush + rename), UTF-8 paths, `AsyncFileReader` (one I/O thread, caller-owned requests, cancel on shutdown).
- `kiln::math` (new module, headless-safe): Vec2/Vec3/Vec4 (SSE + scalar fallback), Quat, Mat3/Mat4 (SSE products, double-precision inverse), projections (RH zero-to-one, reversed-Z infinite, ortho), `look_at`, `Transform` + `decompose`, AABB/Sphere/Plane/Ray/Frustum. Conventions in `engine/math/include/kiln/math/scalar.h`.
- New `asan` preset (MSVC AddressSanitizer). Tracy switched to `on-demand` (it only records while a viewer is connected, so long runs don't grow memory).

### Done-when evidence
| Check | Result |
|---|---|
| More than 150 unit tests | **185 test cases** (110 core + 75 math), 63,474 assertions, all pass in debug, release and asan. In release 3 assert tests are compiled out (182 run). |
| Quaternion slerp accuracy | Constant angular speed within 1e-4 rad over 200 random pairs × 9 steps; endpoints exact; shortest path; stable for near-identical inputs |
| Decomposition accuracy | 2000 random TRS: translation error 0, scale 2.1e-6, rotation 4.5e-7 rad. Rebuilt matrix max error 1.1e-6 (1000 cases). Mirrored matrices handled. |
| Matrix inverse error < 1e-5 | Worst max \|M·inv(M) − I\| = **9.5e-7** (1000 random TRS), **1.8e-7** (1000 dense) |
| Job stress: 1M jobs, none lost or duplicated | Pass: 1M jobs from one thread; 1M leaves spawned by 1000 jobs on all workers; 400k jobs from 4 concurrent submitter threads. Each job marks its own slot; every slot checked == 1. 30 consecutive runs of all 16 job tests: 0 failures. |
| TSAN-like checks under clang where available | **TSAN not run: not available here.** clang-cl isn't installed, and ThreadSanitizer doesn't support Windows. Substitute: the full suite (including every job stress test) passes under **MSVC AddressSanitizer** (`cmake --preset asan`). |

### Measurements and known issues
- 1M single jobs pushed from one thread onto 8 threads: ~1.1 s in release (~1.1 µs/job). This is the worst case: every job goes to one queue and 7 thieves contend on its spinlock. Not an M1 criterion, but too slow for the long run. **Follow-up:** replace the per-queue spinlock with a lock-free Chase-Lev deque, measured against a jobs perf scenario, before M4 (ECS scheduler) relies on fine-grained jobs. Tracy on-demand made no difference to this number.
- `HashMap` iteration order is deterministic, but simulation code still must not depend on it (rule in `CLAUDE.md`).

## M0: Toolchain and skeleton project

Started and finished 2026-11-28. Commit `91257de` (code) + this status update.

### What was built
- git repo, `.gitignore`, `.gitattributes` (LF line endings).
- `CMakePresets.json`: `debug`, `release`, `relwithdebinfo` (Ninja + MSVC 14.51, x64-windows). Build from a VS developer shell: `. .\tools\scripts\dev-shell.ps1`.
- `vcpkg.json` + `vcpkg-configuration.json` (baseline `ba33ef1a`): sdl3, volk, vulkan-memory-allocator, imgui (docking, sdl3 + vulkan bindings), stb, ktx, basisu, cgltf, yyjson, doctest, tracy.
- `cmake/KilnModule.cmake`: `kiln_add_module()` (static lib `kiln::<name>`, public headers in `include/kiln/<name>/`, Tracy linked, `CLIENT_ONLY` modules skipped when `KILN_HEADLESS=ON`). Runtime flags: `/W4 /WX /permissive- /EHs-c- /GR-`, `_HAS_EXCEPTIONS=0`. Tests opt back into `/EHsc`.
- `kiln::core` (headless-safe): version, `CommandLine` (non-allocating argv parser).
- `kiln::platform` (client-only): SDL3 `Window` with Tracy zones.
- `apps/sandbox`: `--frames N`, `--hidden`; Tracy `FrameMark` per frame.
- `tests/unit`: doctest runner, `kiln_core_tests`.

### Done-when evidence
| Check | Result |
|---|---|
| `cmake --preset debug` / `--build` / `ctest` from a **clean clone** (`git clone` into scratch dir) | Pass: configure 0, build 0 (no warnings), ctest 2/2 passed, total 20 s with vcpkg binary cache. First-ever configure (cold vcpkg) took 451 s. |
| Unit tests | `kiln_core_tests`: 6 test cases, 20 assertions, all pass |
| Sandbox opens and closes a window with `--frames 10` | Pass: visible window, "Ran 10 frames", exit 0, 329 ms. Also a ctest smoke test `sandbox_smoke_10_frames` (hidden window) |
| Tracy hooked up | Client compiled in (`TRACY_ENABLE`), zones in `Window::open/pump_events`, per-frame zone + `FrameMark`. **Not yet checked with the Tracy viewer** (not installed); do this when the viewer is installed. |

### Deviations and notes
- **ufbx** is not in the vcpkg registry. It's only needed by `tools/` from M3; it will be vendored then (MIT) and recorded in `data/source/LICENSES.md`.
- Release and relwithdebinfo presets are defined but only `debug` was built at M0.
- `KILN_HEADLESS=ON` is wired but not built at M0 (no headless app exists yet).

### Plan changes recorded during M0
- Body slider catalogue (dev-only sliders; players shape by dragging regions + presets, inZOI as the UX reference). Accessories: glasses, head coverings (hijab), prosthetics, piercings and earrings. These are in sub-plan 01 §4 and M8/M11/M12, requested by the user.
- Secondary motion: jiggle (new M7b), GPU hair simulation (M10), life layer with breathing, idle and blinks (M5), with budgets in §6. Requested by the user.
- New rule in `CLAUDE.md`: every asset's source is recorded in `data/source/LICENSES.md`, including generated assets.
- Procedural reactions (new M7c, added after M1): hits, pushes and falls generated by physics + balance controller + reflex behaviours instead of canned clips, per-character physicality from DNA, seeded variation, server-authoritative outcomes, LOD, budget 1.0 ms for 8 characters. Requested by the user.
- Project root corrected to `C:\Games\Life` in the plans.
