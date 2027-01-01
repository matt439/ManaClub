# ManaClub

A reusable, franchise-neutral **MTG-style Club RPG** built on the
[Labrador](https://github.com/matt439/Labrador) C++20 2D game engine.

- **Portrait-first (`288x512`–`288x640`):** designed for comfortable one-handed
  mobile web play with adaptive tall-screen height, `TextureFilter::point`,
  and scale-matched HiDPI fonts.
- **256-color retro aesthetic:** pack-defined palettes drive the UI theme and
  optional Handheld LCD / Retro CRT shaders.
- **Data-driven content packs:** this repository ships only the original `demo`
  pack (144 cards, 22 decks, 6 clubs / 16 NPCs, 5 boosters, and 18 verified
  Lethal Duel Puzzles). External packs attach locally via the gitignored
  `CMakeUserPresets.json` with zero changes to C++ code.
- **Headless deterministic rules:** `rules/` and `world/` have zero engine
  dependencies and run directly under `ctest`.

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

# Validate and balance-check a pack
out/build/x64-debug-null/ManaClubPackValidator.exe --pack content/packs/demo --strict
out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --games 4 --tier veteran

# Desktop (Direct3D 11 + SDL3)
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
node tools/web_e2e_smoke.mjs --full-e2e # campaign, IDBFS, offline PWA & touch-drag
```

## Attaching external packs

Create a local, gitignored `CMakeUserPresets.json` (do not edit the tracked
`CMakePresets.json`) pointing `MANACLUB_EXTRA_PACKS_DIR` at a sibling directory
of pack folders (each containing `pack.json`) and setting `MANACLUB_ACTIVE_PACK`
to the pack ID to load at startup:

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

Set `MANACLUB_BUNDLE_ONLY_ACTIVE` to `ON` when building a single-pack web
bundle. See [docs/pack-quickstart.md](docs/pack-quickstart.md) to build your
first pack and [docs/pack-schema.md](docs/pack-schema.md) for the full format.

## Documentation

- [AGENTS.md](AGENTS.md) — rules and workflow for coding agents
- [TODO.md](TODO.md) — milestone roadmap
- [docs/architecture.md](docs/architecture.md) — layering, portrait layout, and MTG expansion scope
- [docs/pack-quickstart.md](docs/pack-quickstart.md) — step-by-step guide to creating, validating, and balancing a pack
- [docs/pack-schema.md](docs/pack-schema.md) — JSON schema and validation rules for packs
- [docs/deployment.md](docs/deployment.md) — Cloudflare Workers PWA deployment, headers, and release gates

## Licence

MIT — see [LICENSE](LICENSE). The bundled font `content/fonts/ui_mono.ttf` is
`KaTeX_Typewriter-Regular`, licensed under the SIL Open Font License 1.1; its
licence text travels beside it as `content/fonts/OFL-katex.txt`.
