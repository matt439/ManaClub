# ManaClub

A reusable, franchise-neutral **MTG-style Club RPG** built on the
[Labrador](https://github.com/matt439/Labrador) C++20 2D game engine.

- **Portrait-first (`288x512`–`288x640`):** designed for comfortable one-handed
  mobile web play with adaptive tall-screen height, `TextureFilter::point`,
  `integer_pixel`/`aspect_fit` scaling, and scale-matched HiDPI UTF-8 fonts.
- **256-color retro aesthetic:** pack-defined palettes, paletted mode `'P'` PNG
  art, optional Handheld LCD / Retro CRT shaders, and full colorblind,
  high-contrast, large-text, tap-only, left-handed, and reduce-motion options.
- **Rich Club RPG loop (Save v10, Resume v5, sidecar Replay v1 & Spire v1):** 20 portrait screens (including `ReplayState` and `SpireState`) covering
  walkable clubs with Fast-Travel Map, bespoke `ClubProp` lore props,
  declarative **Clubhouse Beat Sheets** (`beats.json`), branching quests,
  recurring rivals & side-missions, hidden Secret Challengers, deterministic Hub
  visitors (Club Scout & rotating Card Trader), **Relic Spire** repeatable
  roguelite runs (`spire.json`, `EmblemDef` relics, isolated
  `spire_run_<pack_id>.json` + `.bak`), **Master League / New Game+** with
  rotating Title Defense, **8-entrant Knockout Bracket, 4-round Swiss League,
  and UTC-seeded Daily/Weekly Challenge Cups** with Opponent Scouting,
  Phantom & Keeper Limited Draft/Sealed (with curated cubes and signal-reading
  / lane-cutting 4-seat bots via `DraftSeatMemory`), 12-slot decks with 15-card
  sideboards, Pre-Duel Sideboard Swap, opening-hand **Goldfisher** (100-hand
  Monte Carlo + T1–T3 curve sim), **Skirmish Playtest Lab** (Spectator
  AI-vs-AI, Goldfish seat, `SandboxConfig` presets, combinable `ModifierFlags`),
  `MC2:` share codes, Crafting Shards/Salvage, rotating shop deals
  (`purchased_shop_deals`), cosmetics (`quest_only` supported, duplicate
  quest-cosmetic Coin/shard refunds) & tilt-reactive foil upgrades, bounties,
  quests, achievements, optional `casual_assist`, **6-Lesson Interactive
  Academy**, **Lethal + Survival Duel Puzzles** with progressive hints &
  24-step undo, pack-authored numeric **`AiProfile` + honest `ai_tells`**,
  fair **`PlayerMatchView`-scoped Determinized ISMCTS/Beam AI & zero-LLM
  Blunder Coach + "What-If?" Skirmish branch** over sidecar `ReplayEnvelope v1`
  files (`replays/<pack_id>/`, rolling 10 cap, `<= 512 KiB`), **Dynamic
  Unicode/CJK Glyph Atlas** (up to 2048 glyphs) + localization tables,
  **Adaptive Multi-Layer BGM** (phase-locked tension/low-life stems) +
  single-pass 256-color **Palette-LUT Mood shader**, and **`MatchEvent`-driven
  kinesthetics** (integer-snapped hitstop, `CardSlam`, anchor-aware VFX, 4×4
  Bayer ordered-dither transitions, PolyBLEP/PolyBLAMP pitch-escalating SFX with
  `counter_shatter`, and cooldown-gated Web haptics / gamepad rumble).
- **Data-driven content packs (additive v1 schema, Demo Pack 3.0, v5.0 mechanics):** this repository ships only the
  original `demo` pack (**version `"3.0.0"`: 208 cards [204 collectible, 4
  tokens; 16 v5 cards: 2 Delve, 2 Escape, 2 Convoke, 2 Kicker, 2 Loyalty Allies
  with Emblem ultimates, 2 Adventures, 2 Transform DFCs, 2 Modal DFCs; 20/20
  `v5_*` art keys, 212 `card_art` frames, 42 `overworld` frames incl.
  `station_spire`], 50 decks [4 new v5 showcase decks], 6 clubs / 18 NPCs [16
  regular + 2 secret challengers, 8 NPCs with `ai_profile` + `ai_tells`, 13
  `ClubProp` lore props, 1 Champion `EmblemDef`, all 6 clubs with `mood_id`], 9
  boosters, 35 verified Duel Puzzles [32 lethal, 3 survive; 10 easy, 14 medium,
  11 hard], 7 quests [1 branching pair], 5 bounties, 5 pack achievements, 1
  rival arc [3 stages, all with `ai_profile` + `ai_tells`], optional
  `tutorial.json` [12 declarative hints], 5 clubhouse beat sheets
  [`beats.json`], 12 `EmblemDef`-powered Relic Spire relics + 9 encounters
  [`spire.json`], 4 palette moods [`dusk_warm`, `crimson_tension`,
  `astral_spire`, `pocket_green`], 2 locales [`en`, `es`; optional CJK
  `font_file` fallback supported], 9 audio tracks
  [incl. `spire_bgm.ogg` and phase-locked `duel_tension_stem.ogg` /
  `duel_low_life_stem.ogg`], 13 cosmetics [2 `quest_only`], and 1 singleton
  cube [120 cards]**). External packs attach via gitignored
  `CMakeUserPresets.json`, `--packs-dir`, `MANACLUB_PACKS_DIR`, user/executable
  `packs/` folders, or streaming runtime `.zip` import (Web drag-and-drop/file
  picker into IDBFS & Desktop `IMPORT ZIP`) with zero C++ changes.
- **Accessible WebGL2 shell & isolated Browser Pack Studio:** strict-CSP
  externalized flat ES modules
  (`shell.js` + `shell_{app,audio,bridge,dom,idbfs,overlays,sw,zip}.js`) with
  screen-reader ARIA live narration (`#mc-aria-polite` / `#mc-aria-assertive`),
  full keyboard focus trapping on `#mc-modal`, WebGL context-loss recovery, and
  sandboxed streaming `.zip` drop overlay, plus a zero-backend headless
  **Browser Pack Studio** on `/studio/` powered by `ManaClubStudioCore.wasm`
  (Web Worker, strict CSP, excluded from player PWA Brotli budgets).
- **Headless deterministic rules & tooling:** `rules/` (`CardDefId`,
  `MatchEvent`, `PlayerMatchView`, `compact_sort.h`) and `world/` have zero
  engine dependencies enforced by `cmake/check_layer_includes.cmake`
  (`ManaClubLayerIncludeWall`) and run under sharded `ctest` suites + 6 split
  seeded libFuzzer targets, alongside `ManaClubPackValidator` (`--init`,
  `--watch`, Damerau-Levenshtein "did you mean" suggestions), multithreaded
  `ManaClubBalanceTool` (constructed round-robin, `--modifiers` matrix,
  `--mode limited`, `--mode puzzles` solver CI gate, baseline diffing, and HTML
  reports), `game/hardened_fs.*`, `ManaClubStates` CTest-linkable UI library,
  `game/diagnostics_log.*` (`EXPORT DIAGNOSTICS`), and `ManaClubGoldenTests`
  (**15 native frames + 3 WebGL2 `--golden` frames**).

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

# Validate, scaffold, watch, balance-check, and verify puzzle solvability
out/build/x64-debug-null/ManaClubPackValidator.exe --pack content/packs/demo --strict
out/build/x64-debug-null/ManaClubPackValidator.exe --init ../my-packs/new_pack --id new_pack --name "New Pack"
out/build/x64-debug-null/ManaClubPackValidator.exe --pack ../my-packs/new_pack --watch --strict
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
node tools/web_e2e_smoke.mjs --golden   # compare WebGL2 288x512 Title, Settings & StarterPicker against desktop golden PNGs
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
- [TODO.md](TODO.md) — milestone roadmap (19/19 P2 items complete; M12.1–M12.4 and M13 complete; 8-point physical mobile QA from M12.1 remains open)
- [docs/architecture.md](docs/architecture.md) — layering (`ManaClubStates`, `hardened_fs`, `CardDefId`/`MatchEvent`/`PlayerMatchView`/`compact_sort`), include-wall check, diagnostics/streaming-ZIP/15+3 golden harness, 20 portrait screens (incl. `ReplayState` & `SpireState`), Save v10 / Resume v5 / Replay v1 / Spire v1, ISMCTS/Coach, `DynamicGlyphAtlas`, Adaptive BGM, Palette-LUT Mood shader, `/studio/` `ManaClubStudioCore.wasm`, and flat ES-module Web ARIA bridge
- [docs/pack-quickstart.md](docs/pack-quickstart.md) — step-by-step guide to scaffolding (`--init`), live-checking (`--watch`), validating, balancing (`limited`/`modifiers`/`puzzles`), and `.zip`-importing a pack
- [docs/pack-schema.md](docs/pack-schema.md) — JSON schema (v5.0 cards/alt-costs/allies/multi-face, triggers/replacements/modifiers/emblems, `AiProfile`/`ai_tells`, `quest_only` cosmetics, props/secrets, survival puzzles, branching quests/rivals/cubes, `beats.json`, `spire.json`, `palette.moods`, `locales/`, adaptive audio layers, optional `tutorial.json`)
- [docs/deployment.md](docs/deployment.md) — deterministic builds, golden regression checks, puzzle CI gate, isolated `/studio/` deployment, strict-CSP Cloudflare Workers PWA deployment, and real-device mobile QA checklist

## Licence

MIT — see [LICENSE](LICENSE). The bundled font `content/fonts/ui_mono.ttf` is
`KaTeX_Typewriter-Regular`, licensed under the SIL Open Font License 1.1; its
licence text travels beside it as `content/fonts/OFL-katex.txt`.
