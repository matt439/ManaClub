# ManaClub — notes for AI coding agents

## Start here

Read [README.md](README.md), [TODO.md](TODO.md), [docs/architecture.md](docs/architecture.md),
[docs/pack-schema.md](docs/pack-schema.md), [docs/pack-quickstart.md](docs/pack-quickstart.md),
and [docs/deployment.md](docs/deployment.md) before changing code, pack schemas,
or deployment tooling.

ManaClub is a reusable, franchise-neutral **MTG-style Club RPG** built on the
**Labrador** C++20 2D game engine (`external/labrador`). It is designed
**portrait-first** (`288x512` exact 9:16 baseline virtual canvas, adaptive
height up to **`288x640`** on tall mobile screens, 256-color pixel-art
aesthetic) for **mobile web** (Emscripten / WebGL2 + Web Audio) and **desktop**.

## Strict public-repo IP boundary

This repository is intended to be **public-safe**.

- Never add third-party franchise names, characters, lore, art, audio, or
  trademarked pack IDs to any tracked file in `ManaClub`.
- The only built-in content pack in this repo is the original `content/packs/demo/`.
- Private franchise packs live in a sibling repository (for example,
  `../my-packs`) and are wired locally through the **gitignored**
  `CMakeUserPresets.json` (`MANACLUB_EXTRA_PACKS_DIR`, `MANACLUB_ACTIVE_PACK`,
  `MANACLUB_BUNDLE_ONLY_ACTIVE`). Do **not** put private paths or pack IDs in
  the tracked `CMakePresets.json`.
- Do **not** add a private pack repo as a Git submodule here (`.gitmodules`
  must only reference `external/labrador`).
- Always keep engine/game logic pack-agnostic: if a pack mechanic tempts you to
  hardcode a franchise name or card ID in C++, add a reusable generic primitive
  in `rules/` instead.

## Architecture and dependency walls

```text
rules/ (ManaClubRules)         — zero engine deps (labrador_settings only); internal headers in rules/internal/
  ▲
world/ (ManaClubWorld)         — links ManaClubRules, zero engine deps
  ▲
game/  (ManaClubPackLoader)    — links ManaClubWorld + LabradorEngine (pack_loader, save_io v7, resume_io v2)
  ▲
game/  (ManaClubCore)          — SessionModel, audio, assets, UI input/theme, card_renderer, duel_layout/hud/target_flow, VFX
  ▲
game/  (ManaClub executable)   — portrait UI states, platform_transfer, PostFxController, run_app(), WebGL2 shell
```

Standalone headless CLIs (native builds, `if(NOT EMSCRIPTEN)`):
- `ManaClubPackValidator` (`tools/pack_validator.cpp`) — schema, slug, `lint_pack()`, `art/*.json`, `lodepng` `<=256`-color PNG, and `audio/*.ogg` validator.
- `ManaClubBalanceTool` (`tools/balance_sim.cpp`) — deterministic AI-vs-AI round-robin balance simulator.

Rules:
- **Nothing in `rules/` or `world/` may include `engine/` headers.** Keep the
  simulation and campaign model headless and testable in milliseconds via `ctest`.
- **Data over code, no scripting language:** JSON packs compose C++ effect
  primitives, triggers, and filters. Never embed a homemade scripting language
  or free-form English rules parser in JSON.
- **Engine changes belong in Labrador**, not in `external/labrador`. If an
  engine API gap blocks ManaClub, record it and report/fix it upstream in Labrador.
- **Explicit source lists:** list every new `.cpp` in its owning `CMakeLists.txt`
  (no `file(GLOB)` for C++ sources).
- **Includes from repo root:** e.g. `#include "rules/mana.h"`,
  `#include "world/pack.h"`, `#include "game/pack_loader.h"`,
  `#include "engine/app/run_app.h"`.

## Code conventions

Follow Labrador's style (`external/labrador/docs/design/CONVENTIONS.md`):
- `#pragma once`, `PascalCase` types, `snake_case` functions/vars/enumerators,
  trailing underscore for private members, bare-noun accessors, `SCREAMING_SNAKE`
  macros only.
- Compile cleanly under `labrador_strict_warnings` (`/W4 /WX` on MSVC,
  `-Wall -Wextra -Wpedantic -Werror` on Clang).
- `update()` mutates; `draw()` is `const` through all callees.
- Validate all external JSON with `reject_unknown_keys(...)` and fail loudly
  with clear messages naming the file, field, and offending ID.

## Mobile-web and portrait asset rules

- Logical virtual canvas is **`288x512`** baseline, scaling adaptively up to
  **`288x640`** on tall mobile viewports, rendered with `TextureFilter::point`
  and scale-matched HiDPI TrueType fonts (`1x`–`4x`).
- **Use PNG textures, not `.dds`/S3TC** — mobile GPUs and WebGL2 browsers often
  lack desktop block compression. Every pack/PWA PNG must contain **`<= 256`
  unique RGBA colors**.
- **Use `truetype_font` load-time baking** (`.ttf` + `.json`), not BC2 `.spritefont`.
- **No reliance on mobile soft keyboards** — Labrador's text input does not summon
  phone keyboards; use on-screen letter pickers, preset names, or the DOM paste
  modal (`platform_transfer.*`).
- **Web Audio unlocks on the first tap/click** — trigger music/SFX only after a
  user gesture in browser builds, and handle Safari `interrupted` recovery.

## Build, test, and validate

Run from Visual Studio's x64 Native Tools Command Prompt (`vcvars64.bat`) with
`VCPKG_ROOT` set (and `EMSDK` set for `wasm-*` presets).

**`CMakePresets.json` (tracked)** contains only public `demo`-pack presets
(`x64-debug-null`, `x64-debug`, `x64-release`, `linux-*`, `macos-*`,
`wasm-debug`, `wasm-release`, plus shader-tool presets `linux-debug-materials`,
`linux-release-materials`, `macos-debug-materials`, `macos-release-materials`,
`wasm-debug-materials`, `wasm-release-materials`). **`CMakeUserPresets.json` (gitignored)** defines
optional local presets that attach external packs (such as
`x64-debug-null-packs` and `x64-debug-packs`).

```text
# Public baseline (demo pack only, headless null backends)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Pack validation & balance simulation
out/build/x64-debug-null/ManaClubPackValidator.exe --pack content/packs/demo --strict
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --games 4 --tier veteran

# Public baseline (D3D11 desktop window + smoke test)
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug --output-on-failure

# Local private packs (defined in gitignored CMakeUserPresets.json)
cmake --preset x64-debug-null-packs
cmake --build --preset x64-debug-null-packs
ctest --preset x64-debug-null-packs --output-on-failure

cmake --preset x64-debug-packs
cmake --build --preset x64-debug-packs
ctest --preset x64-debug-packs --output-on-failure

# WebAssembly (Emscripten / WebGL2) & CDP E2E tests (Node.js 22+)
cmake --preset wasm-release
cmake --build --preset wasm-release --target ManaClub_web_dist
node tools/web_e2e_smoke.mjs            # fast smoke test
node tools/web_e2e_smoke.mjs --full-e2e # campaign, IDBFS reload, offline PWA, touch-drag & modal checks
```

`ManaClubPackLoaderTests` validates `content/packs/demo` and, whenever
`MANACLUB_EXTRA_PACKS_DIR` is configured, automatically loads and validates every
external pack directory containing `pack.json`.

## Pre-commit public-IP & asset checks

- Keep work on a local branch when accumulating changes; commit validated work
  locally without waiting for a separate commit request.
- Push or open a PR only when explicitly asked.
- Before committing, check `git status` to ensure `CMakeUserPresets.json`,
  `.cloudflare/`, and `out/` remain ignored, and run
  `python tools/audit_public_repo.py` (also run by `.github/workflows/ci.yml`)
  to verify that:
  1. `CMakeUserPresets.json` is not tracked.
  2. `.gitmodules` only references `external/labrador`.
  3. `content/packs/` contains only `demo/`.
  4. Zero tracked files reference private pack paths/IDs or match any optional
     repository-level `IP_BOUNDARY_REGEX` CI secret.
  5. Every tracked PNG under `content/packs/demo/art/` and `game/web/icons/`
     contains `<= 256` unique colors.
