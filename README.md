# Life — "Getaway" on the Kiln engine

An online cops-vs-robbers open-world game with GTA-style mechanics, built on **Kiln**, a custom C++20/Vulkan engine.

Status (2026-11-29): **M0–M4 and M6 done**; M2 done except a RenderDoc check; M5, M7, M7b and M7c pass all their numeric checks, with some golden screenshots left. M8 (rig builder + character DNA) is next. Details in `STATUS.md`, one-page summary in `docs/CHECKLIST.md`, and how the engine is put together in `engine/README.md`.

## Where things are

| Path | What it is |
|---|---|
| `CLAUDE.md` | Rules for Claude Code (read first) |
| `docs/master-plan.md` | **Master plan**: game vision, architecture, PC specs, optimisation budgets, roadmap |
| `docs/plans/` | Detailed sub-plans, one per phase (`01-engine-and-character-creator.md`, …) |
| `docs/living-world.md` | Cross-phase requirements for NPCs, reactions and the reactive city |
| `STATUS.md` | Progress log (created at Milestone 0) |
| `engine/` | Kiln engine modules |
| `gameplay/` | Game rules shared by client and server |
| `apps/` | Executables: sandbox, creator, client, server |
| `tools/` | Asset cooker, rig builder, world builder, perf reports |
| `shaders/` | HLSL shaders |
| `data/` | Source assets, specs, gameplay definitions, cooked output |
| `tests/` | Unit, golden-image, perf and physics tests |

Each folder has its own `README.md` explaining what belongs in it.

Targets: **Windows and Linux PCs** (both first-class), plus a headless dedicated server.

## Build (Windows)

From a normal PowerShell, load the Visual Studio developer environment once per session, then:

```powershell
. .\tools\scripts\dev-shell.ps1
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure
```

The first configure builds all vcpkg dependencies (about 8 minutes). Later configures reuse the vcpkg binary cache.

Presets: `debug`, `release`, `relwithdebinfo`, `asan` (debug + MSVC AddressSanitizer), `server-debug` (headless: no window/GPU code).

## Build (Linux)

Needs GCC 13+ or Clang 17+, CMake 3.28+, Ninja, a vcpkg checkout (`VCPKG_ROOT` set), a Vulkan driver, and the packages vcpkg needs to build SDL3 on Linux. On Ubuntu/Debian:

```sh
sudo apt install build-essential ninja-build cmake pkg-config clang   libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxtst-dev   libwayland-dev libxkbcommon-dev wayland-protocols libegl1-mesa-dev libdbus-1-dev libudev-dev
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug --output-on-failure
```

Other Linux presets: `linux-release`, `linux-clang-debug`, `linux-tsan` (Clang ThreadSanitizer), `linux-server` (headless).
