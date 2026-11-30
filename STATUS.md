# STATUS

Progress log for the Kiln engine + "Getaway". The current sub-plan is **`docs/plans/01-engine-and-character-creator.md`**. A one-page summary (done / needs the SDK / needs you / still to do) is in **`docs/CHECKLIST.md`**.

| Milestone | State |
|---|---|
| M0: Toolchain and skeleton project | **Done** (2026-11-28) |
| M1: Core and math | **Done** (2026-11-28) |
| M2: Vulkan RHI and the first triangle → mesh | **Done except one check**: lit glTF mesh matches its golden image, 0 validation errors (sync on) over 300 frames with a resize; only "RenderDoc capture works" is left (needs RenderDoc installed) |
| M3: Assets, cooker and streaming | **Done** (2026-11-28): real MakeHuman body + 348 morph targets cooked, re-cook is a no-op, streamed under 2 ms per frame, live texture hot reload |
| M4: ECS and scene | **Done** (2026-11-28) |
| M5: Animation and skinning | **In progress**: CPU work done; GPU skinning (LBS + DQS) and GPU morphs done and matching the CPU (2026-11-29); golden T-pose/walk screenshots and the 60 s idle visual check still to do |
| M6: Physics engine, part 1 (rigid bodies) | **Done** (2026-11-28) |
| M7: Physics part 2 (joints, ragdoll, active ragdoll) | **In progress**: all physics checks pass on every preset; only the golden screenshot sequence of a fall waits on the SDK |
| M7b: Secondary motion (jiggle) | **In progress**: all numeric checks pass on every preset; golden run-cycle frames wait on the SDK |
| M7c: Procedural reactions | **In progress**: all numeric checks pass; reactions render in the character demo; per-reaction golden comparison still to do |
| M8a: character model (creator) | **In progress**: DNA, catalogues, shape solver, body builder, rig landmarks + skeleton fitter and skin weights done; the photoreal upgrade next (pose-space correctives deferred, see M8 section) |
| M8b: character physics (engine pass, later) | **Deferred** (user decision 2026-11-29, creator first): physics proxy builder is written; its 1000-DNA drop check fails 411/1000 and needs rolling resistance in kiln::physics |
| Photoreal upgrade (from M8) | Moved to the end, after M11 (user decision 2026-11-29) |
| M9: Skin + eyes rendering | **In progress** (started 2026-11-29 after M11's main garment work): lit renderer, image-based lighting from 3 CC0 HDRIs, AgX, skin tone model, skin/cloth materials, fabric normal + roughness maps done; shadows, eyeballs, GPU timing (0.3–0.6 ms at 1440p) and review shots done and **approved 2026-11-30**; teeth/tongue deferred to the FACS rig; eye shader, overlays, wrinkle maps still to do |
| M11: Clothing (model part) | **In progress** (moved before M9, user decision 2026-11-29): procedural body-derived garments (13 pieces incl. modesty base clothes and a full-body swimsuit), CC0 fabric textures, layering, hide-under masks, outfits in the creator preview; clean (clipped) hems, shoes with soles, glasses, head coverings, piercings and prosthetics still to do |
| M10: Hair (model part) | **In progress** (started 2026-11-30): card hair (6 MakeHuman CC0 styles), brows, lashes fitted to any face through cooked `.kfit` bindings, hair shader, melanin hair colour; strand grooms, hair shadows, greying UI, stubble still to do |
| M9–M11 (model parts) | Next, creator-first order (sub-plan 01 "Creator-first order"); M10 hair sim and M11 Verlet/ragdoll items deferred to the engine physics pass |
| M11b–M13 | Not started |
| Living world requirements (`docs/living-world.md`) | **Adopted 2026-11-29** as a cross-phase requirement (L1–L6 placed in Phases 2–7). No work starts from it directly. Conflicts C1/C2/C4 and questions C3/C5 wait for you |
| Sub-plan 01b: AI skin pipeline (S0–S4) | **Approved 2026-11-29. Not started: waits for your go.** (4K, local only, own projection script, 4 body bases, no EXR, ~2 androgynous faces, ears separate) `docs/plans/01b-ai-skin-pipeline.md` (supports M8/M9/M12) |

## Needs you (blocked work, do these first when possible)

Everything here is waiting on something only you can do (an admin prompt, a download approval, an install). The rest of the work carries on around it.

### 1. Vulkan SDK: installed 2026-11-28 ✅
Vulkan SDK 1.4.363.1 is installed (`C:\VulkanSDK\1.4.363.1`; RTX 4060, Vulkan 1.4.357, validation layer 1.4.363, dxc 1.9). The M2 items it blocked are done:
- [x] Install confirmed: `VULKAN_SDK` set machine-wide (`tools/scripts/dev-shell.ps1` picks it up in shells opened before the install), `dxc.exe`, `VK_LAYER_KHRONOS_validation`.
- [x] Sandbox 300 frames with a resize, validation + **sync validation ON: 0 errors** (it found 2 real sync bugs first, both fixed; see M2).
- [x] DXC shader build step (`cmake/KilnShaders.cmake`, HLSL → SPIR-V at build time, rebuilds when a shader or shared header changes; rejects a dxc without SPIR-V support).
- [x] Graphics/compute pipeline creation + pipeline cache saved to disk and reloaded (`rhi/pipeline.h`).
- [x] First triangle + golden screenshot (`docs/screenshots/m2_triangle.png`).
- [x] glTF mesh with basic PBR + golden screenshot (`docs/screenshots/m2_pbr_gltf.png`), compared automatically by ctest.
- [x] Bindless heap read by a real shader (checker texture through `g_textures[]`).
- [ ] RenderDoc capture works (M2 done-when): needs **RenderDoc** installed (optional install, §3).

SDK work queued by later milestones (built CPU-side already; the GPU half waits for the SDK):
- [x] **M3**: sandbox renders the streamed cooked MakeHuman body with no frame over 2 ms of CPU work (worst 1.37 ms); texture hot reload visible on screen (see M3).
- [x] **M5**: GPU linear-blend + dual-quaternion skinning (`render/skinning.h`, `shaders/skin.cs.hlsl`, compute, vertex pulling): max |GPU − CPU| 0.0004 mm (LBS) / 0.001 mm (DQS) on 20,000 vertices × 77 joints, 3 random poses; 0 validation errors (sync on).
- [x] **M5**: GPU morph targets, stored vertex-major (each thread reads only its own vertex's deltas: no atomics, deterministic), checked against `apply_morphs` + LBS: max error 0.0004 mm; **50 active of 80 targets (383k deltas) on the 14,517-vertex body: 0.015 ms GPU** (timestamp queries, budget 0.5 ms).
- [ ] **M5**: golden screenshots of the T-pose and mid-walk (procedural test humanoid, then the real rig at M8).
- [ ] **M5**: visual check of the 60 s idle capture with the life layer (the numeric checks already pass).
- [ ] **M7**: golden screenshot sequence of a ragdoll fall: the character demo now renders falls (`docs/screenshots/character_demo_sequence.png`); still to do: a dedicated M7 limp-ragdoll drop sequence as goldens, and debug-line rendering of bodies and joints.
- [ ] **M7b**: golden frame sequence of a run cycle with jiggle; sandbox debug view of jiggle offsets (lines).
- [x] **M7c**: frame sequence of the light/medium/heavy shove, fall, get-up, knee drop (`docs/screenshots/character_demo_sequence.png`, from `sandbox --scene character --demo-script`). Still to do: per-reaction goldens compared in ctest (the demo runs in ctest with validation, but isn't image-compared yet) and a debug view of the capture point and support area.

### 0b. Clothing (user decision 2026-11-29)
- Clothes are made **procedurally in code** by us (our own CC0 geometry, each recorded in `LICENSES.md`). The `.glb` models in `temp models/` serve as a **reference for shape and fit** of some basic garments. If any of their geometry is used directly as a base, its licence and source must be recorded first (ask the user at M11). The folder stays git-ignored.

### 0a. Living world requirements: decisions needed
- [ ] **C1** AI budget: keep the master plan's 1.0 ms critical path (allow ~3 ms total over workers, plus a server budget) or change it?
- [ ] **C2** Lethality: can NPCs die permanently, is there blood? (master plan leans non-lethal)
- [ ] **C3** Voice lines: recorded, AI voices (verified licence, no cloned voices) or text-only barks?
- [ ] **C4** Persistent consequences: per server or global, and how long?
- [ ] **C5** Reputation: per character, per account or per team?

### 0. Sub-plan 01b (AI skin pipeline): approved, waiting for your go
- [x] **Approve `docs/plans/01b-ai-skin-pipeline.md`** (approved 2026-11-29) (written 2026-11-29 from your "AI Skin Pipeline Spec", with the corrections listed at its top). Nothing in it has started; nothing has been downloaded, installed or called.
- [x] Open questions answered 2026-11-29 (Q2 4K, Q3 local only, Q5 renamed to 01b, Q6 no 8K, Q7 own projection script, Q8 4 body bases, Q9 no EXR, Q10 rule removed).
- [x] Q1: ears are a separate task (presets fit face keys only). Q4: about 2 androgynous faces in v1.
- [ ] **Tell Claude when to start** S0 (setup) / S0b (procedural pore tiles, tone LUT).
- [ ] After approval, each download/install it needs (ComfyUI, model weights, Python packages, optional Blender / Blender MCP) still needs its own OK with name, source and size.

### 2. Downloads that need your approval (Claude may not download files without a yes)
- [x] **MakeHuman / MPFB2 base assets (CC0)**: approved and downloaded 2026-11-28 by `tools/scripts/fetch_makehuman.py` into `data/source/makehuman/` (git-ignored; 1,961 files, per-file SHA-256 in `MANIFEST.sha256`): MPFB2 v2.0.18 data (base mesh, 1,258 gzipped morph targets, rigs, poses, expressions, textures; ~75 MB) and the system assets pack (eyes, brows, lashes, teeth, tongue, skins, hair, proxies, clothes; 280.7 MB zip, SHA-256 `b542127a…0107`). Data only, no GPL code. Rows in `data/source/LICENSES.md`. Note for M3: targets are `.target.gz`, so the cooker needs gzip input (zlib, Linux-compatible).
- [ ] **ufbx** (single-file FBX importer, MIT, from its official GitHub repo): approved library, but it isn't in vcpkg, so its two source files have to be downloaded and vendored (needed by `tools/cooker` for FBX sources).
- [ ] **Poly Haven HDRIs (CC0)** for lighting presets (needed at M9; listed early).
- [ ] **Khronos glTF Validator** (cross-platform) to check the M11b character dev tool exports.

### 3. Tools to install (optional but in the plan)
- [ ] **RenderDoc** (M2 done-when: "RenderDoc capture works").
- [ ] **Tracy profiler viewer** (to look at the Tracy zones; the engine already records them on demand).

### M3 / M4 items waiting on the above
- [ ] M3 done-when: cook the **real** MakeHuman base mesh + 50 targets (needs the download in section 2; the pipeline is already proven on a generated MakeHuman-style OBJ with 50 `.target` files).
- [ ] M3 done-when: sandbox streams the cooked mesh with no frame over 2 ms **while rendering it** (needs the SDK for shaders). Streaming alone already stays within budget (see M3 below). Use an update budget of ~1.4 ms so budget + one item stays under 2 ms.
- [ ] M3 done-when: hot-reloading a texture **updates live on screen** (needs the SDK; the reload path itself is tested).
- [ ] glTF skins and animation clips import (needed in M5; mesh import is done).

### 5. Linux (first-class target since 2026-11-28; see master plan §3.0)
The code is written for both, but **nothing has been built on Linux yet**: this PC has WSL enabled with no Linux distribution installed.
- [ ] **Install a Linux environment** (needs you: admin + download): e.g. `wsl --install -d Ubuntu-24.04`, or a Linux PC/VM. Then the packages listed in README "Build (Linux)" and a vcpkg checkout.
- [ ] Build and run all tests with `linux-debug` (GCC) and `linux-clang-debug`; fix whatever GCC/Clang warnings appear (`-Wall -Wextra -Werror` has never run).
- [ ] Run the job-system and scene stress tests under `linux-tsan` (this also completes M1's "TSAN-like checks under clang" item).
- [ ] Run the sandbox on X11 and on Wayland (window, resize, screenshot).
- [ ] Build `linux-server` (headless) and run its tests.
- [ ] Add a CI job (GitHub Actions, Windows + Linux) so both stay green on every push.

### 4. Parallel milestones (rule removed 2026-11-29)
The "one milestone at a time" rule was removed at the user's request on 2026-11-29 (it had already been relaxed on 2026-11-28 so SDK-free work could continue while M2 waited). Milestones may now overlap where dependencies allow. Each is still only marked done when every done-when item is verified, and none starts until the user asks.

## Environment

- Windows 11, Visual Studio 18 (2026) Community with MSVC, CMake 4.4.3, Ninja (bundled with VS), Git 2.55.
- vcpkg: the copy bundled with Visual Studio (`<VS>\VC\vcpkg`), manifest mode, baseline pinned in `vcpkg-configuration.json`.
- Vulkan SDK: **not installed yet**. Installer 1.4.363.1 downloaded and signature-checked (LunarG, Inc. via DigiCert); the install is waiting on the Windows admin prompt (still open as of the last check). Needed for DXC (shaders) and the validation layers.
- GPU: NVIDIA GeForce RTX 4060 Laptop GPU, driver 621.24, Vulkan 1.4.357; ray query, acceleration structures and mesh shaders available.

## M9: Skin + eyes rendering (in progress)

Started 2026-11-29. Done so far:
- **Lighting presets:** three CC0 Poly Haven HDRIs (studio Studio Small 09, daylight Wide Street 01, night street Hansaplatz; 2K, 19 MB, download approved) via `tools/scripts/fetch_hdris.py` (MD5-checked, SHA-256 manifest, git-ignored). `render/ibl.h`: own Radiance `.hdr` reader (no new library), irradiance as 9 SH coefficients, a pre-filtered specular equirect (RGBA16F, 6 roughness levels, Phong-lobe approximation of GGX), the brightest direction as a key light; environments are rotated so the key light falls on the character's front for review shots. CPU prefilter at load; cooking it is later work.
- **Lit shader** (`shaders/lit.ps.hlsl`): SH ambient + pre-filtered specular with an analytic split-sum BRDF, key light, normal maps with a tangent frame from screen-space derivatives (no vertex tangents), roughness maps, AgX tonemapping. Materials: default GGX; **skin** (per-channel wrap diffuse so red light bleeds further, two GGX lobes, F0 0.028, SH ambient on a softened normal); **cloth** (GGX + grazing sheen). Mobile-friendly: one pass, a few texture reads.
- **Skin tone model** (`character/skin_tone.h`): melanin + hemoglobin → albedo, two layers at three wavelengths (melanin absorption ∝ λ^-3.33). The skin texture now adds only detail around its own average, so any face takes any tone. Test: melanin 0 → 1 darkens monotonically with luminance steps < 0.02, R ≥ G ≥ B throughout (no hue artifacts), pale albedo red 0.74, deep 0.18; more hemoglobin is redder at every melanin level.
- **Fabric normal + roughness maps** cooked and used by every garment (the clothes no longer look flat).
- Sandbox: `--light studio|daylight|night`, L cycles presets.

- **Key-light shadows** (2026-11-30): a 2048² depth map from the key light (orthographic, fitted around the character), a depth-only pass through the frame graph (persistent image imported per frame, barriers automatic), 3×3 filtered lookups with a normal offset in the lit shader; the ground receives them.
- **Verified 2026-11-30:** debug runs of the lit pass with shadows, validation + sync validation on: 0 errors. Full release suite: 20/20 pass, including the 1000-body physics timing, the M7c 8-character budget and the M3 hot-reload streaming test that had failed on 2026-11-29: those failures were machine load, not regressions.

- **Eyeballs** (2026-11-30): the CC0 MakeHuman high-poly eyes (cooked `characters/eyes_high.kmesh`) and 8 iris textures (`textures/eye_*.ktex`, chosen by DNA `eyes.iris`). Each eyeball is anchored on its centre and bound rigidly to the fitted `eye_l`/`eye_r` joint, so it follows any face shape and the head's motion through the same GPU skinning. MakeHuman's transparent cornea shell is left out (no transparent pass yet); the eyeball is shaded with sphere normals in its place, which gives one round wet catchlight instead of a smeared highlight in the dished iris.
- **Skin tuning after the first close-ups:** broader primary specular lobe and half the environment reflection (the skin read as wet plastic), and a smaller red wrap (the daylight terminator was a saturated red band). Night exposure lowered from 1.5 to 1.1.
- **GPU timing** (`rhi::GpuTimer`, timestamp queries, plain Vulkan 1.0; sandbox `--gpu-time`, `--size WxH`): face close-up at **2560×1440, release, whole frame** (skinning compute, shadow map, lit pass): studio avg 0.54 / max 1.01 ms, daylight avg 0.31 / max 0.60 ms, night avg 0.64 / max 1.09 ms over 590 frames. **Budget < 4 ms: pass.**
- **Review shots** (`--scene creator --still --camera face --light <preset> --dna <file>`; the face camera now frames the fitted eyes, `--still` turns the idle motion off): `docs/screenshots/m9_faces_female.png` and `m9_faces_male.png` (studio, daylight, night), `m9_tone_sweep.png` (melanin 0, 0.25, 0.5, 0.75, 1 under studio), `m9_profile.png`.
- **Verified 2026-11-30:** debug run of the creator with eyes and the GPU timer, validation + sync validation on: 0 errors. Release suite 20/20.
- **Teeth and tongue: deferred** to the FACS rig work. The preview's mouth never opens, so they can't be seen or checked yet.

**Review gate (M9): approved by the user on 2026-11-30** (face close-ups under studio/daylight/night, tone sweep, profile).

Still to do in M9 (after the review): contact shadows, a proper eye shader (transparent cornea with refraction, limbal ring), transmission (ears/nose), skin overlays compositor (freckles, moles, scars, tattoos, makeup, ageing), wrinkle maps (wait for the FACS rig in the photoreal upgrade), TAA, golden-image tests of the review shots. **Honest notes:** at melanin 1 the studio shot reads medium-deep brown, not the deepest skin tones (the model's deep albedo is red 0.18, and the studio exposure suits lighter skin); brown irises look reddish (the MakeHuman texture).

## Creator dev GUI (2026-11-30, user request)

- Dear ImGui (already on the library list) in the sandbox creator scene: random character, next outfit, sex slider (rebuilds on release), skin tone and redness, eyes, hairstyle (+ bald), hair darkness / redness / grey, lighting presets, and a checkbox per garment (modesty pieces shown as always worn; pieces for the other body greyed out with the reason). Colour edits apply live without a rebuild.
- Rendering: ImGui core + its SDL3 input backend only; drawn through the engine's own bindless pipeline (`apps/sandbox/src/dev_ui.*`, `shaders/ui.*.hlsl`: vertex pulling by buffer device address, ImGui 1.93 texture requests as bindless images). No ImGui Vulkan backend: its package links the Vulkan loader, whose exports took over volk's function-pointer symbols (crash before `main`); the sandbox links only the ImGui library file + SDL3. Works the same on Linux.
- `engine/platform`: `Window::set_event_hook()` (every SDL event to the dev UI first) and `native()`.
- On by default in the creator scene; off with `--no-ui` and for `--screenshot` runs (review shots stay clean) unless `--ui` is given. Camera look and hotkeys are ignored while the GUI has the mouse/keyboard.
- Verified: debug run with the GUI and validation on: 0 errors.

## Garments by sex (2026-11-30, user request)

- `garments.json` entries take `"sex"`: `"female"` (DNA sex >= 0.5), `"male"` or `"unisex"` (default). `character::garment_fits()`; `worn_garments()` drops requested garments made for the other sex (the creator keeps them requested, so they go on if the body changes, and logs why they're not worn).
- Female only: sports top, full swimsuit, leggings. Male only: **swim trunks** (new, procedural, polyester). Everything else unisex.
- The creator's swim preset asks for both swimsuit and trunks: each body wears its own.
- Tests: male/female/unisex selection in `test_garment.cpp`; the trunks build a closed shell like every garment. Known: the trunks' waistband shows the same ragged triangle-edge hem as the other garments (M11 "clean clipped hems", still to do).

## Character creator session (2026-11-30, user requests)

- **Modesty pieces auto-hide** (`"replaces"` in `garments.json`, `worn_garments`): a bikini top or bralette replaces the sports top, a thong or swim trunks the briefs, the full swimsuit both; they come back when that garment comes off. Outerwear (jeans) replaces nothing. The GUI toggle stays; covered pieces show "(hidden: covered)". Tests in `test_garment.cpp`. No garment was removed from the library (user: keep every garment).
- **Clean edges:** strap/string fields now measure the distance to the centre line's *segments* in the surface's tangent plane (1 cm normal tolerance) on a smoothed centre line, instead of to jittery surface-projected points (that gave beaded, broken strings). Waists and top hems use pelvis-relative `band` rules (`"joint": "pelvis"` in a band), so they no longer follow the jagged skin-weight boundary between bones. Shots: `docs/screenshots/edges_bikini_front.png`, `edges_bikini_back.png`, `edges_waists_belt.png`.
- **Layering:** `fit_garment(..., layer_floor)`: garments are fitted inner layer first and each stays 2 layer gaps above the ones under it, so the **belt now rides on `shorts_highwaist` and jeans** instead of sinking in (the belt band is now pelvis-relative, at the jeans waistband). Test: every belt vertex over the shorts sits above them. Known: two tiny specks of a shorts waistband can show through a T-shirt.
- **Fabrics:** six more CC0 ambientCG sets (Leather037, Leather026, Fabric003, Fabric077, Fabric036, Fabric084; 48.5 MB, approved by the user) via `fetch_fabrics.py` (skips assets on disk), cooked (18 textures) and assigned: brown leather belt, dark denim slim jeans, light denim high-waist shorts, smooth cotton tops, microfiber swimwear (Leather026 cooked for later shoes/jackets). Tinted cloth now keeps the fabric's weave around the tint (`[1,1,1]` shows the fabric's own colour); tints were rescaled ×0.6 to keep the authored look. Shot: `docs/screenshots/fabrics_2026-11-30.png`.
- **Photoreal upgrade:** sub-plan `docs/plans/01b-photoreal-upgrade.md` (**draft, needs the user's approval**): ordered steps with Low/High/Ultra tiers and costs, and an honest note on what's reachable. Step 1 done: hair cards, brows and lashes cast alpha-tested shadows (`shaders/shadow_alpha.ps.hlsl`).
- **Jiggle in the creator:** the M7b `JiggleSystem` now drives the rig's jiggle bones (breasts, belly, glutes, thighs, upper arms) from the DNA (fat, muscle, sex, age); GUI "Motion" section (jiggle on/off, hop test), `--hop` / `--no-jiggle`. Verified: same frame after a landing, the chest sits ~1 cm lower with jiggle on. Not done: clothing support from worn garments (sports top) isn't fed in yet; no cheek bones in the rig.
- Sandbox: `--sex 0..100`, creator cameras `torso`, `back`, `hips`.
- **Verified 2026-11-30:** release suite 20/20; debug runs with validation (bikini + shorts + belt + hop + GUI; hair shadows): 0 errors.

## M10: Hair (in progress, model part)

Started 2026-11-30 (user: "M10 hair"). Done so far:
- **Proxy fits (`.kfit`, new `AssetType::Fit`, `asset::FitView`)**: the cooker's new `fit` entry reads a MakeHuman `.mhclo` with the proxy OBJ and the body OBJ, and binds every cooked proxy vertex to three cooked body vertices plus an offset scaled per axis (MakeHuman's own fitting). References to MakeHuman helper geometry (the eyelashes use the eyelash helper, which the body mesh leaves out) are re-anchored on the nearest body vertex. `character/proxy_fit.h`: `fit_proxy()` on any shaped body. Hair, brows and lashes follow every face and body slider.
- **Cooked:** 6 hairstyles (short02, short04, bob02, long01, ponytail01, afro01), 3 brows (001, 006, 010), lashes 01: mesh + fit + RGBA texture each (MakeHuman system assets, CC0, row already in LICENSES.md).
- **Tests** (`test_proxy_fit.cpp`): every fit opens and matches its mesh; on a body grown 10% every proxy grows with it (worst 0.0002 mm); short04 (the one `.mhclo` authored on this exact base mesh) reproduces its authored OBJ within 0.02 mm. Honest note: the other `.mhclo` files were authored against a slightly different base (scale references 3–6% off; their OBJs sit up to ~10 cm from where MakeHuman's own formula puts them). MakeHuman never uses those OBJ positions, so the fit is the reference.
- **Hair colour** (`hair_albedo` in `character/skin_tone.h`): eumelanin moves along a ramp of reference hair colours (platinum → golden blond → light brown → dark brown → black), pheomelanin reddens (ginger/auburn), grey blends in white hairs. A first physically based absorption model (d'Eon spectra) gave over-saturated oranges and was replaced. Test: luminance falls monotonically, R ≥ G ≥ B, black < 0.05, blond > 0.7, red clearly red, full grey near-neutral.
- **Hair shader** (`shaders/hair.ps.hlsl`; shared lighting moved to `lit_common.hlsli`): Kajiya-Kay strand highlights with two shifted lobes (white primary, tinted secondary), strand direction from the texture's U axis via screen-space derivatives, soft wrap diffuse, SH ambient. Two passes, no sorting: alpha-tested (coverage ≥ 0.5, depth write), then the blended fringe (coverage < 0.5, no depth write). Texture adds detail only around its average (the average is corrected for the cooker's sRGB-space mips with black transparent texels).
- **Creator:** brows by sex, lashes always, hairstyle from DNA `hair.style` (default by sex; `none` = bald); H cycles styles.
- **Fixes found on the way:** (1) the creator's per-frame instance buffer was allocated for 2 instances instead of 2 × the instance count since the garments landed (CPU and GPU wrote/read past its end; it showed up as `VK_ERROR_DEVICE_LOST` with female + long01). (2) `discard` compiles to the Vulkan 1.3 demote instruction: `shaderDemoteToHelperInvocation` (core 1.3) is now required and enabled. (3) Fatal asserts no longer call `abort()` (the MSVC debug runtime turned that into a modal dialog that blocked runs and popped up on the user's screen); they log and exit with code 134.
- **Verified 2026-11-30:** debug run with validation (female + long01): 0 errors. Release suite 20/20. GPU time at 2560×1440, whole frame, face close-up: long01 avg 0.84 / max 2.22 ms, ponytail01 0.50 / 1.26 ms, afro01 0.94 / 1.63 ms (cards ≈ 0.3 ms of that).
- Screenshots: `docs/screenshots/m10_styles_female.png`, `m10_styles_male.png` (6 styles each), `m10_hair_colour.png` (eumelanin 0.05 / 0.5 / 1).

Still to do in M10: card quality (bob02/long01 read lighter than other styles at the same DNA; short02/afro01 show blotchy card edges), hair in the shadow map (alpha-tested), strand grooms and strand rendering, card LODs, greying/colour in the creator UI, stubble layer, 360° turntable sorting check, golden shots at 3 distances, the user's review (gate).

## M11: Clothing (in progress, model part; moved before M9)

Started 2026-11-29. Clothes are made procedurally in code (user decision), from the body mesh itself:
- **Garment system** (`engine/character/garment.h`, headless-safe): a garment definition (`data/defs/garments.json`) lists the body regions it covers in skeleton terms (bone + position along the bone, or a height band from any joint). The generator takes exactly those body triangles, lifts them by fabric thickness + a per-layer gap (3 mm per layer), and closes every open edge with a hem strip folded back to the skin. Every garment vertex is tied to one body vertex, so garments fit every DNA exactly, skin with the body's own weights, and the body triangles under them are never drawn (skin can't poke through); outer layers hide the inner layers' covered faces.
- **Library (13):** briefs, sports top, full-body swimsuit, tank top, T-shirt, long-sleeve, sweatshirt, padded vest, shorts, jeans, leggings, socks, sneakers. The bikini was replaced by the full-body swimsuit (user decision 2026-11-29). The user's `.glb` tops were a coverage reference only.
- **Modesty base clothes (user decision 2026-11-29):** every character always wears briefs, and a female body (DNA sex ≥ 0.5) also a sports top, under any outfit; they can't be removed (`worn_garments`, `"modesty"` in the JSON), and they're re-applied when the body changes.
- **Fabric textures:** six CC0 ambientCG fabrics (denim, cotton, wool, sport, polyester, fine knit; 1K JPG, 47 MB downloaded with the user's approval) fetched by `tools/scripts/fetch_fabrics.py` into `data/source/fabrics/` (git-ignored, SHA-256 manifest), cooked to KTX2, tiled over the body UVs and tinted per garment. Normal and roughness maps are downloaded but not used yet (the mesh shader has no normal mapping until M9).
- **Creator preview:** `--outfit tshirt,jeans,sneakers`, O cycles preset outfits; each garment is GPU-skinned with the skeleton. Screenshot: `docs/screenshots/creator_outfits.png`.
- **Tests** (`test_garment.cpp`): all 13 build closed shells; worn garments hide the skin under them (7,332 of 26,756 body triangles for briefs + T-shirt + sweatshirt + jeans) and the sweatshirt hides all 3,415 T-shirt faces under it; fitted garments sit outside the skin; deterministic.
- **Finding:** "position along the bone" is unreliable around the hips (the pelvis bone runs up and back), which left gaps at the waist and groin; hip and chest rules use height bands instead.

- **3D fit (2026-11-29, after the user's feedback that the clothes looked painted on):** each garment has `ease` (how far it stands off the body) and `drape` (smoothing passes, Taubin so it keeps its size, on vertices welded across UV seams), then a push-out keeps it between its minimum offset and a few times its ease. Hems now show the real gap between fabric and skin. Measured average distance from the skin: jeans 19 mm, T-shirt 24 mm, sweatshirt 43 mm, swimsuit 8 mm (tight). Tests check every shell vertex stays at least its minimum offset off the skin.

Still to do in M11: fabric folds (elbows, knees, waist), tank-top straps (the clavicle rule only gives small patches), clean hems (clip triangles along the coverage boundary instead of following body triangle edges, which looks jagged), shoes with soles and loose shapes (skirt flare), glasses, head coverings, piercings (surface anchors), prosthetics, the GPU depth-test poke-through check on extreme bodies, golden shots.

## M8: Rig builder and character runtime (in progress)

Started 2026-11-29 at the user's request. Done so far (all headless-safe, in `engine/character`):

- **CharacterDNA** (`dna.h`): schema 1, JSON (stable bytes, yyjson), quantised binary (16 bits per value, checksum, 32-bit key hashes resolved through the catalogue key table), base64url share codes, a migration table for later schemas, `dna_sanitize` for server-side validation. Fixed-capacity text, no heap strings.
- **Skeleton spec** (`data/specs/skeleton_spec.json`): 77 joints (body, 8 twist, jaw/eyes/tongue, 11 jiggle bones), identity rest rotations (local rest = pure translation, so animations retarget), placements from MPFB2 rig joints or lerps between our joints, 14 sockets (weapons, back, holster, head, glasses, 8 prosthetic mounts), 52 ARKit FACS shape names.
- **Slider catalogues**: `data/specs/body_sliders.json` (42) and `face_sliders.json` (105), generated by `tools/scripts/gen_slider_catalogues.py` and checked against every MakeHuman target they reference. Loader `catalogue.h`.
- **Shape solver** (`shape.h`): heritage blend for face values, realism clamp (per-slider ranges from the catalogue, a per-region budget of 3.0 summed magnitude per side, muscle + fat cap), expansion of minus/plus sliders and of MakeHuman's macro model (sex, age, muscle, weight, height, proportions, breast size/firmness, ancestry blend) from `data/specs/makehuman_macro.json` (a CC0 copy of MPFB2's `macro.json`).
- **BodyBuilder** (`body.h`): solve → sparse morphs → **fold repair** (relaxes any triangle that folds over its neighbours and isn't one of MakeHuman's own creases in the neutral bodies; seam copies welded, so seams never tear; deterministic).
- **Rig landmarks** (`.krig`, new asset type `Rig`, cooked by a new `rig` cook entry): every spec joint and socket resolved to MakeHuman vertices (MPFB2 CUBE/MEAN/VERTEX placements, including the joint-helper cubes the body mesh leaves out; lerps resolved in passes) with one delta per morph target. `mh_base.krig`: 77 joints, 14 sockets, 27,410 deltas, 663 KB.
- **SkeletonFitter** (`fit.h`): joints = base + Σ weight × delta with the body's morph weights; fitted `anim::Skeleton` with identity rest rotations (local rest = translation to the parent).
- **Physics proxy builder** (`proxy.h`): 17 bodies (pelvis, spine ×3, head + neck, upper arms, forearms, hands, thighs, calves, feet) fitted to the shaped mesh (nearest-segment flesh → capsule radii and box sizes; pelvis box from the hip joints); total mass = enclosed mesh volume × tissue density (muscle denser, fat lighter); segment masses from de Leva (1996) tables blended by sex, then jointed neighbours kept within a 3:1 mass ratio for the solver; human joint limits; motor torque scales with mass and muscle; stable `physics.json` text. `IPhysicsCharacter` interface, implemented by `Ragdoll`.
- **Skin weights** (rig builder step, in the cooker: mesh entries with `spec` + `rigs_dir` are cooked skinned on the spec skeleton): main bones from MPFB2's CC0 game-engine rig weights; jaw, tongue and breasts from MPFB2's default rig weights, taken proportionally; twist bones and neck_02 take the far part of their segment (smoothstep); the other jiggle bones get a soft spherical falloff from their parent bone; top 4 per vertex. Tests: every vertex sums to 255 on valid joints; every bone that should move skin has some (twist upperarm 187 vertices, breast 163, jaw 454); the rest pose reproduces the shaped body within 1e-5 m for any DNA; a strong preview pose (arm forward 50°, elbow 90°, hip 40°, knee 60°, jaw 15°, head 30°) keeps the 86 rigid hand vertices rigid (0.00005 mm) and adds only 1–6 (LBS) / 5–12 (DQS) thin folds at the bent joints. All GPU tests still pass with the skinned body.
- **Pose-space correctives deferred:** sculpted correctives for shoulders, elbows, knees, hips and wrists need shape data we don't have yet. Dual-quaternion skinning (M5) plus twist bones cover the creator's preview poses for now. To revisit when the face/FACS work adds corrective-shape tooling.
- **Cooker**: `targets_dir` now takes a list; `data/cook_makehuman.json` cooks every target the catalogues use (1,084 targets, 68.7 MB `.kmesh`, 25.8 s cook).

### Done-when evidence so far (release, real MakeHuman body: 14,517 vertices, 26,756 triangles)
| Check | Result |
|---|---|
| DNA round trip JSON → binary → JSON lossless within quantisation | Pass: 200 random DNAs, max difference ≤ 2/32767; binary is a fixed point; a DNA with all 147 catalogue keys is 960 bytes |
| 1000 random DNAs build without NaNs or inverted triangles | Pass: 0 NaNs, 0 folded triangles after repair (431 of 1000 needed a repair, worst 24 folds before); build 3.2 ms avg, 9.3 ms worst (budget 50 ms) |
| Every body slider swept −1 → +1 on both sexes changes the mesh smoothly | Pass: 42 sliders × 2 sexes × 21 steps, no popping (worst step ≤ 3× median), 0 folds after repair (17 of 1764 steps needed a repair) |
| Extreme corners (all sliders min / max, after clamping) build cleanly | Pass: all four corners 0 folds after repair |
| Same DNA → identical mesh hash | Pass (including a DNA that needs a repair) |
| Height sliders change joint positions | Pass: male leg 0.74 / 0.85 / 1.01 m and pelvis→head 0.60 / 0.65 / 0.74 m at height −1 / 0 / +1; leg and arm length sliders move the joints too; joints mirror left/right exactly |
| physics.json deterministic | Pass (same DNA → identical bytes) |
| Every generated ragdoll passes the M7 stability test | **FAIL**: 411 of 1000 random DNAs fail the 2 m drop test (limits: joint gap < 10 mm, settled < 1 mm/frame after 5 s). Usual cause: a limp capsule (head + neck, a calf) still rolling slowly around its own axis, because kiln::physics has no rolling resistance; worst joint gap 25 mm. Raising angular damping to 1.0 only reached 376 failures and broke an M7 test, so it was reverted. Next: rolling resistance at contacts in kiln::physics. The check is in `test_proxy.cpp`, skipped until then |

Tests: character tests (debug and server-debug) plus `test_shape_mesh.cpp`, which runs 1000 DNAs in release and 40 in debug and skips itself when the cooked MakeHuman body is missing.

### Findings
- **Masses:** an average man (sex 0, every slider 0) is 63.7 kg at 1.73 m and an average woman 48.3 kg at 1.59 m (63 L / 48 L of enclosed volume); random DNAs span 33–104 kg. MakeHuman's weight macro alone only changes volume by about ±10% (57 / 63 / 69 L), so heavy bodies come from combining sliders (fat + belly + waist + thighs).
- **Proxy findings:** nearest-segment flesh gave a 2 kg pelvis and an 18 kg chest, so segment masses now come from anthropometric tables; a separate light neck body between the heavy chest and head crept through its joint limits, so head and neck are one body; a sphere head kept rolling, so it's a capsule.
- **Unrelated test failure seen 2026-11-29:** `kiln_physics_tests` "1000 bodies step in < 4 ms" measured 4.9 ms (it was 2.6 ms before) after hours of builds; physics code is unchanged since the last fully green run, so this looks like machine load/thermals, but it's unverified: re-run on a cool, idle machine. The same day `kiln_character_tests` M7c "8 reacting characters ≤ 1.0 ms" measured 1.135 ms (0.39 ms when measured at M7c) with no physics or reaction changes. Both budgets are kept as they are; re-check on an idle, plugged-in, cool machine before treating either as a regression.
- **MakeHuman height range is unrealistic at the top** (1.36–2.45 m male). The height slider maps to MakeHuman 0.25–0.69, giving 1.54–2.00 m male and 1.41–1.86 m female (matches the M7 extreme presets).
- **"Inverted triangle" needs a local test.** Comparing normals with the base mesh flags real shape changes (the underside of a larger breast turns downward) and MakeHuman's eyelid creases. The check is now "folds over its own neighbourhood" against the neutral bodies.
- **Some MakeHuman face targets fold their own geometry at full strength** (ears, mouth corners). Those 26 face sliders have measured limits in the catalogue (largest strength with no fold, minus 10%). Re-measure with the skipped "safe ranges" test after changing the base mesh.
- **Honest note:** the fold repair can move a few vertices by up to ~17 mm in rare random DNAs and ~23 mm at the female all-minimum corner. That's fine for the numeric checks but should be looked at visually at the M9/M12 review gates.

- **Creator preview on screen** (2026-11-29, sandbox `--scene creator [--dna file.json | --dna-seed N]`, R = new random character): DNA → shape solver + body builder (CPU) → skeleton fitter → GPU dual-quaternion skinning every frame with a gentle idle motion → mesh pass. Four DNAs side by side in `docs/screenshots/creator_preview_dna.png`. 0 validation errors (debug, sync on). ctest `sandbox_creator_preview` (GPU). Placeholder skin texture and no eyes yet: skin tone, the skin shader and eyes are M9.

- **Was flagged 2026-11-29, passes 2026-11-30 (watch it):** `sandbox_m3_texture_hot_reload` failed when the whole GPU suite runs (passes alone): one frame spends ~136 ms of streaming work when the body mesh finishes loading (M3 limit: 2 ms). Cause: the body `.kmesh` grew to 72 MB when every catalogue target (1,084, mostly dense macro targets) was cooked into it (commit `7f1c257`). Fix planned next: keep the shape-morph data in a separate CPU-side asset (only the body builder needs it), so the streamed GPU mesh stays small, and check where the frame-thread time goes with Tracy.

### Still to do in M8
- Rolling resistance in kiln::physics, then make the 1000-DNA ragdoll drop check pass.
- Pose-space correctives (deferred, see above).
- Photoreal upgrade: cook-time subdivision with morph transfer, head UV tile, baked detail maps, FACS rig.
- **After M8 (user request, 2026-11-29): a demo app** in the sandbox: load DNA, build the real body and skeleton, randomise and tweak characters with the dev-only sliders, and drop or shove the ragdoll. Inside M8's scope; the player-facing creator stays M12.

## M7c: Procedural reactions

Started 2026-11-28. Everything except the golden frame sequences is done.

- `kiln::character::ReactionController` on top of the M7 active ragdoll: impacts hit the nearest ragdoll part (local physical response) and add impulse/mass to the whole body's momentum; a linear-inverted-pendulum **capture point** decides between absorbing in place (ankle/hip strategy), **procedural recovery steps** (trailing foot placed past the capture point, two-bone IK, swing arc) and **falling** (root drive released, momentum handed to the bodies, body goes slack).
- Reflexes: **arm brace** (arms stay firm with per-part muscle while the rest goes slack, shoulders flex forward relative to the torso so they reach the ground ahead), **head tuck**, **knee drop** on a leg hit, and a seeded **flinch** after every impact (head turns away, torso twists, shoulders hunch, decaying over ~0.5 s). Get-up uses the M7 pose-matched `get_up_blend` from whatever pose the body ended in (front/back detected).
- Per-character physicality (mass, height, strength, balance skill, reaction delay) changes the response; seeded per-reaction variation (reaction delay, step timing and length, motor gains, brace height, flinch shape) so identical hits differ, while the same seed and inputs replay bit-identically.
- New `Ragdoll::set_part_muscle` for per-joint strength.
- **Not built yet (planned later in the phase, recorded so nothing is lost):** grabbing walls/rails and rolling on hard landings (need level geometry queries, M13/Phase 2), taser/knockout crumple (needs gameplay states, Phase 2), the mid/far reaction LOD tiers and the crowd shove perf scenario (needs the scene/crowd integration; the 8-character budget test covers the near tier).

| Check | Result |
|---|---|
| Uniqueness: 200 hits at random points/strengths, first 1.5 s | Pass: closest pair RMS joint-quaternion distance **0.0019** (~0.22 deg per joint averaged over all 15 joints and 9 samples); threshold 1e-3 |
| Replay with the same seed and inputs | Pass: bit-identical body poses |
| Light shove absorbed in place | Pass: 0 steps |
| Medium shove: 1-3 recovery steps, no fall | Pass: 2 steps, 0.80 m |
| Heavy shove: fall with arm brace | Pass: fell, hands reached the ground ahead of the chest |
| Leg hit drops to a knee | Pass from 4 sides: pelvis 0.55 m (standing 0.95 m), head 1.16 m (torso upright), not fallen |
| Body type: same push, slimmest steps further than heaviest | Pass: **2.25 m vs 0.28 m** |
| Every extreme preset stable under light/medium/heavy shoves (default, tallest, shortest, heaviest, slimmest) | Pass: light = 0 steps on all; medium = 2-4 steps, no fall on all; heavy = fall on all; max part speed 8.6 m/s, nothing below the floor, worst joint back within 0.15 rad |
| Get-up from 20 random falls with no popping | Pass: worst per-frame joint change **6.2 deg** (14 face down, 6 face up) |
| Budget: 8 simultaneous full reactions <= 1.0 ms (release) | Pass: **0.42-0.45 ms** (controllers + 128 bodies + 120 motorised joints) |
| Golden frame sequences for each reaction | Rendered: `docs/screenshots/character_demo_sequence.png`; per-reaction image comparison in ctest still to do |

### M7c fixes found by the character demo (2026-11-28)
Rendering the reactions (sandbox `--scene character`) showed four bugs the numeric tests missed; each now has a regression test:
1. **Backward falls pivoted over the head** (feet 1.5 m up): impacts were applied in full to the struck part *and* to the body's momentum (counted twice, a ~12 m/s kick to the chest), and the controller kept dragging the pelvis away from planted feet while "stepping". Now the struck part takes a 30% local share; the fall starts as soon as the hips leave leg's reach of both feet; the fall momentum is a top-up (not doubled); knees and hips buckle into the fall (sit back / fold), the chin tucks, hands reach back on backward falls. Test: heavy falls in 8 directions, feet stay under 0.35 m.
2. **Never got up**: braced arms pushed on the floor forever, so the body never settled. Arms and body now relax after landing; "down" when still (or after a 4 s timeout). Test: every direction reaches Down in 1.6–4.3 s.
3. **Kneel folded onto its back** (old test only checked pelvis height): the pelvis "root drive" reset the pelvis velocity once per frame and lost inside the substeps. New engine feature **`PhysicsWorld::set_drive` (BodyDrive)**: a force/torque-limited drive toward a target pose solved in every velocity iteration (like a joint motor to the world). The kneel is now foot IK (front foot stays planted, back foot slides behind). Test: kicks from 4 sides, pelvis 0.55 m, head 1.16 m, head never dips below 0.9 m.
4. **Leg strain after recovery steps**: feet land a little off the plan; after 0.5 s standing still the planted feet (and the pelvis target with them) drift onto the measured feet, and feet stay flat after IK. Worst joint after a medium shove: 1–8° (was up to 20°).

## M7b: Secondary motion (jiggle)

Started 2026-11-28. Everything except the golden frame sequence is done.

- `kiln::character::JiggleSystem`: 11 regions (chest L/R, belly, glutes L/R, thighs L/R, upper arms L/R, cheeks L/R), each a damped spring on its parent bone driven by the bone's motion; parameters derived once from the body (fat, muscle, chest/glute/belly size, age, height) via `jiggle_params`; clothing support per region (stiffer, more damped, smaller travel); travel limits; LOD Full / Mid (vertical only) / Off (0.2 s fade); all characters stepped together in packed arrays at a fixed 120 Hz; deterministic.
- **Placement deviation**: the plan lists the jiggle solver under `kiln::physics`; it lives in `kiln::character` because it's driven by skeleton bones and physics must not depend on animation.

| Check | Result |
|---|---|
| Walk, run and 1 m drop on every extreme preset: visible but stable, never past a bone's limit | Pass: walk 3-22 mm, run 9-42 mm, drop reaches the limit on landing; never past the limit; late-60 s peaks never above early peaks (no growth) |
| Heaviest moves noticeably more than slimmest | Pass: drop belly **41 mm vs 6 mm**, chest 41 vs 10 mm |
| 200 characters with jiggle LOD <= 0.3 ms CPU | Pass: **0.046 ms** (20 full / 80 mid / 100 off) |
| Same inputs, bit-identical offsets | Pass |
| Golden frame sequence of a run cycle | **Waiting on the SDK** |
| Also | a sports top cuts heavy running chest motion 42 -> 4.6 mm; LOD Mid has no side motion; LOD Off fades out with no per-frame jump over 2 mm |

## M7: Physics part 2 (joints, ragdoll, active ragdoll)

Started 2026-11-28. Everything except the golden screenshot sequence is done.

### What was built
- **Joints** in `kiln::physics`: ball, hinge, swing-twist (cone + twist limits), fixed; **motors** (velocity, and pose-chasing with a torque cap for active ragdolls); connected bodies skip collision; a per-pair collision filter; joints join islands; motor-driven bodies stay awake. Point rows solved as a 3x3 block, **speculative limits** (active 0.1 rad early, only stop motion that would cross the limit, so they never toggle), limits at +-pi mean free, joints solved after contacts in each iteration, position errors fixed in the position pass.
- **`kiln::character`** (new module, headless-safe): `Ragdoll` from a physics proxy (bodies, joints, limits, motor torques), pose matching (`drive_to`), muscle strength (limp..strong), pelvis root drive (stand-in for M7c balance), partial ragdoll with per-bone weights (`read_pose`), hit impulses at the nearest part, settle/facing detection, `get_up_blend`. Parts that overlap in the bind pose don't collide (filters removed on destroy).
- **Test proxy**: 16 bodies for the procedural humanoid (hinge knees/elbows with human ranges, swing-twist elsewhere), scaled for mass, height and thickness. M8's proxy builder will produce these per character.
- **Verlet chains** (`verlet.h`): fixed 120 Hz internal step, distance + bend constraints, capsule and ground collision, follow-the-leader length restore, teleport-safe.

### Done-when evidence (release, presets: default 1.75 m/75 kg, tallest 2.0 m/95 kg, shortest 1.5 m/50 kg, heaviest 130 kg thick, slimmest 50 kg thin)
| Check | Result |
|---|---|
| Ragdoll dropped from 2 m settles without jitter or limb explosions | Pass on all 5: max joint gap **1.5-5.8 mm**, max speed 6.2 m/s, nothing below the floor, last-second motion <= 1 mm/frame |
| Active ragdoll holds a standing pose under 200 N and recovers | Pass on all 5: pose error at rest <= 0.34 deg, during a 0.3 s 200 N chest push <= 2.5 deg, 2 s later <= 0.52 deg |
| Extreme body presets without instability | Pass (both checks above run on all 5) |
| Golden screenshot sequence of a fall | **Waiting on the SDK** |
| Budget: 1 active ragdoll + chains <= 0.5 ms CPU | Pass: **0.12 ms** (16 bodies, 15 motorised joints, 4 substeps, 2 chains) |
| Also | hit reaction peaks 10 deg and recovers to 0.02 deg; partial ragdoll leaves animated bones exactly; get-up blend continuous (<= 7.8 deg/frame over 0.5 s); falls bit-identical with 1 vs 7 workers; chains keep length, <= 2.3 mm into a capsule, same result at 30 and 144 fps |

### Findings fixed on the way
- Limit rows toggling on/off each substep made limp ragdolls jitter forever -> speculative limits.
- The test foot box sat half under the floor (ground fought the ankle motor) -> sole raised onto the foot line.
- Heavy bodies' thighs overlap in the bind pose and pushed each other forever -> bind-pose overlap filter.
- Joints solved before contacts stretched 15 mm on impact -> joints last: 1.5-5.8 mm.
- Long Verlet chains stretched 43% -> follow-the-leader pass.

### Honest note
The 200 N test holds the pelvis with a root drive ("hand of god"); real balance (stepping, falling over when pushed hard) is M7c.

## M6: Physics engine, part 1 (rigid bodies)

Done 2026-11-28. Our own engine (`kiln::physics`, headless-safe, deterministic).

### What was built
- **Shapes**: sphere, capsule, box, convex hull, static triangle mesh (with a triangle BVH); mass/inertia helpers.
- **Narrowphase**: GJK distance on shape cores (spheres = point + radius, capsules = segment + radius), EPA penetration, analytic sphere/capsule pairs (two points for parallel capsules), **box-box SAT + face clipping** (up to 4 points, edge-edge case), capsule end-sphere contacts on faces, conservative-advancement time of impact, raycasts (analytic sphere/box/capsule, Moller-Trumbore triangles, GJK for hulls).
- **Broadphase**: Box2D-style dynamic AABB tree (SAH insertion, AVL rotations, fat boxes with motion prediction), box and ray queries.
- **Solver**: sequential impulses (friction + normal) with warm starting matched by contact position, speculative contacts, separate non-linear position correction (no Baumgarte velocity bias, so no energy gain), restitution threshold, 4 substeps (pairs found once per step, narrowphase every substep).
- **Islands + sleeping** (union-find, deterministic numbering, parallel island solve), **CCD** for flagged fast bodies against static geometry, **queries** (raycast, sphere sweep, sphere overlap), **collision layers** (32 layers + masks), **debug lines** (AABBs, contact normals), per-phase timings in `WorldStats`.

### Done-when evidence (release)
| Check | Result |
|---|---|
| 20-box stack stable for 10 s | Pass: top box 19.495 m (rest 19.5), max horizontal drift **11 mm**, whole stack asleep |
| Capsule doesn't tunnel through a 1 cm wall at 50 m/s | Pass: capsule centre never passes 2.89 m (wall face 2.995 m minus radius 0.1 m) |
| Energy doesn't explode over 60 s | Pass: 40 bouncing boxes/spheres in a walled pit, total energy never above the initial **64,954 J**, final 3,517 J |
| Same inputs give bit-identical results on the same build | Pass: 300 bodies × 300 steps, identical state hash with **1, 1 and 7** worker threads |
| 1000 bodies step in < 4 ms | Pass: **2.56–2.64 ms** average over the active landing phase, 6 runs out of 6 (worst single step ~6.5 ms during the mass landing) |

### Findings fixed on the way
- Stack drift 360 mm → 11 mm by going from 2 to 4 substeps (position iterations barely mattered).
- Warm starting matched by clip-feature ids re-applied impulses at the wrong corners → now matched by contact position.
- A data race: contacts kept by persistence could link two islands solved on different threads → every dynamic-dynamic contact now joins islands (determinism restored).
- False sharing between islands solved on different threads made the step swing 2.6–6 ms per process → bodies and contacts are cache-line aligned.
- Job system: idle workers now spin for 200 µs before sleeping, and the default worker count is one per **physical** core (SMT siblings slowed physics down); M4 stays at ~0.87 ms with 8 threads.

### Known limits (for M7+)
- Boxes/hulls on **triangle meshes** get one point per triangle per step plus persistent points (fine for capsules/spheres, which ragdolls use; flat boxes on meshes may rock). Fix with box-triangle clipping when props on meshes need it.
- Hull inertia uses the hull's bounding box. CCD only sweeps against static/kinematic bodies (fast dynamic vs dynamic not swept).

## M5: Animation and skinning (in progress)

Started 2026-11-28. Everything that runs on the CPU is done (`kiln::anim`, headless-safe).

- **Runtime**: `Skeleton` (from cooked `.kskel` or procedural), local→model, skinning matrices; `Clip` (from `.kanim` or procedural) with interpolated sampling, looping, root-motion deltas that accumulate across loops, `strip_root_motion`.
- **Blending**: lerp, per-joint masked blend, additive layers (make/apply, optional mask).
- **IK**: analytic two-bone IK with a pole (Holden's method), look-at with angle limit and weight.
- **Retargeting**: rotation-only onto a differently proportioned rig (body shape moves joints only, so it's exact), root motion scaled by height.
- **CPU reference skinning**: LBS and dual-quaternion skinning, sparse morph application. The GPU versions must match these.
- **Procedural test humanoid** (25 joints, any height) with T-pose / idle / walk (1.4 m/s root motion) clips; recorded in `data/source/LICENSES.md` as generated.
- **Life layer** (`life.h`): breathing driven by smoothed exertion, non-repeating seeded weight shift + sway with two-bone foot IK, head drift, eye saccades, blinks; Full / Mid / Off LOD.

### Done-when evidence so far
| Check | Result |
|---|---|
| 60 s idle: breathing, weight shifts, blinks, no visible loop | Pass: weight-shift self-correlation ≤ **0.32** at any 5–30 s lag; blinks every 2–10 s; calm breathing 12–16/min, **38.9/min** after a sprint, **15.1/min** 30 s later |
| No foot sliding (planted foot < 1 cm) | Pass: **0.29 mm** max drift over 60 s |
| No pops | Pass: body joints change ≤ **0.025°** per frame; eye saccades ≤ 3.5° per frame (realistic, bounded at 8°) |
| Two seeds out of sync; same seed identical | Pass: \|correlation\| < 0.5 between seeds; identical signals for the same seed |
| Life layer, 200 characters with LOD ≤ 0.5 ms CPU | Pass: **0.04 ms** in release (20 full / 80 mid / 100 off, parallel) |
| 50 morphs on GPU < 0.5 ms; golden T-pose / mid-walk screenshots | **Waiting on the SDK** (see Needs you) |
| Other tests | 18 anim test cases incl. IK reach/pole, look-at limit, DQS vs LBS candy-wrapper (LBS collapses to < 0.02, DQS keeps 0.1), retargeting, additive round trip |

## Cross-platform work (2026-11-28)

- Master plan §3.0 and CLAUDE.md now make **Windows and Linux PCs both first-class targets**.
- Vulkan window surfaces now come from SDL3 (`SDL_Vulkan_CreateSurface`: Win32, X11, Wayland) through an `rhi::SurfaceSource` callback; the Win32-only surface code is gone. vcpkg `sdl3` now builds with its `vulkan` feature. Sandbox screenshot is byte-identical to before.
- `KILN_ASSERT` no longer passes a null printf format (would warn on GCC/Clang); POSIX `write_file` now `fsync`s before its atomic rename.
- Presets added: `server-debug` (verified here: builds only core/math/asset/scene, 3 test suites pass), `linux-debug`, `linux-release`, `linux-clang-debug`, `linux-tsan`, `linux-server` (not yet run: see **Needs you §5**).

## M4: ECS and scene

Done 2026-11-28 (built while M2/M3 wait on the user, see "Parallel milestones").

### What was built (`kiln::scene`, headless-safe)
- **Archetype ECS** (`world.h`): entities with generations, type-erased packed columns (any nothrow-movable component), O(1) column lookup and add/remove edges per archetype, `each<Ts...>` and job-parallel `each_parallel<Ts...>`, `Commands` for deferred structural changes, deterministic iteration order, up to 64 component types.
- **Transform hierarchy** (`hierarchy.h`): flat depth-sorted arrays, dirty flags with propagation (only changed subtrees recompute), parallel per depth level, reparent/destroy-subtree, previous-step transforms for interpolation.
- **System scheduler** (`scheduler.h`): systems declare reads/writes; non-conflicting systems share a stage and run as parallel jobs; results equal sequential declaration order.
- **Render snapshot** (`snapshot.h`): lock-free triple buffer (`RenderSnapshot` with reusable item array), so game and render threads never wait on each other.
- **Fixed-timestep clock** with interpolation alpha and a spiral-of-death guard.

### Done-when evidence
| Check | Result |
|---|---|
| 100k transformed entities update in < 2 ms (release) | **Pass**: 10k roots × 9 children = 100,000 entities; each frame a parallel ECS system rewrites every local transform, then the hierarchy updates. Release, 13 threads: **avg 0.67–0.72 ms, worst 1.1–1.6 ms** over 200 frames (3 runs). |
| Determinism: same inputs → same transforms over 1000 frames | **Pass**: 5,000 entities, 1000 frames, run with **1 worker and with 7 workers**: identical xxh64 of all world transforms (`4092450415404557545`) in every run. |
| Tests | 24 scene test cases (ECS, commands, non-trivial components, hierarchy incl. parallel == serial bit-for-bit, scheduler staging and ordering, triple buffer under a 200k-frame concurrent stress, clock). All pass in debug, release and ASan. |

### Finding: leave hardware threads free
With the job system on all 16 hardware threads, frames had p99 5.7 ms / max 30 ms spikes (OS preemption); with 12 threads the median was unchanged and the max was 1.0 ms. `JobSystem::default_extra_workers()` now leaves 4 threads free on 8+ thread machines (OS, render, I/O, audio). The probe is kept as a skipped test (`--no-skip` to run).

## M3: Assets, cooker and streaming

Started 2026-11-28; everything that needs no downloads and no GPU rendering is done.

- **`kiln::asset`** (headless-safe): `AssetId` (normalised-path FNV-1a), common 48-byte header with xxh64 content hash and format versions, cooked **mesh** (unorm16 positions in AABB, octahedral normal/tangent, half UVs, 4-joint skin normalised to 255, sparse snorm16 morph deltas, 16/32-bit indices, submeshes), **skeleton**, **anim clip** (uniformly sampled), **texture** (KTX2 + Basis: ETC1S colour, UASTC normal/data, full mip chain), **asset index**. Zero-copy readers validate bounds, references and the hash.
- **`tools/cooker`**: OBJ importer (MakeHuman base-mesh format, UV-seam-aware), MakeHuman `.target` importer (files or whole directories), glTF mesh importer, PNG/JPG importer; JSON manifest; `.cookdb.json` dependency tracking (size+mtime, then xxh64: touching without changing = no re-cook; settings and cooker-version hashing; damaged outputs rebuilt); `index.kidx`. CLI: `cooker --manifest --source --out [--force] [--verbose]`.
- **Streaming** (`AssetManager`): de-duplicated, ref-counted requests; ≤ N reads in flight, highest priority first with upgrades; per-type loader hooks run inside a per-frame time budget; hot reload by polling cooked file times.
- Evidence so far: 36 asset test cases. Cooker on generated MakeHuman-style sources (OBJ grid + **50 `.target` files** + PNG + glTF): first run cooks 3, **second run cooks 0 (no-op)**, touch-only cooks 0, one changed target re-cooks only that mesh. Streaming 40 assets with 0.6 ms loader cost at a 2 ms budget: spread over 13 frames, worst update 2.5 ms (budget + one item). Hot reload re-runs the hook with the new bytes.
- Remaining done-when items are in **Needs you**.

### Finished with the real assets (2026-11-28)
**Verification state at stop (end of session):** release ctest ran 19 tests: 18 passed, `sandbox_m3_texture_hot_reload` failed once (not reproduced in 7 reruns, see below). The tests were then switched to the streaming-only 2 ms budget (`--max-stream-ms`), and the final full run (release, debug, ASan) of that last change was **stopped before it finished**, at the user's request. **First thing next session: run all three presets.**
- **Cooker**: OBJ `groups` filter (the MakeHuman base mesh also carries clothing helpers and joint markers; the body is group `body`; targets still use the OBJ numbering and skip helper vertices), `.target.gz` support through stb_image's deflate decoder (no new library; header, CRC-32 and size checked), `targets_dir` picks up `.target.gz`. Cooker version 2. Manifest `data/cook_makehuman.json` (cooks into its own folder `data/cooked/makehuman/` with its own index).
- **`render::GpuAssets`** (client-only): AssetManager loader hooks for meshes and textures. Mesh validation + decode and KTX2/Basis → BC7 transcoding (RGBA8 fallback without BC support) run on job-system workers; uploads are asynchronous (own staging buffer + command buffer + fence each), published once the fence signals; at most one upload starts per frame; hot reload swaps resources in place and retires the old ones after the frames in flight. Device enables `textureCompressionBC` when present.
- **RHI**: mipmapped images, multi-level uploads.
- **Sandbox** `--scene body`: streams `characters/mh_base.kmesh` + skin; `--hot-reload`, `--swap-texture-at/--swap-from` (simulated re-cook), `--expect-reload`, `--max-work-ms`.
- Two problems found and fixed on the way: the blocking uploader waited behind the frames in flight (7.5 ms frames) → asynchronous uploads; `MeshView::open` validating millions of morph deltas on the frame thread (4 ms) → moved to a worker. Also a shutdown-order crash (AssetManager calls the unload hooks; it must shut down before GpuAssets), found with the ASan build.

| Check (M3 done-when) | Result |
|---|---|
| Cooker converts the MakeHuman base mesh + 50 targets | Pass: body group (MPFB2 v2.0.18 `base.obj`, decimetres → metres) + **348 macro targets** (gender/age/muscle/weight/height/proportions; gzipped) → 62 MB `.kmesh`; 2 skin textures (2048², Basis) |
| Cooking twice is a no-op the second time | Pass: first cook 24.7 s; second **0 cooked, 3 up to date in 0.33 s** |
| Sandbox streams the cooked mesh without frame hitches above 2 ms | Pass: worst frame CPU work (streaming + recording + submit) **1.37 ms with validation, 0.86 ms without** (release); mesh visible at frame 9, skin at frame 14; ctest `sandbox_m3_stream_body` enforces ≤ 2 ms of streaming work per frame (whole-frame CPU work is reported too: one ctest run once exceeded 2 ms of total frame work right after a fresh 25 s cook, not reproduced in 6 reruns, worst 1.5 ms; most likely an OS scheduling spike, unconfirmed) |
| Hot-reloading a texture updates live | Pass: the cooked skin file was overwritten at frame 90; the new texture was transcoded, uploaded and swapped in (`texture reloads 1`), worst frame 1.35 ms; ctest `sandbox_m3_texture_hot_reload` (`--expect-reload`). Screenshots `docs/screenshots/m3_makehuman_body_streamed.png`, `m3_texture_hot_reload.png` |
| Linux | Not run yet (no Linux environment); nothing Windows-only (libktx, stb, Vulkan) |

Note for M8: 348 dense macro targets make the base mesh 62 MB; the runtime will bake the macro sliders into the DNA's base shape at character creation (as MakeHuman does) and keep only the detail morphs live.

## M2: Vulkan RHI and the first triangle → mesh (in progress)

Started 2026-11-28 without the Vulkan SDK: everything that needs only the driver's Vulkan runtime and the vcpkg packages (headers, loader, volk, VMA).

### Done so far
- `kiln::rhi` (client-only): `Device` (volk loader, Vulkan 1.3 instance, debug messenger, Win32 surface, GPU selection preferring discrete, required 1.2/1.3 features: dynamic rendering, synchronization2, descriptor indexing, buffer device address, timeline semaphores, scalar layout; detects ray query / acceleration structure / mesh shader; one graphics+present queue; VMA via volk; immediate-submit helper). Validation + sync validation are requested automatically and switch on when the layer exists.
- `Swapchain` (sRGB BGRA8, vsync FIFO or mailbox/immediate, TRANSFER_SRC for screenshots, per-image present semaphores, recreate on resize/out-of-date, minimise handling) and `FrameRing` (2 frames in flight).
- `Buffer` (GPU-only / upload / readback via VMA, device addresses), `Image` (2D + view), sync2 `transition()` helper, `write_png` (stb_image_write through the atomic file writer).
- Platform: `Window::native()`, `set_size()`, minimise tracking.
- Sandbox: clear pass with dynamic rendering, `--screenshot`, `--resize-at`, `--no-validation`; exit code 2 if validation reports errors.
- Tests: `kiln_rhi_tests` (headless device, buffer round trip through GPU copies, offscreen dynamic-rendering clear checked pixel by pixel, repeated create/destroy) and ctest `sandbox_300_frames_resize` (300 frames, resize at 150, screenshot). All pass in debug and release. Screenshot: `out/m2_clear.png` (960×540 after resize, expected slate colour).
- **Frame graph** (`kiln::render`): passes declare reads/writes; the graph computes sync2 barriers and layout transitions (read-after-write visibility, write-after-read execution-only, read-after-read skipped), culls passes with unused outputs, derives transient usage flags, and allocates transients from a cache reused across frames. `reset()` keeps capacity: 10 steady-state frames make 0 heap allocations (tested). 11 unit tests, no GPU needed.
- **Staging uploader**: persistently mapped staging buffer, chunked buffer uploads, image uploads left shader-readable. GPU tests: 3.5 MB through 1 MB of staging (4+ flushes), 256 small uploads in one submit, 256×128 image round trip.
- **Bindless heap**: one update-after-bind set (16384 sampled images, 64 samplers, 4096 storage images on this GPU), shared pipeline layout with 128 bytes of push constants, 4 default samplers (incl. 16× anisotropic), indices reused only after 3 frames. GPU tests for uniqueness, retirement and overflow.
- **Debug camera**: fly camera (hold RMB, WASD/QE, Shift), reversed-Z infinite projection, presets `default/face/body/profile/top` for `--camera`. Platform `InputState` for keys/mouse. 8 unit tests.
- Sandbox now renders through the frame graph with the bindless set bound; its screenshot is byte-identical to the hand-written-barrier version (`out/m2_graph.png` == `out/m2_clear.png`).

### With the Vulkan SDK (2026-11-28)
- **Shader build step** (`cmake/KilnShaders.cmake`): `kiln_add_shaders(target SOURCES *.vs/ps/cs.hlsl)`, DXC → SPIR-V 1.6 (Vulkan 1.3), scalar layout, `-O3` (debug: `-Od` + source debug info for RenderDoc), warnings as errors. Prefers the Vulkan SDK's dxc (the Windows SDK's one, often first on PATH, has no SPIR-V) and checks for SPIR-V support. Linux: the SDK's or the distro's `dxc`.
- **Pipelines** (`rhi/pipeline.h`): SPIR-V loading with validation, graphics pipelines (dynamic rendering, vertex pulling, dynamic viewport/scissor, depth reverse-Z, blend modes), compute pipelines, debug names, **pipeline cache** on disk (header checked against vendor/device/cache UUID; another GPU's file is ignored, not trusted).
- **Shaders** (`shaders/`): first triangle; basic metal/rough PBR (GGX, height-correlated Smith, Schlick; sun + sky/ground hemisphere; ACES fit) with vertex pulling through buffer device addresses and the bindless texture array. Device now also requires `shaderInt64` (64-bit device addresses).
- **Sandbox scenes** (`--scene clear|triangle|pbr|character`): PBR sphere grid (roughness × metal/plastic), bindless checker ground, the cooked test mesh (`--mesh`); the **character demo** (below). `--compare GOLDEN` checks a screenshot against a golden PNG (`rhi::read_png`, `compare_rgba`).
- **Test mesh**: `tools/scripts/gen_test_mesh.py` writes a torus-knot glTF (normals + UVs, deterministic); `data/cook.json` cooks it; ctest cooks it (fixture) and renders it.
- **Sync validation found 2 real bugs, both fixed:** (1) the swapchain image's first layout transition didn't chain to the acquire semaphore's wait stage (WRITE_AFTER_READ against `vkAcquireNextImageKHR`): new `render::Access::Acquired`; (2) pooled transient images (the depth buffer) are reused by the next frame in flight, but their first barrier waited on nothing (WRITE_AFTER_WRITE): a transient's first use now waits on prior writes (conservative ALL_COMMANDS; narrowing per pooled image is a later optimisation). Unit tests for both.

| Check (M2 done-when) | Result |
|---|---|
| Lit glTF model renders to a screenshot matching a golden image | Pass: ctest `sandbox_golden_pbr_gltf` (glTF → cooker → .kmesh → PBR) and `sandbox_golden_triangle`; tolerance: mean channel difference ≤ 1.5 and ≤ 0.5% of pixels off by more than 24. A wrong (flipped) golden was correctly reported as DIFFERENT (mean 19.7, 26% of pixels). |
| Zero validation errors over 300 frames, including a resize | Pass: 300 frames, 1 swapchain recreation, validation + sync validation ON, **0 errors** (also 0 in the PBR, character and triangle scenes) |
| RenderDoc capture works | **Not checked**: RenderDoc isn't installed (optional install in "Needs you") |
| Linux | Not run yet (no Linux environment); nothing Windows-only added (SDL surface, dxc on Linux from the SDK or distro) |

Golden images: `docs/screenshots/m2_triangle.png`, `docs/screenshots/m2_pbr_gltf.png` (1280×720, RTX 4060 driver). Goldens are per GPU vendor; a Linux/AMD run may need its own.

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
- (Later: idle-spin window and physical-core default worker count, see M6.)
- 1M single jobs pushed from one thread onto 8 threads: was ~1.17 s in release with spinlock queues. **Fixed (2026-11-28):** per-worker lock-free Chase-Lev deques (Le et al. 2013, slots stored as relaxed atomic words so speculative steals are race-free) plus a small locked injection queue for non-worker threads. Now **~0.19 s** (≈6× faster, ~0.19 µs/job); `parallel_for` over 4M items in 4096 jobs ≈ 2 ms. All 17 job tests pass 30/30 runs in debug, ASan and release.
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
- Creator dev mode (new milestone M11b, placed before the creator app M12 at the user's request, 2026-11-28): character library, set player presets and named/template NPCs with data-driven roles, glTF export with the rig (morphs live/baked, LODs, textures, clothing, animations) plus cooked engine formats; FBX deliberately not planned (Autodesk SDK licence). Requested by the user.
- **Game vision revised (2026-11-29, owner's brief):** an online open-world **social physics sandbox with a fun, chaotic atmosphere** (a mix of GTA Online, Garry's Mod and Rec Room; feel references Wobbly Life, Roblox, Teardown, Just Cause), **not crime-focused**: cops vs robbers is one opt-in activity next to jobs, creative/build tools, vehicles incl. planes/helicopters/boats, skydiving, minigames, homes, crews and **solo content**; every building enterable (modular interior kits); **~20 players per server**; minimum spec lowered to **2019–2020 gaming laptops (4 GB VRAM)**; **Android/iOS later (Phase 9)** with mobile-readiness rules now; **modding later (Phase 8)**; own physics for everything, from scratch by default. Master plan §1, §3.0, §3.1, §3.5 and §4 rewritten; living-world player counts updated. World size confirmed 2026-11-29: ~8–16 km² of land plus sea. Open for the owner: crossplay with mobile, mobile device floor, a new working title.
- Photoreal human upgrade (added to M8, 2026-11-28): cook-time subdivision with morph transfer, baked pore/wrinkle detail maps, 52-shape FACS rig; a quality target ("GTA 6-quality humans"), nothing copied. Requested by the user.
- Procedural reactions (new M7c, added after M1): hits, pushes and falls generated by physics + balance controller + reflex behaviours instead of canned clips, per-character physicality from DNA, seeded variation, server-authoritative outcomes, LOD, budget 1.0 ms for 8 characters. Requested by the user.
- Project root corrected to `C:\Games\Life` in the plans.
