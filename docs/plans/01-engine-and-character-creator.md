# Sub-plan 01: Engine Foundations + Realistic Character Creator

> This is Phase 1 of the master plan (`docs/master-plan.md`). The master plan's game vision, optimisation budgets and canonical repo layout take priority over this file. The repo layout below is the Phase 1 subset of it (project root `C:\Games\Life`).

**Audience:** Claude Code. You'll work through this plan milestone by milestone (several can be in progress at once where dependencies allow).
**Goal:** Build, from scratch, a custom C++ game engine in the spirit of Rockstar's RAGE: data-driven, job-based, streaming-friendly, with its own renderer and its own physics. On top of it, build a realistic, game-style character creator (GTA Online-style flow, inZOI-style direct shaping, Character Creator-level realism). The creator is the engine's first "game". The larger open-world game comes later on the same engine.

> **Scope note:** RAGE is thousands of person-years of work. "Like RAGE" here means its *architecture* (job system, asset streaming, data-driven entities, a physically based renderer, a ragdoll physics engine with active-ragdoll support). It does not mean its feature set. Every milestone below is designed to be buildable and verifiable by Claude Code alone. Ultra-realism ultimately also depends on **art data** (scans, textures). See §3.

Engine codename: **Kiln** (rename freely). Project root: `C:\Games\Life`.

---

## 1. Technology decisions (fixed; don't re-litigate)

| Area | Choice | Why |
|---|---|---|
| Language | C++20 | Industry standard for engines; RAGE is C++ |
| Build | CMake ≥ 3.28 + Ninja, vcpkg manifest mode | Reproducible from the command line |
| Compiler | MSVC (Visual Studio 2026) on Windows; GCC 13+ and Clang 17+ on Linux | Windows and Linux are both first-class targets (master plan §3.0) |
| Graphics API | **Vulkan 1.3** (dynamic rendering, synchronization2, descriptor indexing, buffer device address) + optional `VK_KHR_ray_query`/`acceleration_structure` and `VK_EXT_mesh_shader`, detected at startup with fallbacks | Modern, portable, debuggable with validation layers + RenderDoc. Design the RHI for ray tracing + mesh shaders from M2 so Phase 3 (GTA 6-class visuals) needs no rewrite |
| Vulkan helpers | volk (loader), VMA (memory) | Avoid boilerplate, not abstraction |
| Shaders | HLSL compiled with DXC → SPIR-V at build time | One language, good tooling |
| Window / input / gamepad / audio | SDL3 | Thin, reliable platform layer |
| Debug/dev UI | Dear ImGui (docking) | Tools, profiler, inspectors |
| Images | stb_image, KTX2 + Basis Universal for cooked textures | Fast loads, GPU-compressed |
| Mesh import (tools only) | cgltf (glTF 2.0), ufbx (FBX) | Source formats in, own binary format out |
| JSON | yyjson | DNA, specs, configs |
| Tests | doctest | Header-only, fast |
| Profiling | Tracy | Frame, job and GPU zones |
| Math | **Own** SIMD math library (`kiln::math`) | Engine core; fully tested |
| Physics | **Own** (`kiln::physics`) | Required: the rig must run on our own physics engine |
| ECS / scene | **Own** archetype ECS | RAGE-like data-driven entities |

Third-party code is allowed **only** from this table unless a milestone says otherwise. All of it is permissively licensed (MIT/BSD/zlib/Apache).

---

## 2. Repository layout

```
Life/
├─ CLAUDE.md                # agent rules (read first)
├─ README.md                # folder map
├─ docs/master-plan.md      # master plan
├─ docs/plans/01-engine-and-character-creator.md   # this file
├─ STATUS.md                # milestone progress log (agent keeps updated)
├─ CMakeLists.txt  vcpkg.json  CMakePresets.json
├─ engine/
│  ├─ core/        # types, asserts, logging, memory (arenas/pools), containers, strings, hashing, jobs, file I/O
│  ├─ math/        # vec/quat/mat, SIMD, transforms, geometry tests
│  ├─ platform/    # SDL3 window, input, timing, gamepad
│  ├─ rhi/         # Vulkan render hardware interface (device, swapchain, buffers, textures, pipelines, barriers)
│  ├─ render/      # frame graph, materials, lighting, shadows, post, skin/eye/hair renderers
│  ├─ asset/       # asset IDs, cooked formats, async streaming, hot reload
│  ├─ scene/       # ECS, transforms hierarchy, components, systems scheduler
│  ├─ anim/        # skeleton, clips, blending, skinning (GPU), IK, morph targets
│  ├─ physics/     # rigid bodies, shapes, broadphase/narrowphase, solver, joints, ragdoll, active ragdoll, verlet chains
│  └─ character/   # DNA, shape solver, skeleton fitter, skin compositor, hair/cloth fitting, physics proxy builder
├─ tools/
│  ├─ cooker/      # source assets → cooked binaries (CLI)
│  └─ rigbuilder/  # builds skeleton spec + skin weights + correctives from base mesh
├─ apps/
│  ├─ sandbox/     # engine test bed
│  └─ creator/     # the character creator
├─ shaders/        # HLSL
├─ data/
│  ├─ source/      # raw third-party assets (with LICENSES.md)
│  ├─ specs/       # skeleton_spec.json, dna_schema.json, physics_schema.json
│  └─ cooked/      # build output (gitignored)
└─ tests/          # unit tests + golden-image tests + physics scenario tests
```

---

## 3. Asset strategy (where realism comes from)

Claude Code can write every system, but it can't sculpt or scan faces. So:

1. **Base human: MakeHuman / MPFB2 assets (CC0).** These give a unified male/female base mesh, hundreds of morph targets (face and body), a skeleton, CC0 clothing, eyebrows, eyelashes, teeth and eyes. Import them with `tools/cooker` and record the source and licence in `data/source/LICENSES.md`.
2. **Heritage parents:** start with procedurally generated "parents" (random combinations of MakeHuman targets within realistic ranges). Later the user can drop in licensed scan heads, wrapped to the base topology. The pipeline must accept them without code changes.
3. **Skin detail:** procedural pore/micro-normal generation (tileable noise baked to textures by the cooker) plus melanin/hemoglobin-based albedo. Higher realism later through user-supplied scan textures (e.g. TexturingXYZ-style), same slots.
4. **Hair:** a procedural **groom generator** (guide curves → interpolated strands → hair cards for LODs), written by Claude Code. Styles are defined as data.
5. **Lighting:** CC0 HDRIs from Poly Haven for IBL presets.
6. **The user supplies any paid or licensed asset.** Never download assets with unclear licences. Ask the user.

---

## 4. Architecture summary

- **Core:** no exceptions, no RTTI in runtime code. Explicit allocators (frame arena, pool, general). `Handle<T>` (index + generation) instead of raw pointers across systems.
- **Job system:** a fixed worker pool with per-thread work-stealing deques. `JobCounter` for dependencies. All heavy work (skinning prep, morph evaluation, physics islands, streaming decode) runs as jobs.
- **Frame pipeline (RAGE-style decoupling):** `Update(N)` runs in parallel with `Render(N-1)`. The game thread writes a render snapshot into a double-buffered render-state; the render thread consumes it.
- **Physics** runs at a **fixed 60 Hz** (configurable, with substeps) and is interpolated for rendering.
- **Renderer:** a frame graph with automatic barriers. A hybrid pipeline: visibility/depth prepass → clustered forward+ for skin/eyes/hair (needs custom shading) → screen-space SSS → TAA → tonemap (AgX) → post.
- **Assets:** every asset has a 64-bit hashed `AssetId`. Assets are cooked to versioned binaries, streamed asynchronously, and hot-reloaded in dev builds.
- **Character runtime is shared** by the creator and any future game. The creator is just UI + scene on top.

### CharacterDNA (canonical data)

```jsonc
{
  "schema": 1,
  "seed": 918273,
  "sex": 0.0,
  "heritage": { "parentA": 12, "parentB": 31, "shapeMix": 0.55, "skinMix": 0.4 },
  "face":  { "nose.width": 0.2, "jaw.width": -0.1 },          // ~100 keys, each −1..1
  "body":  { "height": 0.3, "muscle": 0.6, "fat": 0.2,
             "chest.size": 0.4, "waist.width": -0.2, "hips.width": 0.1 },  // ~40 keys, each −1..1 (see Body sliders)
  "skin":  { "melanin": 0.62, "hemoglobin": 0.4, "age": 34, "freckles": 0.1 },
  "eyes":  { "iris": 7, "irisHue": 0.1 },
  "hair":  { "style": "short_fade_02", "melanin": 0.9, "pheomelanin": 0.1, "grey": 0.0 },
  "overlays": [ { "id": "scar_cheek_l", "opacity": 0.8 } ],
  "outfit": [ "tshirt_basic:black", "jeans_slim:indigo" ],
  "accessories": [ "glasses_round:gold", "hijab_wrap_01:olive" ],
  "piercings": [ { "site": "ear_lobe_l", "item": "hoop_small:gold" }, { "site": "nose_nostril_r", "item": "stud_01:silver" } ],
  "prosthetics": [ { "limb": "leg_l", "level": "below_knee", "style": "blade_01:carbon" } ],
  "meta": { "name": "Officer Dana Reyes", "id": "npc_reyes", "kind": "npc", "roles": ["cop", "patrol"], "notes": "" }
}
```

- Binary form: quantized to 8–16 bits per value, about 1 KB. Base64 "share code".
- **Deterministic:** the same DNA + the same assets always give a bit-identical mesh and physics proxy. This is tested.
- Schema versioned, with `migrate_vN_to_vN+1()` functions.

### Body sliders (`data/specs/body_sliders.json`)

The body is shaped from the MakeHuman base mesh through a catalogue of sliders. Each slider is data, not code: adding one means editing the catalogue, not recompiling. **Sliders are the internal model and a developer tool only.** Players never see them: they shape the character by dragging regions and picking presets (M12), which write these slider values.

- **Catalogue entry:** `key` (e.g. `chest.size`), UI group, display name, range −1..1, default 0, and what it drives: MakeHuman morph targets (with weights for the − and + directions), skeleton fitter offsets (joint positions/lengths), or both. It also records which body region it belongs to (for drag sculpting) and whether it is symmetric.
- **Starting set (~40):**
  - *Overall:* height, weight/fat, muscle, body frame (narrow↔broad), proportions (leg length vs torso).
  - *Upper body:* neck length, neck thickness, shoulder width, shoulder slope, chest width, chest depth, chest/breast size, breast shape (lift, spacing), back width, belly size, waist width.
  - *Arms:* arm length, upper arm thickness, forearm thickness, hand size.
  - *Lower body:* hip width, glute size, thigh thickness, calf thickness, leg length, knee shape, foot size.
  - *Head–body:* head size (relative to body).
- **Height and lengths** go through the skeleton fitter (joint positions change; topology and rest orientations never do), so animations retarget for free. **Widths and volumes** go through morph targets. Sliders that do both (e.g. shoulder width) drive both.
- **Sex blend** applies to every slider: the same `chest.size` key drives male and female targets, blended by `sex`.
- **Realism clamp:** a constraint layer limits combinations to plausible human ranges (for example, extreme muscle + extreme fat), so no slider combination produces broken geometry. The randomizer samples realistic distributions per slider.
- **Mass follows shape:** the physics proxy rebuilds from the shaped body, so a heavier or taller character ragdolls with the right mass and inertia.

### Secondary motion (no stiff characters)

Characters must never look stiff. Soft tissue and hair react to movement, and this must stay cheap enough for 200 characters on screen.

**Jiggle (soft tissue):**
- **Jiggle bones** in the rig contract: chest L/R, belly, glutes L/R, thighs L/R, upper arms L/R, cheeks/jowls. They are skinned like any bone, but their offsets come from simulation, not animation.
- **Solver:** each is a damped spring (position + small rotation) driven by its parent bone's acceleration in local space. Runs in `kiln::physics` at the fixed 60 Hz step with substeps, batched with SIMD over all characters, no allocations, deterministic.
- **Per character from DNA:** stiffness, damping, mass and travel limit come from the body sliders (`fat`, `chest.size`, `muscle`, glute/belly/thigh sizes) and age. A heavier, softer body moves more and settles slower. The values are computed when the character is built, never per frame.
- **Clothing support:** garments declare a support value per region (e.g. a sports top damps chest motion, tight jeans damp thighs). Applied as a multiplier, not a separate sim.
- **LOD:** full sim near the camera, a cheaper single-axis spring mid-distance, off far away (offsets fade to zero so nothing pops).

**Hair:**
- **Simulate guides, render strands.** Only guide strands (about 64–256 per groom) are simulated on the GPU in compute, using Verlet/position-based dynamics with length, bending and root-follow constraints. Render strands are interpolated from the guides. That keeps simulation cost independent of strand count.
- **Collision:** against head, neck and shoulder capsules from the physics proxy, plus the hair-volume flag from head coverings.
- **Forces:** gravity, wind, and the character's own velocity and acceleration. Root-follow and a per-style stiffness keep short styles from looking floppy.
- **Stable at any frame rate:** fixed substep size, frame-rate independent damping, and a clamp on large teleports (cuts, respawns) so hair never explodes.
- **Simulation LOD:** player and close characters get full guide sim; mid distance uses fewer guides; hair cards at distance use a few Verlet bone chains on the CPU (from M7); far away there's no sim. Eyebrows, eyelashes and stubble aren't simulated.

Both systems ship with Tracy zones and perf scenarios (§6 budgets).

### Rig contract (`data/specs/skeleton_spec.json`)

- Fixed hierarchy for all humans: about 80 body joints (root, pelvis, spine_01–03, neck_01–02, head, clavicles, arms + twist bones, full fingers, legs + twist, feet, toes), plus face joints (jaw, eyes, tongue) and **FACS blendshapes** (ARKit-compatible names) for expressions.
- Sockets: `weapon_r`, `weapon_l`, `back`, `holster_r`, `head_attach`, `glasses`, piercing sites (see M11; these are surface anchors on the mesh, not bones), prosthetic mount points on each arm and leg (at the elbow/knee and mid-segment levels), IK targets.
- Secondary chains flagged `simulated` (ponytail, coat tails, etc.).
- Jiggle bones flagged `jiggle` (chest, belly, glutes, thighs, upper arms, cheeks); see Secondary motion.
- Body shape changes **joint positions** (skeleton fitter), never topology or rest orientations. Animations therefore retarget for free.

### Physics proxy (`physics_schema.json`, generated per character)

- 15–20 rigid bodies: pelvis, spine ×3, neck, head, upper arms, forearms, hands, thighs, calves, feet. Each is a capsule or convex hull fitted to the character's mesh.
- Mass from mesh volume × tissue density, scaled by muscle/fat. Inertia tensors computed from the shapes.
- Swing-twist joints with human range-of-motion limits, plus motors (max torque scales with `muscle`) for **active ragdoll**.
- Collision filtering (adjacent bodies ignore each other). Verlet chains for secondary motion.

---

## 5. Milestones

Every milestone has **Tasks** and **Done when**. A milestone counts as done only when every "done when" item passes and STATUS.md is updated. Milestones may overlap where their dependencies allow (the one-at-a-time rule was removed 2026-11-29); each still needs the user to ask for it to start. Within a milestone, write tests first where it's practical.

**Visual verification method (used throughout):** every app supports
`--frames N --screenshot out.png --camera <preset> --dna <file>`. It renders N frames, writes a PNG and exits. Claude Code reads the PNG with the Read tool to inspect it. Golden-image tests compare against `tests/golden/*.png` with a perceptual tolerance.

### M0: Toolchain and skeleton project
- **Tasks:** `git init`, `.gitignore`, CMake presets (`debug`, `release`, `relwithdebinfo`), vcpkg manifest with the §1 libraries, empty `engine/core` lib, doctest runner, `apps/sandbox` opening an SDL3 window, Tracy hooked up, `STATUS.md`.
- **Done when:** `cmake --preset debug && cmake --build --preset debug && ctest --preset debug` succeeds from a clean clone. The sandbox opens and closes a window with `--frames 10`.

### M1: Core and math
- **Tasks:** asserts/logging, allocators (linear/frame arena, pool, TLSF-or-simple general), `Handle<T>`, small containers (`Array`, `HashMap`, `SmallVector`), string IDs (FNV/xxhash), file I/O (sync + async), SIMD math (vec2/3/4, quat, mat3/4, transform, AABB, ray, plane, frustum), the job system (work-stealing, counters, `parallel_for`).
- **Done when:** more than 150 unit tests pass, including quaternion slerp and decomposition accuracy, matrix inverse error < 1e-5, and a job system stress test (1M jobs, no lost or duplicate jobs, TSAN-like checks under clang where available).

### M2: Vulkan RHI and the first triangle → mesh
- **Tasks:** instance/device with validation layers in debug, swapchain + resize, VMA buffers/textures, staging uploads, bindless descriptor heap, pipeline cache, sync2 barriers, a DXC shader build step in CMake, a minimal frame graph (passes, resources, automatic barriers), a debug camera, rendering a glTF mesh with basic PBR.
- **Done when:** the sandbox renders a lit glTF model to a screenshot that matches a golden image. **Zero validation errors** over 300 frames, including a resize. RenderDoc capture works.

### M3: Assets, cooker and streaming
- **Tasks:** `AssetId`; cooked formats for mesh (with skin weights + morph target deltas, quantized), texture (KTX2/Basis), skeleton, and anim clip; a `tools/cooker` CLI with dependency tracking (only re-cooks changed sources); an async streaming manager with priorities; hot reload in debug.
- **Done when:** the cooker converts the MakeHuman base mesh + 50 targets. Cooking twice is a no-op the second time. The sandbox streams the cooked mesh without frame hitches above 2 ms. Hot-reloading a texture updates live.

### M4: ECS and scene
- **Tasks:** archetype ECS (entities, components, queries), transform hierarchy with dirty propagation, a system scheduler that runs independent systems as parallel jobs, a render snapshot (game → render decoupling), fixed-timestep loop + interpolation.
- **Done when:** 100k transformed entities update in < 2 ms (release). Determinism test: the same inputs give the same transforms over 1000 frames.

### M5: Animation and skinning
- **Tasks:** skeleton runtime, clip sampling, blending (lerp, additive, masks), GPU linear blend skinning + dual-quaternion option, GPU morph targets (compute, sparse deltas), two-bone IK and look-at, root motion, a retargeting check. Animation source: generate a T-pose + procedural idle/walk test clips. Mixamo-free (licence). Later, CC0 mocap (e.g. CMU-derived CC0 sets) if the user approves.
- **Life layer (no stiff characters):** a procedural additive layer on top of any animation, so a character is never perfectly still.
  - **Breathing:** chest, shoulders and belly rise and fall (additive bone rotations + a chest/belly morph). Rate and depth follow an exertion value (calm ≈ 12–16 breaths/min, after a sprint deeper and faster, easing back over ~30 s). Body shape scales the amplitude.
  - **Idle micro-motion:** slow weight shifts between feet (with foot IK so the feet stay planted), a slight sway, small head and shoulder drift, occasional finger fidgets. Smooth seeded noise, so it never loops visibly.
  - **Eyes:** blinks at natural random intervals (about every 2–10 s, plus a blink on big gaze shifts), small eye saccades, and gaze that settles on points of interest via look-at. Uses an eyelid morph channel now and the FACS blink shapes once M8 adds them.
  - **Per character:** each character gets its own seed and slightly different rates, so a crowd never moves in sync. Deterministic for the same seed.
  - **Cheap and LOD'd:** no allocations, about 0.02 ms CPU per close character; mid-distance keeps breathing and weight shift only; far away it's off.
- **Done when:** the base human renders skinned and animated with 50 active morphs on GPU at < 0.5 ms. Golden screenshots for the T-pose and mid-walk. A 60 s idle capture shows breathing, weight shifts and blinks with no visible loop, no foot sliding (planted foot moves < 1 cm), and no pops. Two characters with different seeds are out of sync. The life layer for 200 characters with LOD costs ≤ 0.5 ms CPU total.

### M6: Physics engine, part 1 (rigid bodies)
- **Tasks:** shapes (sphere, capsule, box, convex hull, triangle mesh static), broadphase (dynamic AABB tree), narrowphase (GJK/EPA + SAT specializations, contact manifolds), sequential-impulse / soft-step solver with warm starting, islands + sleeping, CCD for fast bodies, raycasts/sweeps/overlaps, collision layers, a debug draw.
- **Done when:** scenario tests pass headless. A 20-box stack stays stable for 10 s. A capsule doesn't tunnel through a 1 cm wall at 50 m/s. Energy doesn't explode over 60 s. Same inputs give bit-identical results on the same build. 1000 bodies step in < 4 ms.

### M7: Physics engine, part 2 (joints, ragdoll, active ragdoll)
- **Tasks:** constraints (ball, hinge, swing-twist with cone + twist limits, fixed), joint motors (velocity + position/PD), ragdoll from a physics proxy, pose matching (motors chase the animation pose), partial ragdoll (per-bone blend weight), hit-reaction impulses, get-up blend back to animation, Verlet chains with collision for hair and cloth tails.
- **Done when:** a ragdoll dropped from 2 m settles without jitter or limb explosions. An active ragdoll holds a standing animation pose under 200 N of push and recovers. A golden screenshot sequence of a fall. Tests run on the **extreme body presets** (tallest/shortest/heaviest/slimmest) without instability.

### M7c: Procedural reactions (every hit, push and fall is unique)
Reactions are **generated by physics and controllers at run time, not played from canned clips**. Animation sets the intent (stand, walk, run); the active ragdoll and a behaviour layer decide how the body responds to whatever hits it.
- **Tasks:**
  - **Impact model:** each interaction (bullet, punch, shove, vehicle bump, fall, taser) is an impulse with a contact point, direction, magnitude and duration applied to the exact body segment hit. The response depends on where and how hard: a shoulder hit spins the torso, a shin kick buckles a knee, a push from behind pitches forward.
  - **Balance controller:** tracks centre of mass against the feet's support area. Small disturbances are absorbed by hip/ankle strategy; medium ones trigger **procedural recovery steps** (foot placement chosen from the predicted fall direction); large ones fail balance and hand over to falling.
  - **Behaviour layer (reflexes):** brace with the arms when falling, protect the head, grab at a nearby wall or rail, stagger, crumple when downed (taser, knockout), roll on hard landings, then **get up** from whatever pose the body ended in (pose-matched get-up, picks front/back/side).
  - **Per-character physicality:** muscle strength, stiffness, reaction time, balance skill and mass come from the DNA (body sliders, muscle/fat, age) and state (fatigue, injury, drunk later). A heavy strong character shrugs off a shove a slim one stumbles from.
  - **Variation without randomness bugs:** a small seeded jitter per reaction (reaction delay, motor gains, step choice) on top of the real physics, so even identical hits differ. Seeded and deterministic: the same inputs and seed reproduce the same motion (replays, debugging, network tests).
  - **Blending:** per-bone blend weights between animation and physics (partial ragdoll: a hit arm swings while legs keep walking), and smooth return to animation.
  - **Network rule (Phase 2+):** gameplay outcomes (fell or not, downed state, final position) are **server-authoritative**; the detailed body motion is simulated locally for visuals. Nothing gameplay-relevant depends on a client's ragdoll.
  - **LOD:** full active ragdoll + behaviours for characters near the camera (cap configurable, default 8 simultaneous); mid distance uses passive ragdoll with simple motors; far uses a cheap kinematic fall. Ragdolls time out to animation (master plan §3.3).
  - Tracy zones per stage; a perf scenario with 8 simultaneous reacting characters and a crowd shove test.
- **Done when:**
  - **Uniqueness:** 200 hits at random points/strengths on the same character produce distinct motions: no two have a joint-trajectory distance below a set threshold over the first 1.5 s.
  - **Reproducible:** replaying any one of them with the same seed and inputs gives bit-identical bone transforms (same build).
  - **Plausible responses:** a light shove is absorbed in place; a medium shove produces 1–3 recovery steps without falling; a heavy shove causes a fall with an arm brace; a hit to the leg drops to a knee. Golden frame sequences for each.
  - **Body type matters:** the same push makes the slimmest extreme preset step further than the heaviest; tested across all extreme presets with no instability.
  - **Get-up:** from 20 random fallen poses the character gets up and returns to idle animation with no popping (max per-frame joint jump below a threshold).
  - **Budget:** 8 simultaneous full reactions ≤ 1.0 ms CPU total (release), on top of the existing physics budget.

### M7b: Secondary motion (jiggle) — part of M7, see §4 Secondary motion
- **Tasks:** the `kiln::physics` jiggle solver (batched spring-dampers on jiggle bones, SIMD, fixed step), per-character parameters from DNA, garment support damping hooks, distance LOD, a debug view in the sandbox (bone offsets drawn as lines).
- **Done when:** a walk, a run and a 1 m drop on each extreme body preset show visible but stable jiggle (no oscillation growing over 60 s, no offset beyond each bone's limit). The heaviest preset moves noticeably more than the slimmest. 200 characters with jiggle LOD cost ≤ 0.3 ms CPU total. Same inputs give bit-identical bone offsets. Golden frame sequence of a run cycle.

### Creator-first order (user decision, 2026-11-29)
The creator comes first. Each of M8–M11 is split into a **model** part (what the creator needs to show and edit a character) and a **physics** part (what the game engine needs to simulate one). The model parts run now, in order M8a → M9 → M10 → M11. The physics parts move to one later **engine physics pass**, done before M13 and Phase 2, on the same code.

| Milestone | Now (creator, model) | Later (engine physics pass) |
|---|---|---|
| M8 | **M8a**: DNA, catalogues, shape solver, body builder, rig landmarks, skeleton fitter, skin weights + correctives (rig builder), photoreal upgrade (subdivision, head UV tile, detail maps, FACS rig) | **M8b**: physics proxy builder done-when (every generated ragdoll passes the M7 drop test: needs rolling resistance in kiln::physics), `IPhysicsCharacter` use in gameplay |
| M9 | Skin + eyes rendering, all of it | — |
| M10 | Grooms, strand + card rendering, colour/greying, brows, lashes, stubble; hair poses and the hair-volume flag | GPU hair simulation (guides in compute, collision, wind, sim LOD) and its done-when items |
| M11 | Garments, body-shape transfer, layers, hide masks, compatibility rules, glasses, head coverings, piercings (anchors), prosthetics (mesh, cap, attach) | Verlet skirt/coat bones, swinging hoops and drop earrings, the prosthetic ragdoll check |

The creator preview animates through the existing anim system (M5: life layer, clips, IK). Nothing in it needs ragdoll physics.

**Order update (user decision, 2026-11-29):** the **photoreal upgrade** (cook-time subdivision, head UV tile, baked detail maps, FACS rig) moves to the **end**, after M11; M9 and M10 use the base MakeHuman mesh until then (wrinkle maps wait for the FACS rig). Order now: M8a (done except the upgrade) → M5 GPU skinning/morphs (needed to render the shaped body) → **M11 clothing first (user decision 2026-11-29)** → M9 → M10 → photoreal upgrade. Clothing is made procedurally in code by us (user decision 2026-11-29); the user's models in `temp models/` are a reference for some basic garments (shape and fit), and are used as a geometric base only once their licence and source are recorded. Every generated garment gets a `LICENSES.md` row.

### M8: Rig builder and character runtime
- **Tasks:** write `skeleton_spec.json`; `tools/rigbuilder` (map the MakeHuman skeleton to our spec, add twist bones and sockets, transfer and clean skin weights, generate pose-space correctives for shoulders, elbows, knees, hips and wrists); `CharacterDNA` (JSON + binary + share code + migrations); `body_sliders.json` (the ~40-slider body catalogue, see §4 Body sliders) plus a matching face catalogue; a **shape solver** (DNA → morph weights + skeleton offsets via the slider catalogues, heritage blend, constraint/clamp layer); a **skeleton fitter** (joint positions from landmark vertices); a **physics proxy builder** (fit capsules/hulls, compute mass and inertia, joint limits, motor strengths) that writes `physics.json`; an `IPhysicsCharacter` interface implemented by `kiln::physics`.
- **Done when:** a DNA round-trip (JSON → binary → JSON) is lossless within quantization. 1000 random DNAs build without NaNs or inverted triangles, and every generated ragdoll passes the M7 stability test. Every body slider, swept alone from −1 to +1 on both sexes, changes the mesh smoothly (no popping, no inverted triangles), and the extreme corners (all sliders at min / at max, after clamping) build cleanly. Height sliders change joint positions, not just mesh scale. Determinism: the same DNA gives an identical mesh hash and physics.json.

- **Photoreal human upgrade (added 2026-11-28, user request: "GTA 6-quality humans"; quality target only, nothing copied from any game):** the MakeHuman base (~14k vertices) is the topology and morph source, not the final detail level.
  - **Cook-time subdivision** of the body (Catmull-Clark or Loop, about 4× the vertices, ~55k) with **morph-target transfer** (targets are linear deltas, so they subdivide with the mesh) and UV/seam preservation; the LOD chain is built from the subdivided mesh (LOD0 player/close-up, lower LODs for crowds).
  - **Baked detail maps**: the cooker bakes high-frequency detail (pores, fine wrinkles, skin micro-structure) into normal + displacement/cavity maps per region, from procedural generators now and CC0/user-supplied scan textures later (same slots); optional GPU displacement on LOD0 in close-ups.
  - **FACS face rig** with at least the 52 ARKit-named expression shapes (MakeHuman expressions as the starting point), driving the M9 wrinkle maps.
  - **Done when:** the subdivided body passes every M8 slider sweep (smooth, no inverted triangles), morph results match the unsubdivided mesh within 0.5 mm at the original vertices, LOD0 with detail maps stays inside the "Player character LOD0" budget, and a side-by-side golden (base vs upgraded) shows the added detail.

### M9: Realistic rendering, part 1 (skin and eyes)
- **Tasks:** skin shader (dual-lobe specular, separable screen-space SSS, micro-normal detail, cavity, transmission for ears/nose); a **skin compositor** (melanin/hemoglobin albedo model + overlays: freckles, moles, scars, tattoos, makeup, ageing) on the GPU into cached render targets; expression- and age-driven wrinkle maps; eye shader (refractive cornea, iris parallax, wet specular, caruncle/tear line, eye occlusion); teeth/tongue; contact shadows; cascaded shadow maps; IBL from HDRIs; TAA; AgX tonemapping.
- **Done when:** golden close-up face screenshots under 3 lighting presets (studio, daylight, night street). The skin tone sweep (melanin 0→1) has no hue artifacts. Face close-up costs < 4 ms GPU at 1440p on the dev machine. The user reviews the screenshots and approves them (**ask the user** at this milestone).

### M10: Realistic rendering, part 2 (hair)
- **Tasks:** groom data format, the procedural groom generator (guides → strands), strand rendering (Marschner-style shading, per-strand alpha/coverage with deep-opacity or weighted OIT, shadowing), hair-card generation for LODs, melanin hair colour + greying, eyebrows, eyelashes, stubble as a texture layer, and **GPU hair simulation** (see §4 Secondary motion): guide-strand dynamics in compute, render strands interpolated from guides, collision with head/neck/shoulder capsules and the hair-volume flag from head coverings, wind and character motion, and simulation LOD.
- **Done when:** 5 hairstyles look correct in golden shots at 3 distances. Strand hair < 3 ms render, card hair < 0.5 ms. Player hair simulation ≤ 0.3 ms GPU. No sorting artifacts in a 360° turntable capture. Long hair swings and settles during a run → stop → head turn (golden frame sequence) with no strand through the head or shoulders, no jitter at rest, and stays stable at 30–144 fps frame rates.

### M11: Clothing
- **Tasks:** garment cooking (MakeHuman CC0 clothes), body-shape transfer to garments (proxy wrap + offset), layer slots (underwear/base/mid/outer/shoes/accessories), hide-under masks, compatibility rules, tint/material variants, optional Verlet-driven skirt/coat bones.
- **Accessories and prosthetics (part of M11):**
  - **Glasses:** attach to a `glasses` socket on the head (added to the rig contract). They fit per character from face landmarks (face width, nose bridge, ear positions), so the frame sits on the nose and the arms reach the ears for any face shape. Lenses use a simple transparent material (clear, tinted, sunglasses). Start with 3–4 procedurally modelled frame styles.
  - **Hijab and other head coverings:** a head-and-neck garment fitted to the head/neck shape with the same body-shape transfer as clothing. When worn, hair is hidden or compressed under it (hide-under mask + a hair-volume flag, so strands never poke through), and ear-mounted accessories are hidden. Give it several wrap styles and full tint/material variants, with optional Verlet bones for loose fabric at the drape. It must work with glasses (glasses arms go over or under the fabric correctly).
  - **Prosthetics:** a limb option, not a clothing item. Choose limb (arm/leg, left/right) and level (e.g. below-elbow, above-elbow, below-knee, above-knee), then a style (realistic skin-tone, mechanical, sports blade). The body mesh gets a clean residual-limb cap at that level via a hide mask plus a cap mesh. The prosthesis attaches to the matching skeleton bones, so animation, IK and ragdoll still work. The physics proxy uses the prosthesis's mass and shape for that segment. Clothing on that limb still fits (sleeves and trousers wrap the prosthesis).
  - **Piercings and earrings:** fixed piercing sites, each one a **surface anchor** (a triangle + barycentric coordinates on the base mesh, plus a local frame). They follow face morphs, expressions and skinning exactly, so a nose ring stays on the nostril however the nose is shaped or the face moves. Sites: ear (lobe, upper lobe, helix, tragus, industrial bar), nose (nostril L/R, septum, bridge), eyebrow, lip (L/R/centre, labret), tongue, and navel/belly. Several items per ear are allowed. Items: studs, hoops, rings, bars, small drop earrings in gold/silver/black/gem variants. Hoops and drop earrings swing on a short Verlet chain. Small piercings need no LOD past LOD1 and are dropped at LOD3+. Head coverings and helmets hide the ear sites by compatibility rule.
  - **Compatibility rules:** data-driven (e.g. a hijab hides earrings, a helmet removes glasses or swaps them for a compatible variant). Shown to the player as items greyed out with a reason, never silently dropped.
  - **Assets:** use MakeHuman CC0 eyewear/headwear where it exists. Otherwise Claude Code models simple versions procedurally (glasses frames, wrap shapes, prosthetic segments). Higher-quality models are a user-supplied asset later, in the same slots. Record every source in `data/source/LICENSES.md`.
- **Done when:** 15 garments fit all extreme body presets without visible skin poke-through. This is checked by an automated depth-test pass that counts body pixels in front of garment pixels (threshold ≈ 0), plus golden shots. Also: glasses sit on the nose with no gap or clipping on all extreme face presets; a hijab shows no hair or skin poke-through with every hairstyle from M10; every piercing site stays within 0.5 mm of the skin surface (no floating or sinking) across all extreme face presets and the FACS expression set; every prosthetic option (each limb × level) builds, animates through the walk clip, and passes the M7 ragdoll stability test; golden shots of each.

### M11b: Character dev tool (character library, roles, export)
Built **before the creator app (M12)** so the game's own characters can be authored, given roles and exported as soon as characters and clothing exist. A developer-only tool (Dear ImGui panels in the sandbox/creator dev build, `--dev`, compiled out of shipping like the slider panel); M12 later reuses its library, roles and export behind the player-facing UI.
- **Character library**: save, duplicate, rename and delete characters as named entries in `data/characters/<id>.dna.json` (text DNA, diff-friendly, tracked in git). Each has a `meta` block: display name, stable id, **kind** (`player_preset` = a set playable character / starting look, `npc` = a named or template NPC) and **roles**.
- **Roles** are data, not code: `data/defs/roles.json` lists them (e.g. cop, patrol, detective, robber, getaway_driver, shopkeeper, bank_teller, guard, civilian, plus free tags). Each role can carry defaults the game reads later: team, allowed outfits/props, spawn tags, AI behaviour profile, voice set. Roles can be added from the dev UI. The NPC generator (M13) can be told to produce "a cop" or "a shopkeeper" and starts from that role's characters/templates.
- **Templates vs fixed characters**: a fixed character is spawned exactly as authored; a template lets the NPC generator vary chosen parts (e.g. same uniform and role, randomised face/body within limits) so crowds of the same role don't look cloned.
- **Export** ("export as different model types with the rig"):
  - **glTF 2.0 (`.glb` or `.gltf` + `.bin` + textures)**: mesh, full skeleton (`skeleton_spec.json` hierarchy and names), skin weights, inverse bind matrices, and optionally the morph targets (FACS + body) and the current clothes/hair/accessories as separate meshes. Opens in Blender, Unreal, Unity and Godot. Written with cgltf's writer (already in vcpkg, MIT).
  - Export options: **posed or bind pose**, **morphs live** (keep blendshapes) **or baked** (shape applied, smaller), **LOD level** (0-4), **textures** (composited skin/eyes/hair maps as PNG, or KTX2), **with or without clothing**, **include animations** (selected clips as glTF animations).
  - **Engine formats**: cooked `.kmesh` + `.kskel` (+ baked atlas, see M13 character baking) for using the character directly as a prop/NPC asset without the runtime builder.
  - Batch export: export every character with a given role/tag in one go.
  - Not planned: FBX export (needs the Autodesk FBX SDK; its licence isn't permissive and it isn't on the library list). glTF covers the same tools.
- **Done when:** a scripted dev-mode test creates a character, assigns kind and roles, saves it, reloads it identically, and exports it as `.glb` (morphs live and baked, two LODs). The exported files pass the Khronos glTF validator (no errors) and re-import through our own cooker with the same joint count, hierarchy, vertex count and weights (within quantisation); a Blender import is checked by the user once (screenshot). Batch export by role produces one file per matching character.

### M12: Creator app and UX
- **Tasks:** a custom game-style UI layer (not ImGui) with full controller + keyboard/mouse support; uses the M11b character library, roles and export (dev mode) underneath; flow: Heritage → Face → Appearance (skin, hair, eyes, ageing, overlays) → Body (including prosthetics) → Apparel (clothes, head coverings, glasses, piercings and earrings, other accessories) → Name & Save; **player-facing shaping is direct manipulation, not sliders** (UX reference: inZOI's creator, see below): hover highlights a region on the face or body (chest, hips, shoulders, thighs, nose, jaw…); click and drag on the character to push/pull it; with a controller, pick a region and push the stick. Each region also offers a small set of visual **shape presets** (thumbnails) to start from. The drag and presets write the region's sliders from the catalogue, so the DNA is always the slider values. A symmetry toggle covers paired regions, with a reset per region. **The raw sliders are developer-only:** a Dear ImGui panel (dev builds / `--dev` flag, compiled out of shipping builds) lists every face and body slider grouped by region (Overall, Upper body, Arms, Lower body, Face) with numeric values, reset per slider/group, and copy/paste of DNA JSON, for tuning the catalogue and debugging; randomize with locks (sampling realistic distributions); undo/redo; A/B compare; camera presets with smooth transitions; lighting presets; preview animations and FACS expressions; save slots + share codes; a photo mode.
- **UX reference: inZOI's character creator.** Take the *interaction ideas* only: shaping by dragging directly on the character, region presets, a clean screen with few controls showing at once, and realism kept over cartoon exaggeration. Copy none of its layout, art, icons, names or text. Our UI is original and fits the Getaway visual style.
- **Done when:** a scripted UI test (`--script tests/creator_flow.txt`) runs through the whole flow, including scripted body drags and slider changes, and saves a DNA that reloads identically. Dragging a body region and setting the same sliders by hand give the same DNA. Drags and dev-panel slider edits update the preview within one frame. No slider UI appears in a shipping build. 60 fps at 1440p on the dev machine with strand hair on. Screenshots of each screen go to the user for feedback.

### M13: Game-readiness
- **Tasks:** LOD chain (4–5 levels, baked morphs at LOD2+), **character baking** (merged mesh + atlased textures for NPCs), a procedural NPC generator (seeded DNA within population distributions, and from the M11b role templates: "spawn 10 cops"), per-character GPU memory budget reporting, DNA networking helpers (serialize/validate/sanitize), and a public `CharacterAPI` header the future game will use.
- **Done when:** 200 unique NPCs on screen in the sandbox at 60 fps (release), the player at LOD0 within budget, and API docs in `docs/character_api.md`.

### M14+: Later (not now)
Open-world streaming, a vehicle physics module, AI, audio, networking, an expanded animation system (motion matching). Each becomes a new plan written when it's needed.

---

## 6. Performance budgets (dev machine, 1440p, release)

| Item | Budget |
|---|---|
| Frame (creator) | 16.6 ms |
| Player character LOD0 incl. skin + SSS | ≤ 4 ms GPU |
| Strand hair | ≤ 3 ms GPU |
| Physics, 1 active ragdoll + chains | ≤ 0.5 ms CPU |
| Procedural reactions, 8 simultaneous characters (balance + behaviours) | ≤ 1.0 ms CPU total |
| Hair simulation, player (GPU guides) | ≤ 0.3 ms GPU |
| Jiggle, 200 characters with LOD | ≤ 0.3 ms CPU total |
| Life layer (breathing, idle, blinks), 200 characters with LOD | ≤ 0.5 ms CPU total |
| DNA → full character rebuild | ≤ 50 ms (async, off main thread) |
| Validation errors | 0, always |

---

## 7. Risks

| Risk | Mitigation |
|---|---|
| Realism ceiling from CC0 assets | Pipeline accepts licensed scans later with no code changes; skin and eye shading quality comes first |
| Scope blow-up | Milestones are strict; anything extra goes to M14+ |
| Physics instability on extreme bodies | Extreme-preset matrix in every physics test |
| Procedural reactions look floaty or robotic | Tune against golden sequences and user review; keep animation as intent so physics only adds the response; per-character gains from DNA |
| Ragdoll motion differs between clients | Gameplay outcomes are server-authoritative; ragdoll detail is visual only |
| Agent can't "see" quality | Screenshot/golden tests + user review gates at M9, M10, M12 |
| Vulkan sync bugs | Frame graph owns barriers; validation + sync validation always on in debug |
| Licence contamination | Only §1 libraries; every asset listed in `data/source/LICENSES.md` |
