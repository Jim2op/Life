# Sub-plan 02: AI skin pipeline (face presets + skin detail library)

> **Status: written 2026-11-29, waiting for the user's approval. Nothing in this plan has started.** Per `CLAUDE.md`, no stage below starts (and nothing is downloaded, installed or called) until the user approves this sub-plan, and each download/install then needs its own explicit OK (§3.2).
>
> Source: the user's "AI Skin Pipeline Spec" (2026-11-29), imported and corrected to match this project. The master plan (`docs/master-plan.md`) and sub-plan 01 (`docs/plans/01-engine-and-character-creator.md`) win over this file where they conflict.
>
> This plan **supports Phase 1** (sub-plan 01: M8, M9, M12, M13). It's not a new phase. Naming note: the master plan reserves `02-networking.md` for Phase 2, so two files would start with `02`. See open question Q5.

**Audience:** Claude Code (builder) and the project owner.
**Goal:** turn AI-generated portraits of **invented people** into game-ready, de-lit skin data for the character creator, plus a shared, mostly procedural skin-detail library. Everything is made by scripts Claude Code writes, runs on the dev machine (RTX 4060 laptop, 8 GB VRAM), and goes through our own cooker into the engine. Quality target: next-gen open-world realistic humans (master plan §3.4b). Nothing is copied from any game.

---

## Changes from the original spec

| # | Original spec said | This plan says | Why |
|---|---|---|---|
| 1 | Bake the macro normal, cavity and thickness from "the MPFB high-res mesh" | There's no MPFB high-res mesh. The MPFB2 v2.0.18 base mesh has ~14k body vertices (19,158 in `base.obj` including helper geometry). The detail level comes from **M8's cook-time subdivision with morph transfer (~55k vertices)** in our own cooker, and the bakes come from that subdivided mesh | Matches the M8 "Photoreal human upgrade". Note: subdividing adds smoothness, not detail, so a macro-normal bake from it is close to flat. The useful bakes are **cavity/AO and thickness**. Pores and wrinkles come from Pipeline B |
| 2 | Hand-made BC7/BC5 files; 16-bit PNG/EXR masters | Every runtime texture goes through **`tools/cooker`** (KTX2 + Basis Universal: ETC1S for colour, UASTC for normal/data), and `render::GpuAssets` transcodes it to **BC7** at load time (RGBA8 when the GPU has no BC). Two-channel BC5 normals, 16-bit input and EXR are **new cooker work** (§2.1) | The cooker is the one path into the engine (sub-plan 01 §1, M3). Today it reads 8-bit RGBA only and builds mips in sRGB space without renormalising normals |
| 3 | Head albedo at 4096² "on the shared MPFB UV layout" | MakeHuman's default UV packs the **whole body into one 0–1 square**, so the face gets a small part of it. A 4K face needs a **head UV tile** (head + neck in their own tile, body in another, seam hidden at the neck). That's a mesh/UV change in the M8 cooker, with a cooked-mesh format version bump | Without it, a "4K head albedo" puts well under 1K of texels on the face |
| 4 | Its own tone lookup table, overlay library and runtime blending | Tone and overlays **feed the M9 GPU skin compositor** (melanin/hemoglobin albedo model + freckles, moles, scars, tattoos, makeup, ageing, already planned there). The tone LUT and overlays are compositor inputs, not a separate system | One skin system. M9 already owns compositing into cached render targets |
| 5 | 12 wrinkle masks driven by "each expression blendshape" | Wrinkle masks are driven by **M8's FACS rig (52 ARKit-named shapes)**. §5.3 maps each mask to FACS names | The FACS rig is planned in M8 and the wrinkle maps in M9 |
| 6 | Face preset = MPFB head morph weights (JSON) | A face preset is **character DNA**: values in M8's **face slider catalogue** (`CharacterDNA.face`) plus skin parameters, plus a reference to its albedo asset. The fit solves catalogue values through our shape solver, not raw MPFB morphs. Any new DNA field needs a **schema version bump and a migration** (`CLAUDE.md` rule) | DNA is the canonical character data (sub-plan 01 §4). Raw morph weights would bypass the realism clamp and break if the catalogue changes |
| 7 | A root `skin/` folder with `out/{face_id}/` outputs | Tooling in **`tools/skin/`**. Sources and 8K masters in **`data/source/skin/`** (git-ignored, with a SHA-256 manifest, like `data/source/makehuman/`). Spec cards and approvals tracked in `data/specs/skin/`. Cooked outputs through a cook manifest (`data/cook_skin.json`) into `data/cooked/skin/` | Canonical repo layout (master plan §2) |
| 8 | Spec cards in YAML | Spec cards in **JSON** | The project uses JSON everywhere (yyjson in the engine); Python's standard library reads JSON, not YAML |
| 9 | Licences listed in a table, sources linked | Every licence is marked **"verify at download time against the official model card"**, for model code **and weights**. Every shipped file gets a row in `data/source/LICENSES.md`, written from the per-file manifest. AI-generated content may need a **store disclosure** (e.g. Steam) | Licences change and third-party summaries can be wrong. `CLAUDE.md`: no row, no ship |
| 10 | "Setup Claude Code runs": install ComfyUI, models, Blender, etc. | Each download/install needs the user's **explicit OK** with name, source and size. Linux-compatible tools only. fal.ai sends data to an external service, so it needs approval, and `FAL_KEY` never enters the repo. These are **tools, not engine libraries**: sub-plan 01 §1's library table doesn't cover them, and none of them links into `engine/` or `tools/cooker` | Project rules (`CLAUDE.md`, master plan §3.0) |
| 11 | Milestones S0–S4 stand alone | S0–S4 are **placed relative to M8/M9** (§9). S1 needs the M9 skin shader to judge results; A3/A4 need M8 (DNA, face catalogue, subdivision, head UV tile). Only S0 setup and the UV-independent procedural parts can start early, and only after approval | The pipeline's results can only be judged in our renderer |
| 12 | Portrait albedo keeps whatever the photo has | **Eyebrows, eyelashes and stubble are removed from the albedo** (inpainted to skin). Brows and lashes are separate meshes/grooms (M10), and stubble is M10's texture layer. The eye region is masked out (M9 eye shader) | Otherwise brows and stubble render twice |
| 13 | 3 shared body bases by tone (light, medium, deep) | The tone model already sets body colour, so body bases are **tone-neutral variation maps**, split by sex and age, not by tone (open question Q8) | Three tone bases would conflict with the melanin/hemoglobin model |
| 14 | Contact-sheet turntables rendered somewhere unspecified | Turntables render in **our engine** (`--dna --camera --screenshot`) under the M9 lighting presets (studio, daylight, night street) | QA must judge the real shader, not Blender's |
| 15 | Outputs can be "regenerated" | AI generation **isn't bit-reproducible** across GPUs, drivers or library versions. The approved 8K masters are the source of truth and must be **archived** (open question Q6). Procedural outputs are bit-exact from seed + pinned versions | `CLAUDE.md`: deterministic character building; the cooker needs stable inputs |
| 16 | Fit and projection only in Blender + MPFB2 | Landmark fit uses **our shape solver** (exported face-catalogue morph basis). Cavity/thickness bakes are **cooker work** (M8 already plans "the cooker bakes"). Blender is optional, for UV projection and debugging (open question Q7) | Keeps results consistent with runtime and deterministic. Avoids depending on the MPFB2 add-on's (GPL) modifier system |
| 17 | Qwen-Image-Edit "local (quantized)" on 8 GB | Qwen-Image-Edit is a large model (on the order of 20B parameters; **check at S0**). Even 4-bit may not fit 8 GB and need CPU offload (slow). S0 measures it, and the fallback is fal.ai (with approval) or klein 4B edits | Hardware fact (master plan §5: RTX 4060 laptop, 8 GB) |

---

## 1. Scope and outputs

The pipeline produces **face presets** (an invented person's face shape + skin) and a **shared skin-detail library**. Faces are generated by AI; detail maps are generated by script; nothing is photo-scanned.

**In scope**
- Per face preset: a **de-lit head albedo** (4K runtime, 8K master) on the **head UV tile** (change 3), storing only local variation (change 4, §6.1), and a **face preset file**: DNA face-catalogue values, skin parameters (melanin, hemoglobin, olive shift, age) and the albedo asset id (change 6).
- Shared detail maps: pore tiles by face zone, region masks (roughness, SSS strength, cavity, thickness), wrinkle normals + masks.
- Skin-tone data (tone LUT) and an overlay library, both **inputs to the M9 skin compositor**.
- Body skin: tone-neutral body variation maps (change 13), toned at run time by the compositor, with a neck blend mask to the head tile.
- Automatic QA, a per-file manifest (model, version, workflow hash, prompt, seed, params, licence, check results), and generated `LICENSES.md` rows.

**Out of scope:** the skin shader and compositor themselves (M9), eyes (M9), hair, brows, lashes and stubble (M10), clothing (M11), creator UI (M12), and the subdivision/head-UV/bake work in the cooker (M8, listed in §2.1 as dependencies).

**v1 target:** 40 approved face presets covering ages 18–80, the full melanin range, and male, female and (if Q4 says yes) androgynous faces (`sex` is a continuous 0–1 DNA value, so androgynous faces need no new code).

---

## 2. Texture set

Only the **albedo is unique per face**. Everything else is shared and driven by parameters, so 40 faces cost roughly 40 albedo maps plus one shared set.

| Map | Per face or shared | Runtime resolution | Source → cooked (cooker `kind`) | Made by |
|---|---|---|---|---|
| Head albedo (de-lit, local variation) | Per face | 4096² on the head tile | 8K 16-bit PNG → KTX2 ETC1S/UASTC `color` → BC7 | Pipeline A |
| Face preset | Per face | — | JSON (DNA face + skin values + albedo id) | Pipeline A (A3) |
| Body variation (tone-neutral) | Shared, few bases (Q8) | 4096² on the body tile | `color` → BC7 | Pipeline A (A7) + C |
| Cavity/AO, thickness | Shared | 2048²–4096² | baked by the cooker from the M8 subdivided mesh, `data` | Cooker (M8) |
| Micro pore normal tiles | Shared, 6 zones | 1024², tiled 20–40× | `normal` (RG; BC5 once §2.1 lands, BC7 until then) | Pipeline B |
| Region masks | Shared | 2048² | R roughness, G SSS strength, B cavity, A thickness, `data` → BC7 | Pipeline B + cooker bakes |
| Wrinkle normals | Shared, 3 maps | 2048² | `normal` | Pipeline B |
| Wrinkle masks | Shared | 2048² | 12 masks packed in 3 RGBA `data` textures | Pipeline B |
| Age wrinkles | Shared | 2048² | `normal` + `data` mask, blended by DNA `skin.age` in the compositor | Pipeline B |
| Tone LUT | Shared | small 2D table | `data` (or a JSON table the compositor uploads) | Pipeline C |
| Overlays | Shared library | 2048² | RGBA `color` (+ `normal` for scars) | Pipeline C |

Source masters stay at **8K, 16-bit PNG** in `data/source/skin/` so later upscaling or re-baking never starts from compressed files. EXR is only needed if a stage really needs float range (Q9).

**Memory check (master plan §3.5, VRAM ≤ 7 GB on minimum spec):** a 4K BC7 albedo with mips is about 21 MB per unique face, and an 8K one about 85 MB. Unique albedos load only for close characters (LOD0/LOD1). Crowds use M13's baked atlases at lower resolution. M13's per-character GPU memory report covers this.

### 2.1 Cooker and engine work this plan needs (owned by M8/M9, listed here so it isn't forgotten)
1. **Head UV tile** (M8): split head + neck into their own UV tile at cook time, hide the seam at the neck, keep morph transfer and subdivision intact; bump the cooked mesh version.
2. **Subdivided-mesh bakes** (M8): cavity/AO and thickness (ray-cast through the mesh: ears and nostrils are thin) from the ~55k-vertex mesh into the head/body tiles.
3. **16-bit PNG input** (cooker): stb_image already reads 16-bit PNG (`stbi_load_16`), so no new library. EXR would need a new library (e.g. tinyexr), which isn't in sub-plan 01 §1, so it needs the user's OK (Q9).
4. **Two-channel normals** (cooker + `GpuAssets`): cook RG normal maps (UASTC) and transcode to **BC5** (libktx supports a BC5 target), with Z rebuilt in the shader. A new `TextureKind` or flag means bumping the texture format version.
5. **Correct mips** (cooker): build colour mips in linear space (today the box filter averages sRGB values), and renormalise normal-map mips (or use a Toksvig-style roughness adjustment).
6. **Per-asset quality settings** in the cook manifest (Basis quality/level per texture), so albedo can use UASTC when ETC1S shows banding.
7. **Compositor inputs** (M9): tone LUT, local-variation albedo, overlay layers with "above SSS" / "within SSS" flags, wrinkle normals + masks driven by FACS weights, age map.

---

## 3. Tools, models and licences

### 3.1 What we use

**Every licence below is a claim from the original spec and must be verified at download time against the official model card or repository, for the code and for the weights separately.** If the official licence isn't Apache-2.0, MIT or BSD (or is "non-commercial", "research only", or adds use restrictions), that model isn't used and its outputs don't ship.

| Tool | Job | Runs | Licence (to verify at download) | Output ships? |
|---|---|---|---|---|
| FLUX.2 klein 4B | Portraits, skin close-ups, overlay designs, edits | Local (ComfyUI) or fal.ai (Q3) | Apache 2.0 (claimed): **verify at download time against the official model card** | Yes |
| Qwen-Image-Edit | Same-identity side views, cleanup edits | Local (quantized, if it fits: change 17) or online | Apache 2.0 (claimed): **verify at download time against the official model card** | Yes |
| Z-Image | Backup generator | Local or online | Apache 2.0 (claimed): **verify at download time against the official model card** | Yes |
| MediaPipe Face Landmarker | 478 facial landmarks for fitting and alignment | Local | Apache 2.0 (claimed, library and `.task` model): **verify at download time against the official model card** | No (data only) |
| Real-ESRGAN | 2–4× upscaling | Local | BSD-3 (claimed for the code; **the weights' licence must be checked separately**): **verify at download time against the official model card** | Yes |
| ComfyUI | Runs the image models; scripts call its HTTP API | Local | GPL-3.0 | Tool only, never vendored. Every custom node has its own licence: check each one |
| Blender (headless), optional | UV projection, debugging (change 16) | Local | GPL tool. MPFB2 add-on is GPL code (we only ever fetched MPFB **data**, CC0) | Tool only |
| Python + NumPy, SciPy, OpenCV | De-lighting, map derivation, QA | Local | BSD / Apache-2.0 (OpenCV 4.5+): verify at install | Our code |
| PyTorch (if Real-ESRGAN runs on it) | Upscaler runtime | Local | BSD-style: verify at install | Tool only |
| fal.ai client (optional) | Online backend | External service | verify at install | Tool only |
| ~~FLUX.2 dev / klein 9B~~ | — | — | Non-commercial | **Not used** |
| ~~Ubisoft CHORD~~ | — | — | Research-only | **Not used** |

These are **tools, not engine libraries**. Sub-plan 01 §1's library table governs code linked into the engine, the apps and `tools/cooker`, and it doesn't apply here. Nothing in this table may be linked into `engine/`, `gameplay/`, `apps/` or `tools/cooker`. Any new C++ library the cooker would need (EXR, BC5 helpers beyond libktx) still goes through the §1 rule and needs the user's OK.

**AI output and ownership:** a model's licence covers the model, not necessarily the legal status of its outputs, and the law on AI-generated content is still settling. We record generated files as "our own (AI-generated)" with the model and licence in the row, and treat this as a known risk (§10).

**Store disclosure:** stores may require disclosing AI-generated content. Steam's content survey, for example, asks about pre-generated AI content. Record it now. Phase 7 (launch readiness) checks each store's current rules.

### 3.2 Approval rules
- **Every download or install needs the user's explicit OK in chat first**, stating the name, the official source URL and the size: ComfyUI (and each custom node), each set of model weights (klein 4B, Qwen-Image-Edit, Z-Image, Real-ESRGAN, MediaPipe Face Landmarker `.task`), Blender, the Python packages (a pinned `tools/skin/requirements.txt`; PyTorch with CUDA is several GB), the fal.ai client and the optional Blender MCP server. One approval covers one item.
- **Linux-compatible tools only** (master plan §3.0, Windows and Linux both first-class). ComfyUI, Blender, PyTorch, OpenCV, MediaPipe (Linux x64) and Real-ESRGAN all run on Linux. Every script is plain Python run with `python -I`, uses `pathlib`/UTF-8 paths, and has no Windows-only calls. Until a Linux environment exists (STATUS "Needs you" §5) the Linux path is untested; record that gap in STATUS.md.
- **fal.ai is an external service.** Using it sends prompts and images to a third party, so it needs the user's approval (and a budget, Q3) before the first call. `FAL_KEY` lives only in the user's environment. It's never written to a file in the repo, a log, a manifest or a commit. Prompts never contain personal data. The default backend is `local`.
- Downloaded files are untrusted: each goes into its own new folder under `data/source/skin/` (or a tools cache), its SHA-256 goes in the manifest, and scripts take paths as arguments rather than running from inside a download.
- The optional **Blender MCP server** is for interactive debugging only and needs its own approval. Production stays in headless scripts.

### 3.3 Hardware
RTX 4060 laptop, 8 GB VRAM. One model loaded at a time, quantized. S0 measures time per image and peak VRAM for each model and records them in STATUS.md. If local generation is too slow for big batches, the same scripts switch to `--backend fal` (only after approval).

---

## 4. Pipeline A: AI face to de-lit albedo + face preset

**The hard part isn't generating a face; it's removing the light that's baked into the photo.** So we control the lighting at generation time, then clean up what's left with scripts.

### A1. Generate the identity (front view)
Prompt template, filled from a spec card (`data/specs/skin/faces/<id>.json`: age, sex, ancestry, build, features, target melanin):

```text
studio passport-style photograph of a {age}-year-old {sex} with {ancestry} features,
{face_shape} face, {notable_features}, neutral expression, mouth closed, eyes open looking at camera,
hair fully pulled back under a skin-tone wig cap, clean-shaven, no makeup, no jewelry, no glasses,
flat even diffuse lighting from all sides, no shadows, no specular highlights, matte skin,
visible natural skin texture, pores, fine lines, slight asymmetry, natural imperfections,
pure mid-grey background, 85mm lens, sharp focus, 2048x2048
```

Negative / avoid: beauty retouching, airbrushed skin, rim light, dramatic shadows, makeup, smiling, stubble, beard.

**Likeness safety (required):** prompts never contain a real person's name, a celebrity, a public figure or "looks like …". Prompt + seed + model are stored for every image. Generate 20 candidates per card; automatic filters drop failed landmarks, closed eyes and strong shadows; the user picks one. No automated check can prove a face doesn't resemble a real person, so the user's pick is also the likeness check: reject anything that looks like someone recognisable.

### A2. Make consistent side views
The edit model takes the chosen front image and makes left/right three-quarter views (±45°) and left/right profiles (±90°) ("same person, same lighting, rotate head to {angle}"). A face-similarity check (landmark ratios) rejects views that drift from the identity.

### A3. Fit the face → DNA
1. Detect the 478 MediaPipe landmarks in every view.
2. **Landmark → vertex map** (authored once, tracked in `data/specs/skin/landmark_map.json`): which base-mesh vertex (or barycentric point) each used landmark corresponds to.
3. Solve the **M8 face slider catalogue values** (DNA `face` keys, each −1..1) plus `sex`/age macro values by regularised least squares, so the projected landmarks of the shaped head match the image landmarks (front view weighted most). The solver uses the **exported morph basis of the face catalogue** and applies the M8 realism clamp, so the result is a valid DNA. Also solve the camera pose for each view.
4. Output: a **face preset file** (`data/specs/skin/presets/<id>.json`: DNA face block, skin values, albedo asset id), camera per view and the fit error.
5. Ear and neck: neck shape is a body slider (neck length/thickness), so presets don't set it. Whether presets fit the ears is Q1.

**DNA contract:** a face preset is applied by writing DNA values. If a preset needs a field DNA doesn't have (e.g. `skin.faceAlbedo: <asset id>`), it's added in M8. If M8's schema 1 has already shipped by then, that's a **schema version bump + `migrate_v1_to_v2()`**, as `CLAUDE.md` requires. The dev-only slider panel (M12) and the M11b character library can show and save presets like any other DNA.

### A4. Project into UV space
1. Render each view's projection onto the fitted, **subdivided** head (M8) into the **head UV tile**: our own rasteriser script, or Blender headless (Q7).
2. Weight each pixel by how directly that view faces the surface, with a falloff near silhouettes.
3. Blend views with seam-aware (Poisson) blending.
4. Fill what no view covers (back of head, under the chin, inside the ears) from a neutral template skin.
5. **Remove brows, lashes and stubble** (inpaint to skin) and mask out the eye region (change 12).

### A5. De-light
1. **Shading estimate:** render the fitted head under the uniform lighting we prompted for and divide out the remaining smooth low-frequency shading.
2. **Frequency split:** keep the high frequencies (pores, freckles); flatten the low frequencies to the neutral tone, so the map stores **local variation only** (freckles, redness, veins, under-eye darkening). The compositor supplies the base tone (§6.1).
3. **Highlight removal:** detect bright, low-saturation spots and inpaint them.
4. **Leftover cleanup:** an edit-model pass on the UV texture ("remove shadows and highlights, keep skin detail"), only inside masks the QA flags.

### A6. Upscale and finish
Real-ESRGAN to the 8K master → move pore-scale detail out of the albedo into the detail normals (Pipeline B) → colour-calibrate (see QA) → write the 16-bit master to `data/source/skin/faces/<id>/` with its manifest → on approval, add a cook-manifest entry (`data/cook_skin.json`) and let **the cooker** produce the 4K runtime texture.

### A7. Body
The same process with a front and back full-body generation in a plain fitted bodysuit, but only to make a few **tone-neutral body variation bases** (Q8). Body tone comes from the compositor's tone model, and a neck blend mask matches the head tile to the body tile.

---

## 5. Pipeline B: detail maps

**Detail is shared and mostly procedural.** That keeps it consistent across faces and frees us from relying on AI for anything structural. Procedural generators are deterministic: seeded NumPy `Generator(PCG64)` with pinned package versions, so the same seed gives the same bytes on Windows and Linux.

### B1. Micro pore normal tiles (6 zones)
Zones: forehead, nose, cheeks, chin/lips area, neck, body. Each tile is 1024², seamless, used as a tiled normal map.
1. **Procedural base (main path):** sparse noise for pore positions (zone-specific density and size), each pore stamped as a small depression, plus fine lines from stretched anisotropic noise along the skin's tension directions.
2. **AI assist (optional):** macro close-ups ("extreme macro photograph of human {zone} skin, flat lighting, pores") with klein 4B, made tileable (offset + inpaint the seams), luminance → height with a high-pass filter, blended with the procedural base.
3. Height → normal with a Sobel filter at a per-zone strength.

These tiles don't depend on any UV layout, so they can be built early (§9).

### B2. Region masks (on the head and body UV tiles, made once)
- **Roughness:** oily T-zone and nose lower; cheeks medium; lips smooth and slightly wet; body higher.
- **SSS strength:** highest at ears, nose tip, lips and eyelids; lower on forehead and scalp.
- **Cavity:** the cooker bake from the subdivided mesh (curvature + AO).
- **Thickness:** the cooker bake (ray-cast through the mesh) for transmission.
- Roughness and SSS are hand-tuned by placing control points in UV space (`data/specs/skin/mask_points.json`), then smoothed by script; stored at 2048². They wait for the M8 head UV tile.

### B3. Wrinkle maps
- **3 normal maps:** (1) forehead raise, (2) brow furrow + squint + nose, (3) lower face: smile lines, nasolabial folds, lips, chin and neck.
- Made by procedurally sculpting wrinkle curves (guided by anatomy line drawings we create) as height on the **subdivided head** in UV space, then converting to normals. No Blender needed.
- **12 region masks**, so each FACS shape drives only its own wrinkles. Mask weight = the clamped maximum of its FACS drivers (starting values, tuned with the M9 review). It's computed per character per frame on the CPU (12 floats, no allocations) and passed to the skin shader.
- **Age wrinkles** are a separate static map, blended in by DNA `skin.age` in the compositor.

| Mask | Region | FACS drivers (ARKit names, M8 rig) | Normal map |
|---|---|---|---|
| 1 | Forehead, centre | `browInnerUp` | 1 |
| 2 | Forehead, left | `browOuterUpLeft`, `browInnerUp` × 0.5 | 1 |
| 3 | Forehead, right | `browOuterUpRight`, `browInnerUp` × 0.5 | 1 |
| 4 | Glabella (furrow) | `browDownLeft`, `browDownRight` | 2 |
| 5 | Crow's feet, left | `eyeSquintLeft`, `cheekSquintLeft` | 2 |
| 6 | Crow's feet, right | `eyeSquintRight`, `cheekSquintRight` | 2 |
| 7 | Nose bridge ("bunny lines") | `noseSneerLeft`, `noseSneerRight` | 2 |
| 8 | Nasolabial, left | `mouthSmileLeft`, `mouthUpperUpLeft`, `noseSneerLeft` × 0.5 | 3 |
| 9 | Nasolabial, right | `mouthSmileRight`, `mouthUpperUpRight`, `noseSneerRight` × 0.5 | 3 |
| 10 | Lip lines (perioral) | `mouthPucker`, `mouthFunnel` | 3 |
| 11 | Chin (mentalis) | `mouthShrugLower` | 3 |
| 12 | Neck (platysma) | `mouthStretchLeft`, `mouthStretchRight` | 3 |

---

## 6. Pipeline C: tone model and overlays (inputs to the M9 skin compositor)

**Skin colour is a model, not a texture.** The M9 compositor owns the runtime model. This pipeline produces its data.

### C1. Tone LUT
- Parameters: DNA `skin.melanin` (0–1, light → deep) and `skin.hemoglobin` (0–1, pale → flushed), already in the DNA, plus a small **yellow/olive shift**. If the olive shift isn't in M8's DNA v1, it's a new field (version bump + migration if v1 has shipped).
- A 2D lookup table (melanin × hemoglobin → linear RGB base albedo), built from a simple two-layer skin reflectance model and checked against plausible skin-albedo ranges. The LUT script is pure math, so it can be written early. Calibration (tone sweep, no hue artifacts: the M9 done-when) happens in the M9 renderer.
- Runtime (compositor): base colour from the LUT × the face's local-variation albedo.
- **Flush map** (cheeks, nose, ears, knuckles): scales hemoglobin for warmth, cold, exertion and embarrassment. A compositor input.

### C2. Overlays (shared library, 2048² RGBA; DNA `overlays` list)

| Category | v1 count | How it's made |
|---|---|---|
| Freckles | 6 patterns | Procedural (clustered noise, sun-exposure mask); amount from DNA `skin.freckles` |
| Moles / beauty marks | 10 | Procedural stamps, placed by the user |
| Scars | 8 | AI-generated designs → cleaned masks + matching normal |
| Under-eye / ageing spots | 4 | Procedural, driven by age |
| Makeup | 12 looks (foundation, blush, liner, lipstick, shadow) | AI-generated looks in UV space → colour + alpha masks; tinted at runtime |
| Tattoos | 20 designs | AI-generated flat designs → cleaned → placed in UV space; slight blur and fade under SSS. Original designs only: no logos, brand marks or copied art |

**Stubble shadow** moves to **M10** (stubble is an M10 texture layer, driven by the beard follicle map there).

**Layering contract for the compositor:** makeup sits **above** the SSS (reads as on the skin); tattoos, freckles and moles sit **within** it (read as under the skin). Each overlay's cook entry carries that flag.

---

## 7. QA and acceptance

A face preset ships only when it **passes every automatic check and the user approves its turntable**. Thresholds are starting values to tune after the first 10 faces.

| Check | Measures | Starting threshold |
|---|---|---|
| Landmark fit | Mean error between fitted-head and image landmarks | ≤ 1.5% of face width |
| Identity drift | Landmark-ratio distance between front and side views | Below a tuned limit; else regenerate the view |
| Seam visibility | Colour difference across UV seams, view blend borders and the head/body tile seam at the neck | ΔE ≤ 2 |
| Leftover shading | Low-frequency variation after de-lighting (left vs right cheek, forehead vs chin) | ≤ 5% luminance difference |
| Highlights | Pixels flagged bright + low-saturation | ≤ 0.1% of skin area |
| Albedo range | Composited albedo inside a physically plausible band for its melanin value | Outliers ≤ 0.5% |
| Coverage | Share of the head tile filled from template skin instead of a view | Face 0%; whole head ≤ 35% |
| Detail sharpness | High-frequency energy in pore regions after upscaling | Above a minimum (catches over-smoothed "AI skin") |
| No brows/stubble in albedo | Dark hair-like structure in brow and beard regions after A4.5 | Below a tuned limit |
| Valid DNA | The preset loads, passes the M8 clamp and builds without NaNs or inverted triangles | Required |
| Likeness safety | Prompt has no real names or "looks like" phrases; prompt + seed + model stored; user confirms no recognisable likeness | Required |
| Licence record | Every file has a manifest entry and a `LICENSES.md` row | Required (no row, no ship) |

**Human review:** a contact sheet per batch, rendered **by our engine** (`--dna <preset> --camera face/profile --screenshot`), shows for each face a turntable under the M9 lighting presets (studio, daylight, night street), the albedo and the check results. The user approves or rejects in `data/specs/skin/approvals.json` (tracked). Rejected faces are regenerated with a new seed.

---

## 8. Repo layout, commands and records

```
tools/skin/                      # pipeline tooling (Python, run with python -I)
  README.md                      # how to run; rules point back to this plan and CLAUDE.md
  requirements.txt               # pinned versions + hashes (installed only after approval)
  skin.py                        # CLI entry: face | batch | detail | overlays | tone-lut | qa | approve
  comfy/workflows/*.json         # ComfyUI API-format workflows (generate, edit, upscale)
  stages/  a1_generate.py a2_views.py a3_fit.py a4_project.py a5_delight.py a6_finish.py
           b_detail.py c_tone_lut.py c_overlays.py
  blender/                       # optional headless bpy scripts (projection, turntable debug)
  qa/  checks.py contact_sheet.py
  fetch_skin_tools.py            # fetches approved weights/tools, verifies SHA-256
data/specs/skin/                 # tracked, small: faces/*.json spec cards, presets/*.json,
                                 # landmark_map.json, mask_points.json, approvals.json
data/source/skin/                # git-ignored: weights cache, candidates, 8K 16-bit masters,
                                 # per-file manifest.json + MANIFEST.sha256
data/cook_skin.json              # cook manifest: approved masters → data/cooked/skin/
```

`/data/source/skin/` is added to `.gitignore` in S0 (like `/data/source/makehuman/`).

**Commands**
- `python -I tools/skin/skin.py face --spec data/specs/skin/faces/f017.json [--backend local|fal]`: runs A1–A6 for one face and stops for the user's pick after A1.
- `... batch --specs data/specs/skin/faces/ --n 20`: overnight batch ending with a contact sheet.
- `... detail` / `... overlays` / `... tone-lut`: build the shared library.
- `... qa --face f017` and `... approve f017`: checks + sign-off. Approval adds the face's entries to `data/cook_skin.json`, writes its `LICENSES.md` rows, and records the approval date. The cooker then produces the runtime files.

**Per-file manifest** (`data/source/skin/**/manifest.json`): generator (model + exact version/checkpoint hash, or our script + git commit), workflow hash, prompt and negative prompt, seed, parameters, backend (local/fal), licence (as verified at download), source file SHA-256, check results, approval date.

**`LICENSES.md` rows** are written from the manifest, one row per shipped file: path, `generated: <model + version> via tools/skin/<stage>, prompt "<…>", seed <n>, params <…>` (or `generated: tools/skin/<script> seed <n>` for procedural maps), author "Kiln project (Claude Code), AI-generated with <model>", licence, date. A downloaded tool or weight that never ships still gets a row in a "Tools (not shipped)" table, so its source and licence are on record.

---

## 9. Milestones and placement

Order rule: S-milestones follow the gates below. **Nothing starts before the user approves this sub-plan**, and running any S-stage in parallel with an M-milestone is an exception to "one milestone at a time" that the user has to grant (Q10).

| Stage | Needs first | Can start | Exit (done when) |
|---|---|---|---|
| **S0 Setup** | Plan approval; each download/install approved (§3.2) | Early (alongside M8) | Tools installed and smoke-tested (one klein 4B image through the ComfyUI HTTP API; one MediaPipe landmark run; one Real-ESRGAN upscale); VRAM/time per model recorded; `.gitignore`, manifest and `LICENSES.md` writer working; Linux gap recorded |
| **S0b Early procedural** | S0 Python env (NumPy/SciPy only) | Early (alongside M8) | B1 procedural pore tiles (6 zones, seamless, bit-identical from seed), C1 tone LUT math, wrinkle-curve generator on paper UVs. Unit tests for seamlessness and determinism |
| **S1 Shared detail** | M8 (subdivision, head UV tile, bakes, FACS rig) + M9 skin shader and compositor | After M8, during M9 | Pore tiles, region masks, tone LUT and wrinkle maps on the **template-skin head in our renderer**: a template head that already looks like skin under the 3 lighting presets; melanin sweep with no hue artifacts. Can feed the M9 review-gate screenshots |
| **S2 First AI face** | S1; M8 DNA + face catalogue + shape solver | After S1 | A1–A6 by hand-run stages on one face: passes every QA check, survives the turntable, loads as a valid DNA preset, user approves |
| **S3 Automate** | S2 | After S2 | `face` and `batch` run end to end; thresholds tuned on 10 faces |
| **S4 Library** | S3 | Before M12's review gate | 40 approved faces, the body bases, wrinkle maps, overlays v1, all cooked and on record in `LICENSES.md`. M12's region presets and M13's NPC generator can use them |

---

## 10. Risks

| Risk | Mitigation |
|---|---|
| A model's licence is wrong or changes | Verify at download time against the official model card; record the exact version and licence text in the manifest; never use a model whose official card isn't permissive |
| AI-generated faces resemble real people | No names or "looks like" prompts; stored prompt + seed; user review of every pick |
| AI output legal status / store rules | Record generator per file; store disclosure checked in Phase 7 |
| Baked lighting survives de-lighting | Controlled lighting at generation, QA checks, review under 3 lighting presets in our renderer |
| "AI skin" looks plastic | Pores live in procedural normals, not the albedo; detail-sharpness check |
| Masters can't be regenerated bit-for-bit | Archive approved masters (Q6); SHA-256 manifest |
| 8 GB VRAM too small for the edit model | Measure in S0; offload, fal.ai (approved) or klein 4B edits |
| Linux untested | Plain Python, cross-platform tools; record the gap until a Linux environment exists |

---

## Open questions

**Settled by the existing plans**
- **Q1 Should face presets also drive ear and neck shape?** *Partly settled.* Neck shape is a **body** slider (neck length, neck thickness in `body_sliders.json`), so face presets don't set it. **Still open:** whether presets fit the ears. The ears are only visible in the profile views, and their keys depend on M8's face catalogue.
- **Q4 Androgynous / non-binary preset set in v1?** *Partly settled.* DNA `sex` is a continuous 0–1 blend, so androgynous faces work with no new code. **Still open:** whether v1's 40 faces include a dedicated set, and how many.

**Open for the user**
- **Q2 Is 4K head albedo enough, or 8K for close-up photo mode?** Facts: 8K masters are kept anyway, so this can change later without regenerating. A 4K BC7 face is ~21 MB of VRAM and an 8K one ~85 MB (VRAM budget ≤ 7 GB on minimum spec). Suggestion: 4K runtime now, 8K as an optional photo-mode stream later.
- **Q3 Local-only, or a small fal.ai budget for big batches?** Any fal.ai use sends prompts/images to an external service and needs your approval and a budget cap.
- **Q5 File name:** the master plan reserves `02-networking.md` for Phase 2. Keep this file as `02-ai-skin-pipeline.md` (and renumber networking later), or rename this one (e.g. `01b-ai-skin-pipeline.md`)?
- **Q6 Where do the 8K masters get archived?** About 40 faces × a few hundred MB of 16-bit PNG, plus candidates: likely 10–20 GB, git-ignored, and not bit-reproducible. An external drive or a private cloud bucket you choose?
- **Q7 UV projection:** our own rasteriser script (deterministic, no Blender install) or Blender headless? Suggestion: our own script, with Blender optional for debugging.
- **Q8 Body bases:** tone-neutral bases split by sex and age (suggested: 4, young/old × male/female) instead of the spec's 3 tone bases?
- **Q9 EXR:** needed? 16-bit PNG covers albedo and height masters with no new library. EXR means adding a library (e.g. tinyexr) to the cooker, which needs your OK.
- **Q10 Parallel work:** may S0/S0b run alongside M8 (an exception to "one milestone at a time", like the M2 exception already in STATUS.md), or should the pipeline wait until M8 is done?

---

## Sources (from the original spec; not re-checked, verify each at download time)
- FLUX.2 klein 4B (licence claim): https://vercel.com/ai-gateway/models/flux-2-klein-4b
- FLUX.2 klein launch and licences: https://venturebeat.com/technology/black-forest-labs-launches-open-source-flux-2-klein-to-generate-ai-images-in
- Open image model licence matrix: https://invideo.io/blog/open-source-image-models-licenses/
- fal.ai FLUX.2 klein 4B: https://fal.ai/models/fal-ai/flux-2/klein/4b/llms.txt
- ComfyUI API overview: https://docs.comfy.org/development/comfy-api/overview.md
- Ubisoft CHORD licence: https://huggingface.co/Ubisoft/ubisoft-laforge-chord/blob/main/README.md
- Blender MCP: https://github.com/ahujasid/blender-mcp
- MPFB on Blender Extensions: https://extensions.blender.org/add-ons/mpfb/

These are secondary sources (a gateway listing, news, a blog). The licence check must use each model's **official** model card or repository instead.
