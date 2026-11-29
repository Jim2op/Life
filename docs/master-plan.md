# Master Plan: "Getaway" (working title) on the Kiln Engine

**Audience:** Claude Code (builder) and the project owner.
This is the **top-level plan**. It defines the game, the overall architecture, the optimisation strategy and the order of the sub-plans. Each phase has its own detailed sub-plan in `docs/plans/`. Sub-plans must stay consistent with this file. If they conflict, this file wins.

| Sub-plan | File | Status |
|---|---|---|
| 01: Engine foundations + character creator | `docs/plans/01-engine-and-character-creator.md` | Written |
| 01b: AI skin pipeline (supports Phase 1: face presets + skin detail library, feeds M8/M9/M12) | `docs/plans/01b-ai-skin-pipeline.md` | Approved 2026-11-29, not started |
| 02: Networking + dedicated server | `docs/plans/02-networking.md` | To write before Phase 2 |
| 03: City + surroundings, enterable interiors, world streaming, next-gen rendering (RT, meshlets, atmosphere, weather) | `docs/plans/03-world.md` | To write before Phase 3 |
| 04: Vehicles: land, water, air; parachutes and skydiving | `docs/plans/04-vehicles.md` | To write before Phase 4 |
| 05: Sandbox gameplay: activity framework, creative/build tools, jobs and stores, minigames, solo content, cops vs robbers | `docs/plans/05-gameplay.md` | To write before Phase 5 |
| 06: Economy, progression, homes, crews and crew heists, customisation | `docs/plans/06-progression.md` | To write before Phase 6 |
| 07: Launch readiness (perf, scalability down to 2019–2020 laptops, anti-cheat, ops) | `docs/plans/07-launch.md` | To write before Phase 7 |
| 08: Modding (data mods, sandboxed scripting, server mods) | `docs/plans/08-modding.md` | After launch |
| 09: Mobile (Android, iOS/iPadOS, touch controls, mobile renderer profile) | `docs/plans/09-mobile.md` | After launch; mobile-readiness rules (§3.0) apply from now |

**Cross-phase requirements:** `docs/living-world.md` (game feel, NPC reactions, reactive city; adopted 2026-11-29). Every phase sub-plan from 02 on must include its parts (its §9.2) and use its street tests as done-when checks. Its §10 lists budget and design conflicts with this file that the user still has to settle; until then this file's values stand.

---

## 1. The game

**Pitch (revised 2026-11-29 from the owner's brief):** an **online open-world sandbox with a fun, chaotic atmosphere**, where you can do whatever you want alongside about **20 other players**. Think of a mix of:
- **GTA Online**: a big open world, cars, planes, boats, jobs, money, things to own.
- **Garry's Mod**: a physics sandbox where you spawn, build, weld and break things, and players invent their own game modes.
- **Rec Room**: a friendly social space, hangouts, minigames and player-made rooms and games.
- Plus the feel of **Wobbly Life** (open-world jobs, houses, vehicles, physics silliness, solo or co-op), **Roblox** experiences (many games in one place, cops vs robbers among them), **Teardown** (physics destruction) and **Just Cause** (over-the-top stunts).

It is **not a crime game**. Cops vs robbers is one popular activity among many, next to jobs, building, racing, flying, skydiving, minigames, hanging out and solo content. On top of that sit:
- **character depth** at the level of life-sim creators (Sims, inZOI),
- **character looks** at the next-gen open-world bar (GTA 6-class realistic humans; a quality target only).

All names, locations, characters, vehicles and art are **original**. The games above describe the feel; nothing is copied from any of them.

### Pillars
1. **Do whatever you want.** Every building can be entered, every vehicle driven or flown, every job taken, every prop spawned, every system combined. Players make their own fun and their own games.
2. **Fun and chaotic.** Our own physics engine drives vehicles, ragdolls, props and destruction, so crashes, stunts, contraptions and pile-ups are funny and never the same twice. Ragdoll comedy is a feature.
3. **Better with friends, fine alone.** Shared servers, crews and group activities, plus **solo content** (jobs, challenges, collectibles, short missions) and private sessions for when you just want to play by yourself.
4. **Drop in, have fun in 30 seconds.** Spawn and be doing something fun right away; no long tutorials.
5. **Beautiful, and runs on what people own.** Next-gen looks on good PCs, scaling down to 2019–2020 laptops and, later, phones and tablets (§3.0), with the same world.
6. **Fair and safe online.** Server-authoritative design that validates everything; friendly social tools (reporting, blocking, private sessions, moderation).

### What you can do (the sandbox)
Activities are data-driven and anyone can join or leave them at any time. They're grouped by kind, not ranked; none is the "main" mode.
- **Hang out and socialise:** customise your character and home, meet people in social spots (plaza, beach, club, arcade), emotes, photo mode, text chat (voice later).
- **Build and mess around (Garry's Mod-style creative tools):** spawn props and vehicles in allowed areas, move/rotate/weld/hinge/thruster them with physics tools, build contraptions, ramps and bases, then save and share builds. Server rules decide where building is allowed and how much each player may spawn.
- **Jobs and life sim:** work a shift as a store clerk, delivery driver, mechanic, taxi driver, pilot, firefighter, paramedic or cop; earn money; buy and furnish a home.
- **Vehicles and stunts:** cars, bikes, trucks, boats, planes and helicopters; **parachutes and skydiving**; jumps, races and stunts, both player-made and built-in.
- **Minigames and events (Rec Room-style):** races, demolition derby, paintball or laser tag, hide and seek, parkour courses, skydive landing contests; scheduled server events and player-hosted rounds.
- **Cops vs robbers (one activity):** players can opt into being a cop or a robber. Stores, banks and moving targets can be robbed; cops respond, chase, taser, cuff and jail. **Crew heists** are multi-stage group jobs. Being arrested costs time, not your fun.
- **Solo content:** job careers, time trials and stunt challenges, collectibles and exploration, short solo missions and story vignettes, plus all of the above in a private session.
- **Player-made games (later, with modding):** players use the creative tools and data definitions to make their own modes, like Garry's Mod gamemodes or Rec Room rooms.
- **Living world:** NPCs work, shop, drive, react and get caught up in the chaos (`docs/living-world.md`).

### Session and world
- **Servers of about 20 players** (design range 16–24), a persistent character, home, garage and wallet shared across servers. **Private / solo sessions** use the same server code with one player (or invited friends).
- **One original city with its surroundings:** downtown, suburbs, industrial zone, port, beach and coast, countryside, mountains, sea, an airport + airfield, social hotspots (plaza, beach, club, arcade, stunt park), and a prison and police stations for the cops-and-robbers activity. Flying and skydiving need room, so the world is larger than a city block grid: **~8–16 km² of playable land plus surrounding sea** (confirmed by the owner 2026-11-29); the city itself stays dense, with countryside, mountains and coast making up the rest. Server and streaming budgets are set for this size.
- **Enterable buildings everywhere.** Every building can be entered. To make that achievable, interiors are built from **modular interior kits** (stores, homes, flats, offices, warehouses, clubs, banks) assembled by the worldbuilder tool, with hand-made hero interiors for landmarks, social spots and heist targets. Interiors stream as their own cells, so they cost nothing until you approach.

### Main systems
| System | Notes |
|---|---|
| Character | Realistic creator (sub-plan 01) with life-sim depth. DNA synced once per player. Dev mode authors the game's own characters: player presets and named/template NPCs with data-driven **roles** (cop, shopkeeper, ...), exported as glTF with the rig |
| Physical reactions | Mostly procedural: hits, pushes, tackles, falls and vehicle impacts come from active ragdoll + balance + reflex behaviours (sub-plan 01 M7c), so no two are the same. Outcomes server-authoritative, motion visual-only |
| On-foot | Third-person controller, sprint/vault/climb, swim, cover-lite, melee, taser, firearms (knockdown → downed state → arrest/respawn; how lethal is still open, `docs/living-world.md` §10 C2) |
| Vehicles | **Many**: cars, bikes, trucks, police cruisers, boats, **planes and helicopters**. Grounded handling on our own physics, damage, sirens, spikes. Parachutes and skydiving |
| Interiors | Every building enterable: modular interior kits + hero interiors, streamed per interior cell, doors/alarms/cameras/safes as gameplay objects |
| Jobs | Data-driven jobs (clerk, delivery, mechanic, taxi, pilot, firefighter, paramedic, cop ...): shifts, tasks, pay. Player clerks and NPC clerks use the same store logic |
| Creative / build tools | Garry's Mod-style: spawn props and vehicles, physics tools (move, weld, hinge, rope, thruster, wheel), save/share builds, per-server spawn limits and build zones. Built on our own physics engine; server validates every spawn |
| Activities and minigames | One data-driven activity framework for races, derbies, paintball, hide and seek, parkour, events, cops vs robbers and heists: join/leave any time, scoring, rewards |
| Solo content | Job careers, challenges (time trials, stunts, skydive landings), collectibles, short missions and story vignettes; private sessions |
| Robberies and heists | Part of the cops-vs-robbers activity. Data-driven definitions: entry → objectives → loot → escape; small robberies solo, multi-stage heists for crews. Timers, alarms, cop notifications |
| Prison | For the cops-vs-robbers activity: short sentences, escape routes, guards (cops), keycards, tools |
| Arrest | Cuffing range, resist/escape minigame, transport to jail optional |
| Economy | Server-validated wallet, purchases, wages, payouts. No client-trusted values |
| Progression | XP per activity, unlockable vehicles, aircraft, props, outfits, homes, garages/hangars |
| Customisation | Outfits, vehicle paint/wheels/mods, home interiors and furniture, emotes |
| Social | Crews (clans) with ranks, crew hangouts and shared activities, parties, friends, text chat, voice later, reporting, blocking, private sessions, moderation tools |
| World | The city and surroundings above, day/night, weather |
| AI (living world) | NPCs with perception, personality, emotions, memory, groups and routines that react to every player; witnesses feed police and heat. Server-authoritative decisions, visual layer on clients, tiered AI LOD (`docs/living-world.md`) |
| **Modding (later)** | Planned for after launch (Phase 8). Everything stays data-driven from now on so mods (and player-made games) can add vehicles, props, jobs, activities, interiors and items; a sandboxed scripting layer and server-side mods come with sub-plan 08. Mods never break the server-authoritative rule |

### Build philosophy
- **Our own engine and our own physics for everything** (characters, ragdolls, vehicles, aircraft, boats, destruction). No third-party physics engine.
- **From scratch by default.** A third-party library is used only where it is clearly the better choice (for example compression, image codecs, platform layers), it is permissively licensed, it works on every target platform, and the owner approves it (sub-plan 01 §1 is the list).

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
- **Gameplay is data-driven:** activities, jobs, props, vehicles, items, robberies and prices are defined in data (`data/defs/*.json`, cooked to binary) so tuning doesn't need code changes.
- **Determinism where it matters:** character building, and physics within a single build, so prediction and replays work.

### Repository layout (canonical)

```
Life/                   # C:\Games\Life
├─ CLAUDE.md  README.md  STATUS.md
├─ docs/master-plan.md  # this file
├─ docs/plans/          # sub-plans 01–07
├─ engine/  core math platform rhi render asset scene anim physics vehicle character net audio ui
├─ gameplay/            # game rules: activities, jobs, creative tools, cops vs robbers, economy (shared client/server)
├─ apps/  sandbox  creator  client  server
├─ tools/  cooker  rigbuilder  worldbuilder  perfreport
├─ shaders/  data/{source,specs,defs,cooked}  tests/
```

---

## 3. Optimisation strategy (applies to every phase)

Performance is a **feature with tests**, not a final pass. Every system ships with a budget, and CI fails when the budget is broken.

### 3.0 Target platforms
- **Windows 10/11 x64 and Linux x64 PCs are both first-class targets** for the game client, including **2019–2020 gaming laptops** (§3.1). Neither OS is a later port: every milestone must build and pass its tests on both.
- **Android and iOS/iPadOS phones and tablets are planned targets (Phase 9, after launch)** with a lighter graphics profile, the same world, rules and servers (crossplay proposed, owner to confirm). They are not built yet, but **mobile-readiness rules apply now** so nothing has to be rewritten later:
  - Keep every desktop-only GPU feature optional with a fallback (ray tracing, mesh shaders, already planned). The RHI's current Vulkan 1.3 requirements (dynamic rendering, synchronization2, descriptor indexing, buffer device address, scalar layout, 64-bit shader ints) are a **desktop profile**; sub-plan 09 adds a mobile profile (Vulkan 1.1 + extensions on Android) with fallbacks such as vertex buffers instead of device-address vertex pulling. New RHI code must not make that harder.
  - iOS has no native Vulkan: either MoltenVK (Apache 2.0, a new library, owner approval needed) or a Metal backend. Decided in sub-plan 09; until then shaders stay HLSL → SPIR-V, which both routes can consume.
  - Textures stay KTX2/Basis, which transcodes to BC7 on desktop and ASTC/ETC2 on mobile.
  - Platform code stays behind `engine/platform` (SDL3 already supports Android and iOS). Input is action-based so touch controls can be added.
  - Simulation code (physics, gameplay, character) is the same everywhere; only distances, densities and LODs scale.
- **Dedicated server:** Linux x64 (primary, for hosting) and Windows x64.
- Compilers: MSVC on Windows, GCC 13+ / Clang 17+ on Linux (Clang for Android/iOS later). Graphics: Vulkan (no D3D), so one renderer serves every desktop OS. Window/input/audio through SDL3 (X11 and Wayland on Linux).
- Platform-specific code lives in `engine/platform` (or behind `#if defined(_WIN32)` with a working Linux path next to it). File paths are UTF-8 everywhere.
- **Dependencies must work on Linux** (and should not rule out Android/iOS). Never adopt a Windows-only library, SDK or tool; a Windows-only API may only be an optional backend next to a working Linux path.
- Linux distribution format (Steam Runtime container / Flatpak / AppImage) is decided in Phase 7; until then builds run directly on a current distro.

### 3.1 Target hardware and frame rate

| Tier | Example hardware | Target |
|---|---|---|
| **Minimum (2019–2020 gaming laptop)** | 4-core/8-thread or better laptop CPU (i5-9300H / Ryzen 5 4600H), **4 GB VRAM** GPU (GTX 1650 / GTX 1650 Ti laptop; desktop GTX 1050 Ti-class), **8 GB RAM**, SSD | 1080p output upscaled from ~540–720p, Low, no ray tracing, **60 fps target, never below 30** |
| **Mainstream** | 6-core CPU (Ryzen 5 3600 / i5-10400 / 2020+ laptops), 6–8 GB VRAM (GTX 1660 Ti / RTX 2060 / RTX 3050 / RX 6600), 16 GB RAM, NVMe SSD | 1080p Medium/High, 60 fps |
| **Recommended** | 8-core CPU (Ryzen 7 5800X / i7-12700), RTX 3070 / RX 6800, **16 GB RAM**, NVMe SSD | 1440p High, ray-traced GI + reflections, 60 fps |
| **High** | 8+ cores, RTX 4080 / RX 7900 XTX or better, 32 GB RAM | 4K Ultra (upscaled), full ray tracing, 60+ fps |
| **Mobile (Phase 9)** | Proposed floor: 2021+ mid-range Android with Vulkan 1.1 (Snapdragon 778G-class, 6 GB RAM); iPhone/iPad A14 / M1 or newer | Phone/tablet resolution, baked + simple dynamic lighting, **30 fps**, touch + controller |
| **Server** | 4 vCPU, 8 GB, no GPU | **20 players** (24 design maximum) at a **30 Hz tick**, including vehicles, aircraft, player-spawned props (per-player spawn limits, sleeping bodies cost almost nothing) and the living-world AI, using < 50% CPU |

The dev machine (RTX 4060 laptop) is between Mainstream and Recommended. It is not the target: budgets are measured against the Minimum tier.

### 3.2 Frame budget at 60 fps (minimum spec, 16.6 ms, ~540–720p internal → 1080p output)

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
- **Budgets:** minimum spec RAM ≤ 6 GB for the game (8 GB system minus about 2 GB for the OS; streaming must work within this, so the CPU never keeps copies of GPU-resident data) and **VRAM ≤ 3.5 GB** (4 GB laptop GPUs); mainstream VRAM ≤ 5.5 GB; recommended RAM ≤ 12 GB (16 GB system) and VRAM ≤ 7 GB; mobile (Phase 9) RAM + VRAM ≤ 2.5 GB combined (unified memory). Install size ≤ 120 GB on PC (mobile uses a reduced asset set, size set in sub-plan 09). Each module reports its usage to a memory dashboard.
- **Interiors** are their own streaming cells, loaded when you approach a door or window, so "every building is enterable" costs memory only near you.
- **Streaming throughput:** the world must keep up with a car at 200 km/h and a plane at low altitude (far LODs/HLOD only, detail streams in on descent) on an NVMe SSD (about 300–500 MB/s sustained). Batched async I/O behind one portable interface (io_uring on Linux; Windows IoRing, with DirectStorage only as an optional Windows backend) plus GPU decompression (GDeflate, open source, both platforms).
- Cooked assets are GPU-ready, so they load with no CPU-side conversion. Compression uses GDeflate/zstd.

### 3.6 Network
- **Server-authoritative** with client-side prediction for your own character and vehicle (cars, boats, aircraft), plus interpolation for others. Lag compensation for taser and weapon hits.
- **Relevancy / interest management:** only replicate entities near you or important to you (high-bounty robbers for cops).
- **Bandwidth budget:** ≤ 64 kbps down per client typical, ≤ 128 kbps peak. ≤ 16 kbps up.
- Delta compression against the last acknowledged state, quantised transforms (position at 1 cm in cell-relative coordinates, smallest-three quaternions), bit-packing.
- Character DNA is sent once (~1 KB) and cached by hash.

### 3.7 Loading
- Cold start to menu ≤ 15 s, join server to playable ≤ 20 s on an SSD at minimum spec.

### 3.8 Measuring (mandatory)
- **Tracy** zones on every system, plus a GPU timestamp per render pass.
- **Perf scenarios** in `tests/perf/`: scripted benchmarks (creator close-up, downtown flythrough, 10-car chase, low-altitude flight over the city, a 300-prop creative-mode pile-up, 20 bot players on a local server). `tools/perfreport` outputs JSON.
- **CI perf gate:** a scenario that regresses more than 10% against its baseline, or breaks its budget, fails the build.
- In-game debug overlay: fps, frame time graph, CPU/GPU split, memory, network kbps, entity counts.

---

## 4. Phased roadmap

Each phase starts by writing (or reviewing) its sub-plan. Claude Code implements it milestone by milestone, with the rules in `CLAUDE.md` (milestones may run in parallel where their dependencies allow).

| Phase | Content | Sub-plan | Playable result |
|---|---|---|---|
| **1. Foundations + Character** | Engine core, Vulkan renderer, assets, ECS, animation, **own physics + ragdoll**, rig, realistic character creator | 01 (+ 01b skin pipeline) | Standalone creator; characters ragdoll in the sandbox |
| **2. Online core** | UDP transport (reliable/unreliable channels, encryption), snapshot replication, prediction/reconciliation, dedicated server, bots for testing | 02 | **20 players** walk around together in a test level |
| **3. The world + next-gen rendering** | Worldbuilder tool, the city and surroundings, **enterable interiors (modular kits + hero interiors, interior cells)**, cell streaming, HLOD, meshlet/mesh-shader geometry, ray-traced GI/reflections/shadows + no-RT fallback, atmosphere + volumetric clouds, time of day, rain/wet surfaces, foliage, FSR/DLSS/TAA-U, HDR output | 03 | Explore the city and walk into any building at 60 fps on minimum spec |
| **4. Vehicles** | Our own physics for cars, bikes, trucks, boats, **planes and helicopters**; damage; entry/exit animations; police vehicles + sirens; **parachutes and skydiving**; traffic AI; net prediction for every vehicle type | 04 | Drive, sail, fly and skydive with friends |
| **5. Sandbox gameplay** | **Activity framework** (join/leave any time, scoring, rewards); **creative/build tools** (spawn, weld, hinge, thruster, save/share builds, spawn limits); **jobs and stores** (work, shop, rob); minigames and events (races, derby, paintball, hide and seek, parkour); **solo content** (job careers, challenges, collectibles, short missions, private sessions); the **cops vs robbers activity** (opt-in roles, heat/bounty, taser/cuffs/arrest, downed state, spikes, prison + escapes); map + UI | 05 | **First full sandbox (alpha)** |
| **6. Progression, homes, crews** | Persistence service + DB, wallet and wages, unlocks, homes (furnish and decorate), garages/hangars, outfit/vehicle customisation, **crews (clans)**, crew hangouts and multi-stage crew heists | 06 | Persistent progression and crew play |
| **7. Launch readiness** | Scalability presets and perf passes down to **2019–2020 laptops**, server-side anti-cheat validation, crash reporting, server browser, ops | 07 | Beta / launch on Windows + Linux |
| **8. Modding** | Data mods (vehicles, jobs, heists, interiors, items), sandboxed scripting, server-side mods, workshop/distribution | 08 | Players build their own content |
| **9. Mobile** | Android + iOS/iPadOS: mobile renderer profile, touch controls, reduced assets, crossplay | 09 | The same servers on phones and tablets |

**Working title:** "Getaway" fits the old crime-first pitch more than the sandbox; a new name is an open question for the owner.

**Order rationale:** the character and physics come first because everything else uses them. Networking comes **before** gameplay, because adding multiplayer to single-player code later is the most common cause of rewrites. Modding and mobile come after launch, but their readiness rules (data-driven content, §3.0 mobile rules) apply from today.

## 5. Prerequisites on this machine

Checked on 2026-11-28, updated 2026-11-29:

| Tool | Status |
|---|---|
| Git | Installed |
| CMake | Installed |
| Visual Studio (v18, Community) | Installed. Make sure the **"Desktop development with C++"** workload is included |
| Ninja | Not on PATH (ships with the VS C++ workload; available in the VS Developer shell) |
| **Vulkan SDK** | Installed 2026-11-28 (1.4.363.1: DXC, validation layers) |
| **vcpkg** | The copy bundled with Visual Studio (baseline pinned in `vcpkg.json`) |
| RenderDoc, Tracy viewer | Recommended (graphics/profiling debugging) |

---

## 6. Ground rules

- This file is the source of truth for **what** the game is and its **performance budgets**. Sub-plans define **how**.
- Scope changes are made here first, then in the sub-plans.
- Original IP only: no names, maps, logos, vehicles or characters copied from existing games or real brands.
- Online safety from Phase 2: reporting, chat filtering, and server validation of all economy actions.
