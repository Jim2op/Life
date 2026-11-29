# Getaway / Kiln: checklist

One page: what's done, what needs the Vulkan SDK, what needs you, and what's left. Details and
measurements live in [STATUS.md](../STATUS.md); the plans are [master-plan.md](master-plan.md) and
[plans/01-engine-and-character-creator.md](plans/01-engine-and-character-creator.md), plus the
AI skin pipeline [plans/01b-ai-skin-pipeline.md](plans/01b-ai-skin-pipeline.md) (approved, not started), and the cross-phase
[living-world.md](living-world.md) requirements (NPC reactions, reactive city; adopted 2026-11-29).

Last updated: 2026-11-28. Tests: **344 unit test cases** + 15 ctest entries (incl. GPU golden-image, cook and character-demo runs), all passing in debug, release and AddressSanitizer builds.

---

## ✅ Done

### M0: Toolchain and project
- [x] Git repo (private GitHub: Jim2op/Life), CMake presets, vcpkg dependencies, doctest, Tracy (on-demand)
- [x] Sandbox app opens and closes a window; clean clone builds and passes all tests

### M1: Core and math
- [x] Asserts, logging, allocators (heap, arena, frame arena, pool), `Handle<T>`, containers (`Array`, `SmallVector`, `HashMap`)
- [x] Hashing (FNV-1a, xxHash64), string IDs, sync + async file I/O with crash-safe saves
- [x] SIMD math library (vectors, quaternions, matrices, transforms, bounding volumes, frustum): inverse error 9.5e-7
- [x] Job system: lock-free work stealing, 1M jobs in 0.19 s, one worker per physical core

### M2: Vulkan renderer (done except the RenderDoc check)
- [x] Vulkan 1.3 device on the RTX 4060, swapchain with resize, frames in flight
- [x] Frame graph with automatic barriers, staging uploads, bindless textures, PNG screenshots
- [x] Fly camera with presets (`--camera face/body/profile/top`)
- [x] Vulkan SDK installed; validation + sync validation: **0 errors** over 300 frames with a resize (2 real sync bugs found and fixed)
- [x] HLSL → SPIR-V build step (DXC), pipelines, pipeline cache on disk
- [x] First triangle; lit glTF mesh (basic PBR) matching golden images in ctest
- [ ] RenderDoc capture check (needs RenderDoc installed)

### Character demo (sandbox `--scene character`)
- [x] Mannequin (the real physics body parts) standing, shoved (keys 1–5, R), stepping, falling, getting up, kneeling
- [x] Scripted run (`--demo-script`) in ctest with validation; sequence in `docs/screenshots/character_demo_sequence.png`

### M3: Assets (done)
- [x] Cooked formats: mesh (skin + morphs), skeleton, animation, KTX2 texture, asset index
- [x] Cooker tool: OBJ + MakeHuman `.target` morphs, glTF meshes, PNG/JPG; only re-cooks what changed
- [x] Streaming manager with priorities, a per-frame time budget, and hot reload
- [x] Real MakeHuman body + 348 morph targets cooked (gzipped targets, body-only group); re-cook is a no-op (0.33 s)
- [x] Body + skin streamed into the sandbox in the background (decode/transcode on workers, async uploads): worst frame 1.37 ms
- [x] Texture hot reload swaps the skin live

### M4: ECS and scene
- [x] Archetype ECS, transform hierarchy, system scheduler, render snapshot, fixed timestep
- [x] 100k moving entities in 0.87 ms; bit-identical results over 1000 frames on any thread count

### M5: Animation (CPU side done; GPU side needs the SDK)
- [x] Skeletons, clips, blending, additive layers, IK, look-at, retargeting, root motion
- [x] CPU reference skinning (linear + dual quaternion) and morph targets
- [x] Procedural test humanoid with T-pose / idle / walk
- [x] Life layer: breathing, weight shifts with planted feet, head drift, eye flicks, blinks (200 characters in 0.04 ms)

### M6: Physics part 1 (our own engine)
- [x] Shapes, collision (GJK/EPA, box clipping), broadphase tree, solver, islands, sleeping, CCD, queries, layers
- [x] 20-box stack stable, no tunnelling at 50 m/s, energy never rises, bit-identical on any thread count, 1000 bodies in 2.6 ms

### M7: Physics part 2 (all physics done; one screenshot item needs the SDK)
- [x] Joints (ball, hinge, swing-twist, fixed) with limits, velocity + pose motors, collision filters
- [x] Ragdoll + active ragdoll from a 16-body proxy: pose matching, partial ragdoll, hit reactions, get-up blend
- [x] Verlet chains for hair/cloth tails (length-preserving, body collision, any frame rate)
- [x] Drop test and 200 N push test pass on all 5 body presets (tallest/shortest/heaviest/slimmest); 0.12 ms per ragdoll

### M7b: Jiggle (numeric checks done; golden frames need the SDK)
- [x] 11 soft-tissue regions driven by body shape and age; clothing support; LOD; 200 characters in 0.046 ms
- [x] Heaviest body jiggles ~7x more than the slimmest; a sports top damps the chest ~9x

### M7c: Procedural reactions (numeric checks done; golden frames need the SDK)
- [x] Capture-point balance: absorb in place, procedural recovery steps, or fall
- [x] Reflexes: arm brace, head tuck, knee drop, seeded flinch; get-up from any fallen pose
- [x] 200 random hits all move differently; same seed replays bit-identically; 8 characters in 0.39 ms

### Cross-platform
- [x] Windows + Linux are both first-class targets (plans, code, presets); headless server build verified on Windows
- [x] Only Linux-compatible dependencies

---

## 🎮 Needs the Vulkan SDK (installed 2026-11-28: these are now unblocked)

- [x] Confirm the install (`VULKAN_SDK`, `dxc`, validation layer)
- [x] **M2**: zero validation errors (incl. sync validation) over 300 frames with a resize
- [x] **M2**: shader build step (HLSL → SPIR-V), pipelines + pipeline cache
- [x] **M2**: first triangle, then a glTF mesh with basic PBR (golden screenshots)
- [x] **M2**: bindless heap read by a real shader
- [x] **M3**: sandbox streams the MakeHuman body with no frame over 2 ms; texture hot reload visible on screen
- [x] **M5**: GPU skinning (linear + dual quaternion) matching the CPU reference (0.001 mm)
- [x] **M5**: GPU morph targets, 50 active in < 0.5 ms (0.015 ms on the body)
- [ ] **M5**: golden screenshots of the T-pose and mid-walk; visual check of the 60 s idle
- [ ] **M7**: golden screenshot sequence of a limp ragdoll fall; debug-line rendering
- [ ] **M7b**: golden frame sequence of a run cycle with jiggle
- [x] **M7c**: frame sequence of the reactions (character demo) — per-reaction image comparison in ctest still to do
- [ ] Everything visual from **M8** on (skin, eyes, hair, clothing, the creator app)

---

## 🙋 Needs you

- [x] **Vulkan SDK** install (done 2026-11-28)
- [x] **MakeHuman / MPFB2 CC0 assets**: downloaded 2026-11-28 (base mesh, morphs, rig, eyes, teeth, skins, hair, clothes)
- [x] **Approve sub-plan 01b, AI skin pipeline** ([plans/01b-ai-skin-pipeline.md](plans/01b-ai-skin-pipeline.md)) and answer its questions *(approved 2026-11-29)*
- [ ] **Say when to start** the skin pipeline (S0 setup / S0b procedural work)
- [ ] **Living world decisions** ([living-world.md](living-world.md) §10): C1 AI budget, C2 lethality/blood, C3 voice lines, C4 persistence scope, C5 reputation scope
- [ ] **ufbx** source files download approval (FBX import in the cooker)
- [ ] **Poly Haven CC0 HDRIs** download approval (lighting, M9)
- [ ] **Khronos glTF Validator** download approval (checks M11b exports; cross-platform)
- [ ] **A Linux environment** (e.g. `wsl --install -d Ubuntu-24.04`, admin + download) — first Linux build, ThreadSanitizer run, X11/Wayland check
- [ ] Optional installs: **RenderDoc**, **Tracy viewer**
- [ ] Review gates later: screenshots at **M9** (skin/eyes), **M10** (hair), **M12** (creator), and one Blender import check at **M11b**

---

## 📋 Still to do

### Phase 1 (this sub-plan)
- [ ] **M7c leftovers** (later in the phase): wall/rail grab and landing rolls (need level queries), taser/knockout crumple (gameplay states), mid/far reaction LOD + crowd shove perf scenario
- **Creator first (your decision, 2026-11-29):** M8–M11 model parts now; their physics parts (ragdoll proxy check, hair simulation, swinging garment/earring bones) move to a later engine physics pass.
- [ ] **M8** Rig builder + character DNA *(in progress since 2026-11-29; physics part deferred)*
  - [x] Character DNA: JSON, ~1 KB binary, share codes, migrations, server-side sanitise
  - [x] Skeleton spec (77 joints, sockets, 52 FACS names) and slider catalogues (42 body, 105 face)
  - [x] Shape solver + body builder with realism clamp and fold repair: 1000 random DNAs clean, smooth slider sweeps, 3 ms builds
  - [x] Rig landmarks + skeleton fitter: joints follow every slider (height moves joints)
  - [x] Physics proxy builder (17 bodies, mass from volume + anthropometric tables, physics.json)
  - [ ] **1000-DNA ragdoll drop check fails (411/1000)**: needs rolling resistance in our physics
  - [x] Skin weights on our 77-joint skeleton (body bends correctly in preview poses)
  - [ ] Photoreal upgrade (subdivision, head UV tile, detail maps, 52 face expressions)
  - [ ] Then: a demo app (sandbox: build characters from DNA, tweak, drop/shove)
- [ ] **M8+ photoreal humans** (added at your request): cook-time subdivision with morph transfer (~55k verts), baked pore/wrinkle detail maps, 52-shape FACS face rig
- [ ] **Sub-plan 01b AI skin pipeline** S0–S4 (approved; starts when you say; local only, 4K): S0 setup + procedural pore tiles/tone LUT can run alongside M8; S1 needs M8 + M9; 40 face presets by M12
- [ ] **M9** Skin + eyes rendering *(needs SDK + HDRIs; review gate)*
- [ ] **M10** Hair: strands + cards, GPU hair physics, greying *(needs SDK; review gate)*
- [ ] **M11** Clothing + glasses, hijabs/head coverings, prosthetics, piercings/earrings *(needs MakeHuman clothes + SDK)*
- [ ] **M11b** Character **dev tool** (dev mode, built before the creator app) *(new)*:
  - [ ] Character library in `data/characters/` (save / duplicate / rename / delete)
  - [ ] Kinds: **set player characters** and **named/template NPCs**
  - [ ] Data-driven **roles** (`data/defs/roles.json`: cop, shopkeeper, guard, robber, …) with game defaults per role
  - [ ] **Export with the rig**: glTF 2.0 (`.glb`/`.gltf`) with skeleton, skin weights, morphs live or baked, LOD choice, textures, clothing on/off, animations; also our cooked engine formats; batch export by role
- [ ] **M12** Creator app: inZOI-style drag shaping + presets, dev-only sliders, save/share codes, photo mode; reuses the M11b library/roles/export *(needs SDK; review gate)*
- [ ] **M13** Game-ready characters: LODs, baking, NPC generator (incl. "spawn 10 cops" from role templates), 200 NPCs at 60 fps, `CharacterAPI`

### Later phases (each gets its own sub-plan first)
- [ ] **Living world** L1–L6 ([living-world.md](living-world.md)): built inside Phases 2–7, each phase sub-plan includes its part and the street tests
- [ ] **Phase 2** Online core: networking, dedicated server, prediction, 20 players
- [ ] **Phase 3** The city + next-gen rendering: streaming, ray tracing, weather, time of day
- [ ] **Phase 4** Vehicles: car physics, damage, traffic AI
- [ ] **Phase 5** Cops vs robbers: the first full game loop (alpha)
- [ ] **Phase 6** Progression: persistence, shops, customisation
- [ ] **Phase 7** Launch readiness: performance passes, anti-cheat validation, matchmaking (beta)
