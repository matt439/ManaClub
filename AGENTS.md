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
- The only built-in content pack in this repo is the original `content/packs/demo/`
  (192 cards [188 collectible, 4 tokens], 37 decks, 6 clubs / 18 NPCs [16
  regular + 2 secret challengers, 13 `ClubProp` lore props, 1 Champion
  `EmblemDef`], 9 boosters, 32 verified puzzles [29 lethal, 3 survive], 5
  quests, 5 bounties, 5 achievements, 1 rival arc / 3 stages, optional
  `tutorial.json` [14 hints], 11 cosmetics, 1 singleton cube).
- Private franchise packs live in a sibling repository (for example,
  `../my-packs`) and are wired locally through the **gitignored**
  `CMakeUserPresets.json` (`MANACLUB_EXTRA_PACKS_DIR`, `MANACLUB_ACTIVE_PACK`,
  `MANACLUB_BUNDLE_ONLY_ACTIVE`), or at runtime via `--packs-dir`,
  `MANACLUB_PACKS_DIR`, or `<user_save_directory("ManaClub")>/packs/`. Do **not**
  put private paths or pack IDs in the tracked `CMakePresets.json`.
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
game/  (ManaClubPackLoader)    — json_codec.h, pack_loader, save_io v9, resume_io v4 (split TUs)
  ▲
game/  (ManaClubCore)          — SessionModel, desktop_prefs (prefs.json), diagnostics_log,
                                 zip_import, audio, assets, UI input/theme, card_renderer,
                                 duel_layout/hud/modals/target_flow, overworld, VFX
  ▲
game/  (ManaClub executable)   — 18 portrait UI states (incl. PackSelectState), cross-platform
                                 platform_transfer, PostFxController, golden_capture,
                                 strict-CSP WebGL2 shell
```

Standalone headless CLIs (native builds, `if(NOT EMSCRIPTEN)`):
- `ManaClubPackValidator` (`tools/pack_validator.cpp`) — schema, slug, `lint_pack()`, `art/*.json`, `lodepng` `<=256`-color PNG, and `audio/*.ogg` validator.
- `ManaClubBalanceTool` (`tools/balance_sim.cpp`) — deterministic multithreaded AI-vs-AI balance simulator (`--mode constructed|limited|puzzles`, `--modifiers`, `--limited-format`, `--pods`, `--puzzle-max-nodes`, `--threads`, `--out`, `--html`, `--baseline`, CI gate flags returning exit code `2`).

Milestone status: **19/19 P2 items are complete** across Milestones 11A and 11B
(18/18 ManaClub-native items + upstream Labrador P2 item `(4,0)` via submodule
update to `8ec05a67`).

Build hygiene & regression guards:
- `cmake/check_layer_includes.cmake` (`manaclub_check_layer_includes` / CTest `ManaClubLayerIncludeWall`) enforces one-way layer includes and forbids `rules/internal/` outside `rules/`.
- Layered PCH (`MANACLUB_ENABLE_PCH`, auto-off under clang-tidy), `MANACLUB_USE_CCACHE` (`sccache`/`ccache`), `MANACLUB_ENABLE_CLANG_TIDY` (`.clang-tidy`), `manaclub_format_check` (`.clang-format`), and deterministic builds (`SOURCE_DATE_EPOCH`, `-ffile-prefix-map` / `/d1trimfile` / `/Brepro`).
- `game/golden_capture.*` registers `ManaClubGoldenTests` on non-null native builds (`--golden-check` / `--golden-update` / `--golden-dir` / `--golden-report`) alongside `node tools/web_e2e_smoke.mjs --golden`.

Rules:
- **Nothing in `rules/` or `world/` may include `engine/` headers.** Keep the
  simulation and campaign model headless and testable in milliseconds via `ctest`.
- **Data over code, no scripting language:** JSON packs compose C++ effect
  primitives, triggers, and closed `PredicateMetric` filters. Never embed a
  homemade scripting language or free-form English rules parser in JSON.
- **Engine changes belong in Labrador**, not in `external/labrador`.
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
  `-Wall -Wextra -Wpedantic -Werror -Wshadow` on Clang/AppleClang/Emscripten,
  and `-Wshadow=local` on GCC).
- `update()` mutates; `draw()` is `const` through all callees.
- Validate all external JSON with `reject_unknown_keys(...)` (via
  `game/json_codec.h` where applicable) and fail loudly naming file, field, and
  offending ID.

## Mobile-web, CSP & portrait asset rules

- Logical virtual canvas is **`288x512`** baseline, scaling adaptively up to
  **`288x640`** on tall mobile viewports (`ScalingMode::integer_pixel` or
  `aspect_fit`), rendered with `TextureFilter::point` and scale-matched HiDPI
  UTF-8 TrueType fonts (`1x`–`4x`, 102 supported glyphs from `ui_mono.ttf`:
  `[32,126]`, `160`, `168`, `176`, `184`, `305`, and `‘’`, with ASCII
  punctuation fallback via `normalize_ui_punctuation()`).
- **Use 8-bit paletted PNG textures (`<= 256` unique RGBA colors, mode `'P'`
  with `tRNS` for transparency), not `.dds`/S3TC.** Generate/verify demo assets
  with `python -m tools.demo_assets` (`--verify-only`).
- **Use `truetype_font` load-time baking** (`.ttf` + `.json`), not BC2 `.spritefont`.
- **Strict CSP & ARIA accessibility in `game/web/`:** keep styles and scripts
  in external `shell.css` / `shell.js` with zero inline scripts, inline styles,
  or inline event handlers; preserve `#mc-aria-polite` / `#mc-aria-assertive`
  live regions (`window.ManaClubBridge.announce`), the `#mc-modal` keyboard
  focus trap, and `#mc-modal-textarea` `maxlength="8192"` aligned with
  `world::max_deck_code_length`.
- **No reliance on mobile soft keyboards** — use on-screen letter pickers,
  preset names, or the DOM paste modal (`platform_transfer.*`).
- **Web Audio unlocks on the first tap/click** — trigger music/SFX only after a
  user gesture in browser builds, handle Safari `interrupted` recovery, and
  respect split `sfx_muted`/`music_muted` and transient `set_focus_muted(bool)`.
- **Persistence files** in `<user_save_directory("ManaClub")>`: `save_<pack_id>.json`
  (schema v9 + `.bak`), `resume_<pack_id>.json` (schema v4 + `.bak`),
  `active_pack.json`, `prefs.json` + `.bak` (`game/desktop_prefs.*`),
  `logs/manaclub.log` + `.1` (`game/diagnostics_log.*`), and optional
  `imports/` for desktop `.zip` pack import (`game/zip_import.*`).

## Build, test, and validate

Run from Visual Studio's x64 Native Tools Command Prompt (`vcvars64.bat`) with
`VCPKG_ROOT` set (and `EMSDK` set for `wasm-*` presets).

```text
# Public baseline (demo pack only, headless null backends)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Pack validation, asset check, balance simulation & puzzle solver gate
out/build/x64-debug-null/ManaClubPackValidator.exe --pack content/packs/demo --strict
python -m tools.demo_assets --verify-only
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --games 4 --tier veteran --html out/balance.html
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --mode puzzles --puzzle-max-nodes 10000

# Public baseline (D3D11 desktop window, smoke test & ManaClubGoldenTests)
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug --output-on-failure

# Local private packs (defined in gitignored CMakeUserPresets.json)
cmake --preset x64-debug-null-packs
cmake --build --preset x64-debug-null-packs
ctest --preset x64-debug-null-packs --output-on-failure

# WebAssembly (Emscripten / WebGL2) & CDP E2E tests (Node.js 22+)
cmake --preset wasm-release
cmake --build --preset wasm-release --target ManaClub_web_dist
node tools/web_e2e_smoke.mjs            # fast smoke test
node tools/web_e2e_smoke.mjs --full-e2e # CSP, splash, campaign, IDBFS, offline PWA, touch-drag, zip-import UI & modal checks
node tools/web_e2e_smoke.mjs --golden   # compare WebGL2 288x512 TitleState against desktop golden PNG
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
  to verify:
  1. `CMakeUserPresets.json` is not tracked.
  2. `.gitmodules` only references `external/labrador`.
  3. `content/packs/` contains only `demo/`.
  4. Zero tracked files reference private pack paths/IDs or match any optional
     `IP_BOUNDARY_REGEX` CI secret.
  5. Every tracked PNG under `content/packs/demo/art/` and `game/web/icons/`
     contains `<= 256` unique colors.
