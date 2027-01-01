# ManaClub

A reusable, franchise-neutral **MTG-style Club RPG** built on the
[Labrador](https://github.com/matt439/Labrador) C++20 2D game engine.

- **Portrait-first (`288x512`–`288x640`):** designed for comfortable one-handed
  mobile web play with adaptive tall-screen height, `TextureFilter::point`,
  `integer_pixel`/`aspect_fit` scaling, and scale-matched HiDPI UTF-8 fonts.
- **256-color retro aesthetic:** pack-defined palettes, paletted mode `'P'` PNG
  art, optional Handheld LCD / Retro CRT shaders, and full colorblind,
  high-contrast, large-text, tap-only, left-handed, and reduce-motion options.
- **Rich Club RPG loop (Save v9, Resume v4):** 18 portrait screens covering
  walkable clubs with Fast-Travel Map, bespoke `ClubProp` lore props, recurring
  rivals & side-missions, hidden Secret Challengers, deterministic Hub visitors
  (Club Scout & rotating Card Trader), **Master League / New Game+** with
  rotating Title Defense, **8-entrant Knockout Bracket, 4-round Swiss League,
  and UTC-seeded Daily/Weekly Challenge Cups** with Opponent Scouting,
  Phantom & Keeper Limited Draft/Sealed (with curated cubes), 12-slot decks
  with 15-card sideboards, Pre-Duel Sideboard Swap, opening-hand **Goldfisher**
  (100-hand Monte Carlo + T1–T3 curve sim), **Skirmish Playtest Lab**
  (Spectator AI-vs-AI, Goldfish seat, `SandboxConfig` presets, combinable
  `ModifierFlags`), `MC2:` share codes, Crafting Shards/Salvage, rotating shop
  deals (`purchased_shop_deals`), cosmetics & tilt-reactive foil upgrades,
  bounties, quests, achievements, optional `casual_assist`, **6-Lesson
  Interactive Academy**, and **Lethal + Survival Duel Puzzles** with progressive
  hints & 24-step undo.
- **Data-driven content packs (additive v1 schema, v4.0 mechanics):** this repository ships only the
  original `demo` pack (**192 cards [188 collectible, 4 tokens], 37 decks, 6
  clubs / 18 NPCs [16 regular + 2 secret challengers, 13 `ClubProp` lore props,
  1 Champion `EmblemDef`], 9 boosters, 32 verified Duel Puzzles [29 lethal, 3
  survive], 5 quests, 5 bounties, 5 pack achievements, 1 rival arc [3 stages],
  optional `tutorial.json` [14 declarative hints], 11 cosmetics, and 1
  singleton cube [120 cards]**). External packs attach via gitignored
  `CMakeUserPresets.json`, `--packs-dir`, `MANACLUB_PACKS_DIR`, user/executable
  `packs/` folders, or runtime `.zip` import (Web drag-and-drop/file picker
  into IDBFS & Desktop `IMPORT ZIP`) with zero C++ changes.
- **Accessible WebGL2 shell:** strict-CSP externalized shell with screen-reader
  ARIA live narration (`#mc-aria-polite` / `#mc-aria-assertive`), full keyboard
  focus trapping on `#mc-modal`, and sandboxed `.zip` drop overlay.
- **Headless deterministic rules & tooling:** `rules/` and `world/` have zero
  engine dependencies enforced by `cmake/check_layer_includes.cmake`
  (`ManaClubLayerIncludeWall`) and run under `ctest`, alongside
  `ManaClubPackValidator`, multithreaded `ManaClubBalanceTool` (constructed
  round-robin, `--modifiers` matrix, `--mode limited`, `--mode puzzles` solver
  CI gate, baseline diffing, and HTML reports), `game/diagnostics_log.*`
  (`EXPORT DIAGNOSTICS`), and `ManaClubGoldenTests` (D3D11 + WebGL2 `--golden`).

## Prerequisites

- CMake 3.26+, Ninja, and a C++20 compiler (Visual Studio 2022+ on Windows,
  with `vcvars64.bat`)
- `VCPKG_ROOT` pointing at your vcpkg checkout
- Windows SDK (`fxc`) for the default Direct3D 11 backend on Windows
- Optional: Emscripten (`EMSDK`) for `wasm-debug` / `wasm-release`
- Optional: Node.js 22+ (with local Chrome/Edge) for `tools/web_e2e_smoke.mjs`

Clone with submodules:

```text
git clone --recurse-submodules https://github.com/matt439/ManaClub.git
```

## Build, test, and validate

```text
# Headless (no graphics/audio device required)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Validate, balance-check, and verify puzzle solvability (optional --html / --out / --baseline / --threads / --modifiers / --mode limited|puzzles)
out/build/x64-debug-null/ManaClubPackValidator.exe --pack content/packs/demo --strict
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --games 4 --tier veteran --html balance.html
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --mode puzzles --puzzle-max-nodes 10000

# Desktop (Direct3D 11 + SDL3; press F5 to hot-reload active pack, F11/Alt+Enter for fullscreen)
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug --output-on-failure
out/build/x64-debug/game/ManaClub.exe
```

Under Emscripten (`EMSDK` set):

```text
cmake --preset wasm-release
cmake --build --preset wasm-release --target ManaClub_web_dist
node tools/web_e2e_smoke.mjs            # fast smoke test
node tools/web_e2e_smoke.mjs --full-e2e # CSP, splash, campaign, IDBFS, offline PWA, touch-drag, zip-import UI & modal checks
node tools/web_e2e_smoke.mjs --golden   # compare WebGL2 288x512 TitleState against desktop golden PNG
```

Verify or regenerate demo assets:

```text
python -m tools.demo_assets --verify-only
```

## Attaching external packs

Create a local, gitignored `CMakeUserPresets.json` (do not edit the tracked
`CMakePresets.json`) pointing `MANACLUB_EXTRA_PACKS_DIR` at a sibling directory
of pack folders (each containing `pack.json`) and setting `MANACLUB_ACTIVE_PACK`
to the startup pack ID:

```json
{
  "version": 6,
  "configurePresets": [
    {
      "name": "x64-debug-packs",
      "inherits": "x64-debug",
      "cacheVariables": {
        "MANACLUB_EXTRA_PACKS_DIR": "${sourceDir}/../my-packs",
        "MANACLUB_ACTIVE_PACK": "my_pack"
      }
    }
  ]
}
```

Or pass `--packs-dir <path>` at runtime (or set `MANACLUB_PACKS_DIR`).
`MANACLUB_BUNDLE_ONLY_ACTIVE` defaults to `ON` on Emscripten (and is enforced
`ON` for Emscripten Release builds). See [docs/pack-quickstart.md](docs/pack-quickstart.md)
and [docs/pack-schema.md](docs/pack-schema.md) for details.

## Documentation

- [AGENTS.md](AGENTS.md) — rules and workflow for coding agents
- [TODO.md](TODO.md) — milestone roadmap (18/18 ManaClub-native P2 items complete across 11A+11B; upstream Labrador `(4,0)` tracked upstream)
- [docs/architecture.md](docs/architecture.md) — layering, include-wall check, diagnostics/ZIP/golden harness, 18 portrait screens, Save v9 / Resume v4, Web ARIA bridge, and MTG expansion ladder
- [docs/pack-quickstart.md](docs/pack-quickstart.md) — step-by-step guide to creating, validating, balancing (`limited`/`modifiers`/`puzzles`), and `.zip`-importing a pack
- [docs/pack-schema.md](docs/pack-schema.md) — JSON schema (v4.0 cards/triggers/replacements/modifiers/emblems, props/secrets, survival puzzles, quests/rivals/cubes, optional `tutorial.json`)
- [docs/deployment.md](docs/deployment.md) — deterministic builds, golden regression checks, puzzle CI gate, strict-CSP Cloudflare Workers PWA deployment, and real-device mobile QA checklist

## Licence

MIT — see [LICENSE](LICENSE). The bundled font `content/fonts/ui_mono.ttf` is
`KaTeX_Typewriter-Regular`, licensed under the SIL Open Font License 1.1; its
licence text travels beside it as `content/fonts/OFL-katex.txt`.
