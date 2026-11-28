# STATUS

Progress log for the Kiln engine + "Getaway". The current sub-plan is **`docs/plans/01-engine-and-character-creator.md`**.

| Milestone | State |
|---|---|
| M0: Toolchain and skeleton project | **Done** (2026-11-28) |
| M1: Core and math | Next |
| M2–M13 | Not started |

## Environment

- Windows 11, Visual Studio 18 (2026) Community with MSVC, CMake 4.4.3, Ninja (bundled with VS), Git 2.55.
- vcpkg: the copy bundled with Visual Studio (`<VS>\VC\vcpkg`), manifest mode, baseline pinned in `vcpkg-configuration.json`.
- Vulkan SDK: **not installed yet**. Needed before M2.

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
- Project root corrected to `C:\Games\Life` in the plans.
