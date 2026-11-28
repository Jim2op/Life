# STATUS

Progress log for the Kiln engine + "Getaway". The current sub-plan is **`docs/plans/01-engine-and-character-creator.md`**.

| Milestone | State |
|---|---|
| M0: Toolchain and skeleton project | In progress |
| M1–M13 | Not started |

## Environment

- Windows 11, Visual Studio 18 (2026) Community with MSVC, CMake 4.4.3, Ninja (bundled with VS), Git 2.55.
- vcpkg: the copy bundled with Visual Studio (`<VS>\VC\vcpkg`), manifest mode, baseline pinned in `vcpkg-configuration.json`.
- Vulkan SDK: **not installed yet**. Needed before M2.

## M0: Toolchain and skeleton project

Started 2026-11-28.

### Plan changes recorded before M0
- Body slider catalogue (dev-only sliders; players shape by dragging regions + presets, inZOI as the UX reference). Accessories: glasses, head coverings (hijab), prosthetics, piercings and earrings. These are in sub-plan 01 §4 and M8/M11/M12, approved by the user.
- Project root corrected to `C:\Games\Life` in the plans.
