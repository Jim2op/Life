# CLAUDE.md: Kiln engine + "Getaway" (working title: online open-world physics sandbox)

Read these before doing anything:
1. `docs/master-plan.md`: the master plan (game vision, architecture, **optimisation budgets**, phase order). It wins over everything else.
2. The current sub-plan in `docs/plans/` (find which one in STATUS.md).
3. `STATUS.md`: progress log. Create it at M0 if it's missing.
4. `docs/living-world.md`: cross-phase requirements for NPCs, reactions and the reactive city. Its golden rules apply to every NPC, world or gameplay feature, and phase sub-plans must include its street tests.

## How to work
- Milestones may run in parallel where their dependencies allow (the user removed the one-at-a-time rule on 2026-11-29). STATUS.md shows what's in progress.
- Don't start a milestone or phase until the user asks you to.
- Break the milestone into tasks. Write tests first where practical. Commit after each task that builds and passes its tests.
- A milestone is done only when every "Done when" item passes. Record the evidence (test counts, timings, screenshot paths) in STATUS.md.
- Never mark something done that you didn't verify. If a check fails, say so in STATUS.md.
- Respect the budgets in docs/master-plan.md §3. A new system ships with a Tracy zone and, where it applies, a perf scenario.
- **Windows and Linux PCs are both first-class targets** (master plan §3.0), down to 2019–2020 gaming laptops (4 GB VRAM). Every change must build on MSVC and GCC/Clang; no Windows-only code without a working Linux path next to it. Record any Linux gap in STATUS.md.
- **Android and iOS come later (Phase 9), but follow the mobile-readiness rules in master plan §3.0 now:** desktop-only GPU features stay optional with fallbacks, textures stay KTX2/Basis, platform code stays in `engine/platform`, and no new dependency may rule out mobile.
- Code under `engine/` and `gameplay/` must build for the headless server, with no rhi/render/audio/UI dependencies, unless the module is client-only.
- At the review gates (sub-plan 01: M9, M10, M12), send the screenshots to the user and wait for approval.
- Before a phase starts, write its sub-plan in `docs/plans/` and get the user's approval.

## Build and test
```
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure
```
Visual check: `build/debug/apps/<app>/<app>.exe --frames 120 --screenshot out/shot.png --camera face`, then read the PNG.

## Rules
- C++20. No exceptions and no RTTI in engine runtime code. Use `Handle<T>`, not raw pointers, across systems.
- Third-party libraries: only those listed in `docs/plans/01-engine-and-character-creator.md` §1. Ask the user before adding any other.
- Assets: only CC0/permissive assets. Never download assets with unclear licences.
- **Always record every asset's source** in `data/source/LICENSES.md`, in the same commit that adds the asset. That covers downloaded, user-supplied, **and** procedurally generated or hand-made-in-code assets. One row each: asset path, origin (URL, "user-supplied", or the generator tool + seed/params), author, licence, date added. No row means the asset doesn't ship.
- Original IP only: no names, logos, maps or vehicles copied from existing games or real brands.
- Vulkan validation and sync validation stay on in debug. Zero validation errors is a hard requirement.
- No general heap allocations per frame on hot paths after warm-up.
- Physics and character building must be deterministic. Don't use unordered iteration or uninitialized memory in those paths.
- Never trust the client: the server validates all economy and gameplay results.
- Don't change the skeleton spec or the DNA schema without bumping the version and adding a migration.
- Keep the files in each module focused. Public headers go in `engine/<module>/include/kiln/<module>/`.
