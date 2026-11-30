# Sub-plan 01b: photoreal upgrade (characters first)

Status: **draft, waiting for the user's approval** (written 2026-11-30). It expands the "photoreal
human upgrade" item of sub-plan 01 (M8a) and the open M9/M10 rendering tasks into an ordered list.
The user asked for a quality target like the newest open-world and spy-action games (quality bar only:
nothing is copied from any game).

## Honest scope

Those games are made by teams of hundreds, with scanned humans, offline-groomed strand hair, cloth
simulated and authored by artists, and renderers tuned for years. Kiln can get **close in close-up
character shots** on Recommended hardware, with procedural/CC0 inputs and the features below. It will
not match them on the 4 GB minimum laptop or on phones. Those get the same look with less detail
(LODs, half-resolution effects, cards instead of strands). The hard limits are **inputs, not code**:
scanned skin detail, real groomed hair and authored clothes. Each step below says which input it
needs and where that input comes from (procedural now, CC0 or user-supplied later in the same slot).

Every feature has a quality tier: **Low** (minimum laptop, 4 GB VRAM, and the future mobile profile),
**High** (dev machine / Mainstream), **Ultra** (Recommended+). Low must stay inside master plan §3.2.
Desktop-only GPU features stay optional with a fallback (§3.0).

## Order (each step is a task: build, test, screenshot, commit)

| # | Step | What it adds | Low tier | Cost target (1440p, dev machine) |
|---|---|---|---|---|
| 1 | **Hair in the shadow map** (done 2026-11-30) | alpha-tested hair, brow and lash shadow depth | same | < 0.1 ms |
| 2 | **Depth prepass + contact shadows** | screen-space ray march along the key light (16 steps) for the small shadows the shadow map misses: under the nose, lips, eyelids, between garment and skin | 8 steps, half res | < 0.3 ms |
| 3 | **TAA** (with velocity from skinning: previous-frame skinned positions) | removes the shimmer on hair cards, strap edges and fabric normal maps; needed by 4 and 5 | on (or FXAA fallback on mobile) | < 0.4 ms |
| 4 | **Separable screen-space SSS for skin** (diffuse in its own target, 2 blur passes guided by depth, kernel from the skin profile) | the soft red bleed that makes skin read as skin instead of wax; replaces the per-channel wrap | half res | < 0.6 ms |
| 5 | **Baked detail maps** (cooker): procedural pore/micro-wrinkle normal + cavity tiles per body region, blended by a region mask; same slots later take CC0 scan-derived maps | close-up skin detail | 512² tiles | memory: ≤ 16 MB |
| 6 | **Cook-time subdivision** of the body (Loop, about 4× vertices) with morph and weight transfer; LOD chain from the subdivided mesh | smooth silhouettes (shoulders, jaw, fingers); garments get the extra density for free | LOD1 = base mesh | LOD0 within the "Player character LOD0" budget |
| 7 | **Ambient occlusion** (GTAO at half res) + specular occlusion | grounding (armpits, between fingers, under garments) | quarter res or off | < 0.5 ms |
| 8 | **Eye upgrade**: refractive cornea + iris parallax, tear line, eye occlusion | eyes that look wet and deep | parallax only | < 0.1 ms |
| 9 | **Cloth detail**: procedural fold normal maps at elbows, knees, waist (driven by joint angles), stitched hems and seams | clothes read as sewn fabric | same | < 0.1 ms |
| 10 | **Strand hair (Ultra)**: guides → strands, deep-opacity shadows; cards stay the Low/High path | hair close to offline grooms | cards | < 3 ms (M10 budget) |

Also: FACS face rig + wrinkle maps (sub-plan 01 M8a), after step 6.

## Street tests (docs/living-world.md)

These are rendering features: they don't change behaviour, but crowds must keep their budget. Every
step has a perf scenario with 8 characters on screen at 1080p, so "Characters (players + peds) ≤ 2 ms"
on the minimum tier is checked with the Low settings.

## Done when (whole upgrade)

- Golden close-ups (face, torso, full body) under the 3 lighting presets, base vs upgraded side by
  side, reviewed and approved by the user.
- Face close-up < 4 ms GPU at 1440p on the dev machine (M9 budget) with every High feature on.
- Low tier: 8 characters at 1080p (720p internal) inside the 2 ms character budget, measured on the
  dev machine with a GPU clock cap as a stand-in until a real 4 GB laptop is available (record the gap).
- Debug runs with validation and sync validation: 0 errors. Builds on MSVC and GCC/Clang.
