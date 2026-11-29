# engine/: the Kiln engine

Kiln is our own C++20/Vulkan engine, built in the spirit of RAGE: data-driven, job-based, streaming-friendly, with its own renderer and its own physics. This page describes **what exists in the code today** (2026-11-29) and how the pieces fit. The plans say what it will become:

- [docs/master-plan.md](../docs/master-plan.md) §2 (architecture, client/server split) and §3 (performance rules and budgets).
- [docs/plans/01-engine-and-character-creator.md](../docs/plans/01-engine-and-character-creator.md): §1 libraries, §4 architecture, milestones M0–M13.
- [STATUS.md](../STATUS.md): what's done, with measurements.

## Ground rules for engine code

- **C++20, no exceptions, no RTTI** (`/EHs-c- /GR-` or `-fno-exceptions -fno-rtti`), warnings as errors (`/W4 /WX` or `-Wall -Wextra -Werror`). Set by `kiln_runtime_flags()` in [cmake/KilnModule.cmake](../cmake/KilnModule.cmake).
- **One module per folder.** `kiln_add_module(<name> [CLIENT_ONLY] SOURCES … PUBLIC_DEPS … DEPS …)` makes the static library `kiln::<name>`. Public headers go in `<module>/include/kiln/<module>/`, private code in `src/`. Every module links Tracy for profiling zones.
- **Headless server:** with `KILN_HEADLESS=ON` (the `server-*` presets), `CLIENT_ONLY` modules are skipped. Modules the server builds must never depend on `platform`, `rhi`, `render`, audio or UI.
- **Memory is explicit:** containers and systems take an `Allocator&`. No general heap allocations per frame on hot paths after warm-up.
- **`Handle<T>`** (index + generation) instead of raw pointers across systems.
- **Deterministic** physics and character building: no unordered iteration, no uninitialised memory, same results whatever the thread count.
- Windows (MSVC) and Linux (GCC/Clang) are both first-class. Platform-specific code sits behind `#if defined(_WIN32)` with a working Linux path next to it.
- Third-party code only from sub-plan 01 §1 (vcpkg manifest in [vcpkg.json](../vcpkg.json)).

## Modules

Listed in dependency order (the order in [CMakeLists.txt](CMakeLists.txt)). **S** = built for the headless server too, **C** = client only.

| Module | | Depends on | What's in it |
|---|---|---|---|
| [`core`](core/) | S | — | Asserts and logging; allocators (heap, linear/frame arena, pool); `Handle<T>`; containers (`Array`, `SmallVector`, open-addressing `HashMap`); FNV-1a and xxHash64, `StringId`; command-line parsing; sync + async file I/O with crash-safe saves; the **job system** (`jobs.h`: work-stealing workers, `JobCounter` dependencies, `parallel_for`) |
| [`math`](math/) | S | core | Own SIMD math: `Vec2/3/4`, `Quat`, `Mat3/4`, `Transform` (TRS), AABB, ray, plane, frustum. Right-handed, +Y up, −Z forward, column vectors (see `scalar.h`) |
| [`asset`](asset/) | S | core, math | `AssetId` (64-bit hash of the normalised cooked path); the **cooked binary formats** (`format.h`: header + 16-byte-aligned sections) for mesh (skin weights + quantised sparse morph deltas), skeleton, animation clip, texture (KTX2/Basis) and the asset index; zero-copy readers (`views.h`); the **streaming manager** (`manager.h`: priorities, async reads, per-frame time budget, hot reload in dev builds) |
| [`scene`](scene/) | S | core, math | Archetype **ECS** (`world.h`: packed component columns, linear queries); transform **hierarchy** with dirty propagation; a **system scheduler** that runs non-conflicting systems in parallel as jobs; the lock-free triple-buffered **render snapshot** for game → render handoff |
| [`anim`](anim/) | S | core, math, asset | Skeleton and pose helpers; clip sampling and blending (lerp, additive, masks), root motion; two-bone IK and look-at; **CPU reference skinning** (linear + dual quaternion) and morph targets, which the GPU versions must match; a procedural test humanoid with T-pose/idle/walk clips; the **life layer** (`life.h`: breathing, weight shifts with planted feet, head drift, blinks) |
| [`physics`](physics/) | S | core, math | Our own rigid-body engine (`world.h` → `PhysicsWorld`): shapes (sphere, capsule, box, convex hull, static triangle mesh), dynamic AABB tree broadphase, GJK/EPA + SAT narrowphase with contact manifolds, sequential-impulse solver with warm starting, islands and sleeping, CCD, raycasts/sweeps/overlaps, collision layers, joints (ball, hinge, swing-twist, fixed) with limits and velocity/PD motors, body drives, debug lines |
| [`character`](character/) | S | core, math, anim, physics | Character physics on top of `physics`: **ragdoll and active ragdoll** (`ragdoll.h`: 16-body proxy, pose matching, partial ragdoll, get-up blend); **Verlet chains** for hair and cloth tails; **soft-tissue jiggle** driven by body shape; **procedural reactions** (`reaction.h`: impact model, capture-point balance, recovery steps, falls, reflexes, seeded variation) |
| [`platform`](platform/) | C | core, SDL3 | One SDL3 window (`window.h`), keyboard/mouse snapshot for tools (`input.h`) |
| [`rhi`](rhi/) | C | core, volk, VMA | Vulkan 1.3 render hardware interface: instance/device with validation + sync validation in debug, capability detection (ray query, mesh shaders, BC), swapchain with resize, VMA buffers and images, staging **uploader**, the **bindless** descriptor heap, sync2 barriers, shader modules, graphics/compute pipelines and the on-disk **pipeline cache**, PNG read/write for screenshots and goldens |
| [`render`](render/) | C | core, math, rhi, asset, libktx | **Frame graph** (`frame_graph.h`: passes declare image use, barriers are computed automatically); perspective camera (reverse-Z, infinite far) with presets; **`GpuAssets`** (registers mesh/texture loaders with the asset manager, transcodes KTX2/Basis to BC7 on job workers, uploads asynchronously) |

Planned but not created yet: `vehicle`, `net`, `audio` (C), `ui` (C), plus the M8+ character runtime (DNA, shape solver, skeleton fitter, physics proxy builder) inside `character`.

## How a frame fits together today

```
 apps/sandbox (main.cpp, scenes.cpp)
   platform::Window ── SDL3 events, input snapshot
   asset::AssetManager ── background file reads ──► render::GpuAssets (transcode on jobs, upload)
   scene / anim / physics / character ── simulation (fixed-step physics, life layer, reactions)
   render::FrameGraph ── passes + automatic barriers ──► rhi (Vulkan, bindless, pipelines) ──► swapchain / PNG
```

- **Physics** steps at a fixed rate (60 Hz by default, jiggle at 120 Hz) and is deterministic.
- **Jobs** do the heavy lifting: physics islands, streaming decode/transcode, parallel ECS systems.
- The RAGE-style overlap of `Update(N)` with `Render(N−1)` has its building block in place (`scene/snapshot.h`, tested), but the sandbox still updates and renders on one thread. The full client app comes with Phase 2.

## Shaders, tools and assets around the engine

- [shaders/](../shaders/): HLSL compiled to SPIR-V with DXC at build time (`cmake/KilnShaders.cmake`). Today: the first triangle and a basic metal/rough PBR mesh shader using vertex pulling and the bindless texture array.
- [tools/cooker](../tools/cooker/): turns source assets (OBJ + MakeHuman `.target(.gz)` morphs, glTF, PNG/JPG) into the cooked formats above. Driven by JSON manifests like [data/cook_makehuman.json](../data/cook_makehuman.json), and re-cooks only what changed.
- [data/](../data/): `source/` (third-party and generated sources, every one listed in `source/LICENSES.md`), `specs/`, `defs/`, `cooked/` (build output, git-ignored).

## Apps and tests that exercise it

- **`apps/sandbox`**: the engine test bed. `--scene triangle | pbr | body | character`, plus `--frames N --screenshot out.png --camera face|body|profile|top`, `--validation`, `--resize-at`, `--hot-reload`, `--demo-script` and more (see `apps/sandbox/src/main.cpp`).
- **`tests/unit/<module>/`**: doctest unit tests for every module (344 test cases), and ctest entries for GPU golden images, cooking and the character demo. Run with `ctest --preset debug --output-on-failure`.

## Adding a module

1. Create `engine/<name>/` with `CMakeLists.txt` calling `kiln_add_module(<name> [CLIENT_ONLY] SOURCES … PUBLIC_DEPS …)`, then `include/kiln/<name>/` and `src/`.
2. Add `add_subdirectory(<name>)` to [CMakeLists.txt](CMakeLists.txt) after its dependencies.
3. Server modules: no client-only dependencies, and check with a `server-debug` build.
4. Add tests in `tests/unit/<name>/`, a Tracy zone per system, and a perf scenario where a budget applies (master plan §3.8).
