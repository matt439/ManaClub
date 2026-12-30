# ManaClub

A reusable, franchise-neutral **MTG-style Club RPG** built on the
[Labrador](https://github.com/matt439/Labrador) C++20 2D game engine.

- **Portrait-first (`288x512`):** designed for comfortable one-handed mobile
  web play and crisp integer-friendly pixel scaling on desktop.
- **256-color retro aesthetic:** pack-defined palettes drive the UI theme.
- **Data-driven content packs:** this repository ships only the original `demo`
  pack so the simulator stays clean and self-contained. External packs attach
  locally via `CMakeUserPresets.json` with zero changes to C++ code.
- **Headless deterministic rules:** `rules/` and `world/` have zero engine
  dependencies and run directly under `ctest`.

## Prerequisites

- CMake 3.26+, Ninja, and a C++20 compiler (Visual Studio 2022+ on Windows,
  with `vcvars64.bat`)
- `VCPKG_ROOT` pointing at your vcpkg checkout
- Windows SDK (`fxc`) for the default Direct3D 11 backend on Windows
- Optional: Emscripten (`EMSDK`) for `wasm-debug` / `wasm-release`

Clone with submodules:

```text
git clone --recurse-submodules <repo-url>
```

## Build and test

```text
# Headless (no graphics/audio device required)
cmake --preset x64-debug-null
cmake --build --preset x64-debug-null
ctest --preset x64-debug-null --output-on-failure

# Desktop (Direct3D 11 + SDL3)
cmake --preset x64-debug
cmake --build --preset x64-debug
ctest --preset x64-debug --output-on-failure
out/build/x64-debug/game/ManaClub.exe
```

Under Emscripten (`EMSDK` set):

```text
cmake --preset wasm-release
cmake --build --preset wasm-release
```

## Attaching external packs

Create a local, gitignored `CMakeUserPresets.json` pointing
`MANACLUB_EXTRA_PACKS_DIR` at a sibling directory of pack folders (each
containing `pack.json`) and setting `MANACLUB_ACTIVE_PACK` to the pack ID to
load at startup:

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
bundle. See [docs/pack-schema.md](docs/pack-schema.md) for the pack format.

## Documentation

- [AGENTS.md](AGENTS.md) — rules and workflow for coding agents
- [TODO.md](TODO.md) — milestone roadmap
- [docs/architecture.md](docs/architecture.md) — layering, portrait layout, and MTG v1 scope
- [docs/pack-schema.md](docs/pack-schema.md) — JSON schema and validation rules for packs

## Licence

MIT — see [LICENSE](LICENSE). The bundled font `content/fonts/ui_mono.ttf` is
`KaTeX_Typewriter-Regular`, licensed under the SIL Open Font License 1.1; its
licence text travels beside it as `content/fonts/OFL-katex.txt`.
