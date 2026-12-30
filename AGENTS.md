# ManaClub — notes for AI coding agents

## Start here

Read [README.md](README.md), [TODO.md](TODO.md), [docs/architecture.md](docs/architecture.md),
and [docs/pack-schema.md](docs/pack-schema.md) before changing code or pack schemas.

ManaClub is a reusable, franchise-neutral **MTG-style Club RPG** built on the
**Labrador** C++20 2D game engine (`external/labrador`). It is designed
**portrait-first** (`288x512` exact 9:16 virtual canvas, 256-color pixel-art
aesthetic) for **mobile web** (Emscripten / WebGL2 + Web Audio) and **desktop**.

## Strict public-repo IP boundary

This repository is intended to be **public-safe**.

- Never add third-party franchise names, characters, lore, art, audio, or
  trademarked pack IDs to any tracked file in `ManaClub`.
- The only built-in content pack in this repo is the original `content/packs/demo/`.
- Private franchise packs live in a sibling repository (`../ManaClub-Packs`)
  and are wired locally through the **gitignored** `CMakeUserPresets.json`
  (`MANACLUB_EXTRA_PACKS_DIR`, `MANACLUB_ACTIVE_PACK`, `MANACLUB_BUNDLE_ONLY_ACTIVE`).
- Do **not** add a private pack repo as a Git submodule here (`.gitmodules`
  would leak its name/URL and break public clones).
- Always keep engine/game logic pack-agnostic: if a pack mechanic tempts you to
  hardcode a franchise name or card ID in C++, add a reusable generic primitive
  in `rules/` instead.

## Architecture and dependency walls

```text
rules/ (ManaClubRules)         — zero engine deps (labrador_settings only)
  ▲
world/ (ManaClubWorld)         — links ManaClubRules, zero engine deps
  ▲
game/  (ManaClubPackLoader)    — links ManaClubWorld + LabradorEngine
  ▲
game/  (ManaClub executable)   — portrait UI, states, run_app(), WebGL2 shell
```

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

- Logical virtual canvas is **`288x512`** (9:16 portrait), rendered with
  `TextureFilter::point`.
- **Use PNG textures, not `.dds`/S3TC** — mobile GPUs and WebGL2 browsers often
  lack desktop block compression.
- **Use `truetype_font` load-time baking** (`.ttf` + `.json`), not BC2 `.spritefont`.
- **No reliance on mobile soft keyboards** — Labrador's text input does not summon
  phone keyboards; use on-screen letter pickers or preset names.
- **Web Audio unlocks on the first tap/click** — trigger music/SFX only after a
  user gesture in browser builds.

## Build and test

Run from Visual Studio's x64 Native Tools Command Prompt (`vcvars64.bat`) with
`VCPKG_ROOT` set (and `EMSDK` set for `wasm-*` presets):

```text
# Public baseline (demo pack only, headless null backends)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Public baseline (D3D11 desktop window + smoke test)
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug --output-on-failure

# Local private packs (configured in gitignored CMakeUserPresets.json)
cmake --preset x64-debug-null-packs
cmake --build --preset x64-debug-null-packs
ctest --preset x64-debug-null-packs --output-on-failure

cmake --preset x64-debug-packs
cmake --build --preset x64-debug-packs
ctest --preset x64-debug-packs --output-on-failure

# WebAssembly (Emscripten / WebGL2)
cmake --preset wasm-debug
cmake --build --preset wasm-debug
```

`ManaClubPackLoaderTests` validates `content/packs/demo` and, whenever
`MANACLUB_EXTRA_PACKS_DIR` is configured, automatically loads and validates every
external pack directory containing `pack.json`.

## Git workflow

- Keep work on a local branch when accumulating changes; commit validated work
  locally without waiting for a separate commit request.
- Push or open a PR only when explicitly asked.
- Before committing, check `git status` to ensure `CMakeUserPresets.json` and
  `out/` remain ignored, and verify no third-party franchise data leaked into
  tracked files.
