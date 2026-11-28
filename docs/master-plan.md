# Master Plan: "Getaway" (working title) on the Kiln Engine

**Audience:** Claude Code (builder) and the project owner.
This is the **top-level plan**. It defines the game, the overall architecture, the optimisation strategy and the order of the sub-plans. Each phase has its own detailed sub-plan in `docs/plans/`. Sub-plans must stay consistent with this file. If they conflict, this file wins.

| Sub-plan | File | Status |
|---|---|---|
| 01: Engine foundations + character creator | `docs/plans/01-engine-and-character-creator.md` | Written |
| 02: Networking + dedicated server | `docs/plans/02-networking.md` | To write before Phase 2 |
| 03: City, world streaming, next-gen rendering (RT, meshlets, atmosphere, weather) | `docs/plans/03-world.md` | To write before Phase 3 |
| 04: Vehicles | `docs/plans/04-vehicles.md` | To write before Phase 4 |
| 05: Cops vs robbers gameplay | `docs/plans/05-gameplay.md` | To write before Phase 5 |
| 06: Economy, progression, customisation | `docs/plans/06-progression.md` | To write before Phase 6 |
| 07: Launch readiness (perf, anti-cheat, ops) | `docs/plans/07-launch.md` | To write before Phase 7 |

---

## 1. The game

**Pitch:** an online open-world **cops vs robbers** sandbox. Robbers break out of prison, rob stores, banks and moving targets, and escape in stolen or owned vehicles. Cops patrol, chase, taser, cuff and arrest them. It aims for the instant fun and persistent progression of the cops-and-robbers genre, combined with **GTA-style mechanics** (grounded driving, realistic characters, on-foot shooting and melee, wanted escalation, physical ragdolls) in a realistic-looking city.

All names, locations, characters and art are **original**. The genre is the inspiration; no specific game is copied.

### Pillars
1. **Every chase is a story.** Vehicle physics, ragdolls and the city layout make each pursuit different.
2. **Drop in, have fun in 30 seconds.** Spawn, pick a team, and be in the action fast.
3. **Next-gen open-world visuals, readable play.** The visual bar is the newest generation of open-world crime games (GTA 6-class): ray-traced lighting, dense living streets, wet neon nights, realistic humans and cars. Team colours, silhouettes and UI still stay clear at a glance.
4. **Progress you can see.** Money buys cars, outfits, properties and gear that other players notice.
5. **Fair and smooth online.** A server-authoritative design that runs well on mid-range PCs.

### Teams and core loop
- **Prisoners/Robbers:** start in prison → escape (tools, routes, timing) → become a Robber → do robberies (small stores → banks/jewellery/cargo train/armoured truck/airfield heists) → carry the loot to a safehouse to cash it in → buy upgrades. Being arrested sends you back to prison with a bounty-based sentence.
- **Cops:** spawn at stations, patrol, see robbers with bounties, chase, taser/spike-strip/PIT, arrest for a reward based on the bounty. Unarrested criminals' bounties grow.
- **Heat/wanted system:** each crime adds bounty and visibility (map pings get more frequent at higher heat). The bounty decays only while you lie low.
- **Session:** 24–48 players per server (target 32), a persistent economy across servers.

### Main systems
| System | Notes |
|---|---|
| Character | Realistic creator (sub-plan 01). DNA synced once per player |
| On-foot | Third-person controller, sprint/vault/climb, cover-lite, melee, taser, firearms (non-lethal-leaning: knockdown → downed state → arrest/respawn) |
| Vehicles | Cars, bikes, police cruisers, helicopters (later), boats (later). Grounded GTA-style handling, damage, sirens, spikes |
| Robberies | Data-driven heist definitions: entry → objectives → loot → escape. Timers, alarms, cop notifications |
| Prison | Escape routes, guards (cops), keycards, tools |
| Arrest | Cuffing range, resist/escape minigame, transport to jail optional |
| Economy | Server-validated wallet, purchases, payouts. No client-trusted values |
| Progression | XP, ranks per team, unlockable vehicles, gear, outfits, garages/properties |
| Customisation | Outfits, vehicle paint/wheels/mods, emotes |
| Social | Parties/squads, text/voice chat (voice later), reporting |
| World | One original mid-size city (about 2–4 km²): downtown, suburbs, industrial, port, countryside, prison, airfield |
| AI (light) | Ambient pedestrians and traffic for life. Cheap, simplified at distance |

---

## 2. Engine architecture (Kiln)

Kiln is a custom C++20/Vulkan engine in the spirit of RAGE. The full technology choices are in sub-plan 01 §1. That table is authoritative for libraries.

```
            ┌────────────── apps/client ──────────────┐     ┌──── apps/server (headless) ────┐
            │ Render · Audio · UI · Input · Prediction │     │ Authoritative sim · Persistence │
            └──────────────┬──────────────────────────┘     └──────────────┬─────────────────┘
                           │      shared engine modules (both use)         │
   core · math · jobs · asset · scene(ECS) · anim · physics · vehicle · character · net · gameplay
```

- **One codebase, two builds:** `client` (everything) and `server` (headless: no rhi/render/audio/UI; same physics, gameplay and character code). The server must run with no GPU.
- **Gameplay is data-driven:** robberies, vehicles, weapons, items and prices are defined in data (`data/defs/*.json`, cooked to binary) so tuning doesn't need code changes.
- **Determinism where it matters:** character building, and physics within a single build, so prediction and replays work.

### Repository layout (canonical)

```
Life/                   # C:\Games\Life
├─ CLAUDE.md  README.md  STATUS.md
├─ docs/master-plan.md  # this file
├─ docs/plans/          # sub-plans 01–07
├─ engine/  core math platform rhi render asset scene anim physics vehicle character net audio ui
├─ gameplay/            # game rules: teams, heat, robberies, arrest, economy (shared client/server)
├─ apps/  sandbox  creator  client  server
├─ tools/  cooker  rigbuilder  worldbuilder  perfreport
├─ shaders/  data/{source,specs,defs,cooked}  tests/
```

---

## 3. Optimisation strategy (applies to every phase)

Performance is a **feature with tests**, not a final pass. Every system ships with a budget, and CI fails when the budget is broken.

### 3.1 Target hardware and frame rate

| Tier | Example hardware | Target |
|---|---|---|
| **Minimum** | 6-core/12-thread CPU (Ryzen 5 3600 / i5-10400), **8 GB VRAM** GPU (RTX 2060 Super / RTX 3050 8 GB / RX 6600), **8 GB RAM**, NVMe SSD | 1080p output (upscaled from ~720p), Low, no ray tracing, **60 fps** |
| **Recommended** | 8-core CPU (Ryzen 7 5800X / i7-12700), RTX 3070 / RX 6800, **16 GB RAM**, NVMe SSD | 1440p High, ray-traced GI + reflections, 60 fps |
| **High** | 8+ cores, RTX 4080 / RX 7900 XTX or better, 32 GB RAM | 4K Ultra (upscaled), full ray tracing, 60+ fps |
| **Server** | 4 vCPU, 8 GB, no GPU | 32 players at a **30 Hz tick** using < 50% CPU |

### 3.2 Frame budget at 60 fps (minimum spec, 16.6 ms, ~720p internal → 1080p output)

| CPU (main + workers, critical path) | ms | GPU | ms |
|---|---|---|---|
| Input + net receive/prediction | 1.0 | Visibility + meshlet/cluster culling | 1.5 |
| Gameplay + scripts | 1.5 | Opaque geometry (city, meshlets) | 3.5 |
| Physics (fixed 60 Hz, local area) | 2.5 | Characters (players + peds) | 2.0 |
| Vehicles | 1.0 | Vehicles | 1.0 |
| Animation + skinning prep | 1.5 | Shadows (cached cascades) | 1.5 |
| AI peds/traffic | 1.0 | GI + reflections (probes / SSR) | 2.0 |
| Streaming + misc | 1.0 | Lighting, SSS, volumetrics, weather | 2.0 |
| Render submission (GPU-driven, small) | 1.5 | Upscale + post + UI | 1.5 |
| **Headroom** | 5.6 | Headroom | 1.6 |

Recommended spec (1440p High, RT on) has its own budget table, written in sub-plan 03. The RT passes (GI, reflections, shadows) get about 5 ms combined there.

### 3.3 CPU rules
- **Data-oriented ECS:** components in contiguous arrays, systems iterate linearly. No per-entity virtual calls on hot paths.
- **Everything parallel through the job system.** The main thread only orchestrates. Update(N) overlaps Render(N-1).
- **No allocations per frame** on hot paths: frame arenas and pools only. A debug-build counter asserts zero general allocations per frame after warm-up.
- **Simulation LOD:** full sim near the player, simplified mid-range (kinematic peds, simplified vehicle physics), dormant or "virtual" far away (path-following without physics).
- **Physics:** islands + sleeping, broadphase AABB tree, ragdolls time-out back to animation, simple shapes for far objects, CCD only on fast bodies.
- **Animation:** update rate by distance (60/30/15 Hz), skeleton LOD (drop fingers/face bones at distance), GPU skinning.

### 3.4 GPU rules
- **GPU-driven rendering:** compute-shader frustum + occlusion culling (Hi-Z), indirect draws, bindless resources. Few CPU draw calls, independent of scene complexity.
- **LOD everywhere:** mesh LOD chains, **HLOD** for city blocks (merged proxy meshes at distance), impostors for trees and far props, character LODs + baked NPCs, hair strands → cards → texture.
- **Shadows:** cascaded shadow maps with cached static cascades (re-render only dynamic objects). Contact shadows for close detail.
- **Scalability presets** (Low/Medium/High/Ultra) control the render scale, upscaler, ray-tracing tier, shadow resolution, SSS quality, hair mode, view distance and ped/traffic density.
- **Upscaling is required, not optional:** our own temporal upscaler (TAA-U) as the baseline, plus AMD FSR 3 (MIT licence) and NVIDIA DLSS (via its SDK licence, which the user must accept). Optional frame generation on High.
- **Shaders:** a pipeline cache + pre-warmed pipelines at load time, so there's **no shader-compile stutter** mid-game.

### 3.4b Visual target (GTA 6-class) and how we get there
Graphics at this level come from two things: **renderer technology** (Claude Code can build this) and **art content** (thousands of hand-made, high-quality assets). Kiln will have the technology. The final look also depends on the quality of the city, car and character assets that go into it, so budget for licensed or commissioned art (see the asset strategy in sub-plan 01 §3).

| Feature | High / Ultra (RT) | Minimum (no RT fallback) |
|---|---|---|
| Global illumination | Hardware ray-traced GI (probe-based DDGI + ReSTIR-style sampling) via Vulkan ray query | Baked + dynamic irradiance probes, SSGI |
| Reflections | Ray-traced reflections (wet roads, glass, car paint) | Screen-space reflections + reflection probes |
| Shadows | RT sun/contact shadows + cascades | Cached cascaded shadow maps + contact shadows |
| Geometry density | GPU-driven **meshlets / mesh shaders** with cluster culling and LOD (Nanite-style virtualised geometry), so city detail isn't limited by draw calls | Same pipeline, lower cluster-LOD bias |
| Many lights (neon nights, headlights, street lamps) | Clustered lighting + ReSTIR direct-light sampling for thousands of lights | Clustered lighting, limited shadowed lights |
| Sky and atmosphere | Physically based atmosphere, volumetric clouds, volumetric fog and god rays | Lower-res volumetrics |
| Weather | Rain with wet-surface shading (puddles, ripples, darkened albedo, streaks), wind on foliage and cloth | Same, cheaper particles |
| Materials | Layered PBR: car paint (clearcoat + flakes), skin SSS, eyes, hair strands, cloth sheen, glass | Same shaders, lower quality levels |
| Foliage | Dense instanced vegetation with wind, impostors at distance | Reduced density |
| Camera / post | Physically based exposure, motion blur, bokeh DOF, film grain, lens effects, **HDR10 output** | Same, cheaper DOF |
| Characters | Strand hair, full SSS, wrinkle maps (sub-plan 01) | Hair cards, cheaper SSS |
| Crowds and traffic | Hundreds of unique peds (baked DNA LODs) and dense traffic | Lower density |

**Requirements this adds to the graphics API:** Vulkan 1.3 plus `VK_KHR_ray_query` / `VK_KHR_acceleration_structure` (RT tiers), `VK_EXT_mesh_shader` (geometry), and a fallback path for GPUs without them. Both paths share the same materials and content.

### 3.5 Memory and streaming
- The world is split into a **grid of cells** (e.g. 128 m). Cells stream in and out asynchronously by distance + travel direction (fast vehicles look further ahead).
- **Texture streaming** by screen-space mip requirement. **Mesh streaming** by LOD.
- **Budgets (minimum spec):** RAM ≤ 6 GB for the game (8 GB system minus about 2 GB for the OS; streaming must work within this, so the CPU never keeps copies of GPU-resident data), ≤ 12 GB on recommended (16 GB system), VRAM ≤ 7 GB (fits an 8 GB card with room for the OS/compositor), install size ≤ 120 GB. Each module reports its usage to a memory dashboard.
- **Streaming throughput:** the city must keep up with a car at 200 km/h on an NVMe SSD (about 300–500 MB/s sustained). DirectStorage-style batched async I/O plus GPU decompression (GDeflate).
- Cooked assets are GPU-ready, so they load with no CPU-side conversion. Compression uses GDeflate/zstd.

### 3.6 Network
- **Server-authoritative** with client-side prediction for your own character and vehicle, plus interpolation for others. Lag compensation for taser and weapon hits.
- **Relevancy / interest management:** only replicate entities near you or important to you (high-bounty robbers for cops).
- **Bandwidth budget:** ≤ 64 kbps down per client typical, ≤ 128 kbps peak. ≤ 16 kbps up.
- Delta compression against the last acknowledged state, quantised transforms (position at 1 cm in cell-relative coordinates, smallest-three quaternions), bit-packing.
- Character DNA is sent once (~1 KB) and cached by hash.

### 3.7 Loading
- Cold start to menu ≤ 15 s, join server to playable ≤ 20 s on an SSD at minimum spec.

### 3.8 Measuring (mandatory)
- **Tracy** zones on every system, plus a GPU timestamp per render pass.
- **Perf scenarios** in `tests/perf/`: scripted benchmarks (creator close-up, downtown flythrough, 10-car chase, 32 bot players on a local server). `tools/perfreport` outputs JSON.
- **CI perf gate:** a scenario that regresses more than 10% against its baseline, or breaks its budget, fails the build.
- In-game debug overlay: fps, frame time graph, CPU/GPU split, memory, network kbps, entity counts.

---

## 4. Phased roadmap

Each phase starts by writing (or reviewing) its sub-plan. Claude Code implements it milestone by milestone, with the rules in `CLAUDE.md`.

| Phase | Content | Sub-plan | Playable result |
|---|---|---|---|
| **1. Foundations + Character** | Engine core, Vulkan renderer, assets, ECS, animation, **own physics + ragdoll**, rig, realistic character creator | 01 (M0–M13) | Standalone creator; characters ragdoll in the sandbox |
| **2. Online core** | UDP transport (reliable/unreliable channels, encryption), snapshot replication, prediction/reconciliation, dedicated server, bots for testing | 02 | Up to 32 players walk around together in a test level |
| **3. The city + next-gen rendering** | Worldbuilder tool, cell streaming, HLOD, meshlet/mesh-shader geometry, ray-traced GI/reflections/shadows + no-RT fallback, atmosphere + volumetric clouds, time of day, rain/wet surfaces, dense foliage, FSR/DLSS/TAA-U, HDR output | 03 | Explore the city at 60 fps on minimum spec and 1440p RT on recommended |
| **4. Vehicles** | Raycast/tire-model car physics, damage, vehicle entry/exit animations, police cars + sirens, traffic AI, net prediction for vehicles | 04 | Drive and crash with friends |
| **5. Cops vs robbers** | Teams, prison + escapes, robberies, heat/bounty, taser/cuffs/arrest, downed state, spike strips, map + UI | 05 | **First full game loop (alpha)** |
| **6. Progression** | Persistence service + DB, wallet, unlocks, garages, outfit/vehicle customisation, shops | 06 | Persistent progression |
| **7. Launch readiness** | Scalability presets, perf passes vs budgets, server-side anti-cheat validation, crash reporting, matchmaking/server browser, ops | 07 | Beta |

**Order rationale:** the character and physics come first because everything else uses them. Networking comes **before** gameplay, because adding multiplayer to single-player code later is the most common cause of rewrites.

---

## 5. Prerequisites on this machine

Checked on 2026-11-28:

| Tool | Status |
|---|---|
| Git | Installed |
| CMake | Installed |
| Visual Studio (v18, Community) | Installed. Make sure the **"Desktop development with C++"** workload is included |
| Ninja | Not on PATH (ships with the VS C++ workload; available in the VS Developer shell) |
| **Vulkan SDK** | **Missing.** Install from LunarG before M2 (includes DXC, validation layers) |
| **vcpkg** | **Missing.** Clone + bootstrap before M0 (or use the copy bundled with VS) |
| RenderDoc, Tracy viewer | Recommended (graphics/profiling debugging) |

---

## 6. Ground rules

- This file is the source of truth for **what** the game is and its **performance budgets**. Sub-plans define **how**.
- Scope changes are made here first, then in the sub-plans.
- Original IP only: no names, maps, logos, vehicles or characters copied from existing games or real brands.
- Online safety from Phase 2: reporting, chat filtering, and server validation of all economy actions.
