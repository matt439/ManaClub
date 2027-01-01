# ManaClub

A reusable, franchise-neutral **MTG-style Club RPG** built on the
[Labrador](https://github.com/matt439/Labrador) C++20 2D game engine.

- **Portrait-first (`288x512`–`288x640`):** designed for comfortable one-handed
  mobile web play with adaptive tall-screen height, `TextureFilter::point`,
  `integer_pixel`/`aspect_fit` scaling, and scale-matched HiDPI UTF-8 fonts.
- **256-color retro aesthetic:** pack-defined palettes, paletted mode `'P'` PNG
  art, optional Handheld LCD / Retro CRT shaders, and full colorblind,
  high-contrast, large-text, tap-only, left-handed, and reduce-motion options.
- **Rich Club RPG loop (Save v8, Resume v3):** 18 portrait screens covering
  walkable clubs with Fast-Travel Map, recurring rivals & side-missions,
  Knockout Cup (with Modifier Cups), Phantom & Keeper Limited Draft/Sealed
  (with curated cubes), 12-slot decks with 15-card sideboards, Pre-Duel
  Sideboard Swap in Skirmish & `MC2:` share codes, Crafting Shards/Salvage,
  rotating shop deals (`purchased_shop_deals`), cosmetics & targeted foil
  upgrades, bounties, quests, achievements, recurring rival arcs, optional
  `casual_assist` (AI tier step-down + campaign defeat consolation Coins +
  Coach Hint), and Lethal Duel Puzzles with progressive hints & 24-step undo.
- **Data-driven content packs:** this repository ships only the original `demo`
  pack (**180 cards [176 collectible, 4 tokens], 25 decks, 6 clubs / 16 NPCs, 9
  boosters, 29 verified Lethal Duel Puzzles, 5 quests, 5 bounties, 5 pack
  achievements, 1 rival arc [3 stages], 11 cosmetics, and 1 singleton cube
  [120 cards]**). External packs attach via
  gitignored `CMakeUserPresets.json`, `--packs-dir`, `MANACLUB_PACKS_DIR`, or
  user/executable `packs/` folders with zero C++ changes.
- **Headless deterministic rules & tooling:** `rules/` and `world/` have zero
  engine dependencies and run under `ctest`, alongside `ManaClubPackValidator`
  and multithreaded `ManaClubBalanceTool` (card telemetry, baseline diffing,
  self-contained HTML reports, and CI gates).

## Prerequisites

- CMake 3.26+, Ninja, and a C++20 compiler (Visual Studio 2022+ on Windows,
  with `vcvars64.bat`)
- `VCPKG_ROOT` pointing at your vcpkg checkout
- Windows SDK (`fxc`) for the default Direct3D 11 backend on Windows
- Optional: Emscripten (`EMSDK`) for `wasm-debug` / `wasm-release`
- Optional: Node.js 22+ (with local Chrome/Edge) for `tools/web_e2e_smoke.mjs`

Clone with submodules:

```text
git clone --recurse-submodules <repo-url>
```

## Build, test, and validate

```text
# Headless (no graphics/audio device required)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Validate and balance-check a pack (optional --html / --out / --baseline / --threads)
out/build/x64-debug-null/ManaClubPackValidator.exe --pack content/packs/demo --strict
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --games 4 --tier veteran --html balance.html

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
node tools/web_e2e_smoke.mjs --full-e2e # CSP, splash, campaign, IDBFS, offline PWA, touch-drag & modal checks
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
- [TODO.md](TODO.md) — milestone roadmap (through Milestone 10 P1 & follow-ups)
- [docs/architecture.md](docs/architecture.md) — layering, 18 portrait screens, Save v8 / Resume v3, and MTG expansion ladder
- [docs/pack-quickstart.md](docs/pack-quickstart.md) — step-by-step guide to creating, validating, and balancing a pack
- [docs/pack-schema.md](docs/pack-schema.md) — JSON schema (v3.5+, quests/bounties/achievements/rivals, cosmetics, cubes, rooms)
- [docs/deployment.md](docs/deployment.md) — strict-CSP Cloudflare Workers PWA deployment, release gates, and real-device mobile QA checklist

## Licence

MIT — see [LICENSE](LICENSE). The bundled font `content/fonts/ui_mono.ttf` is
`KaTeX_Typewriter-Regular`, licensed under the SIL Open Font License 1.1; its
licence text travels beside it as `content/fonts/OFL-katex.txt`.
