# Web Deployment (Cloudflare Workers Static Assets)

ManaClub's Emscripten (`wasm-release`) build produces a standalone PWA
static bundle under `out/build/wasm-release/web-dist/manaclub/` (`index.html`,
`ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`, `manifest.webmanifest`,
`sw.js`, `icon-192.png`, `icon-512.png`, `apple-touch-icon.png`, `NOTICE.txt`,
and `BUILD.json`).

It deploys as an assets-only Cloudflare Worker named `manaclub` using
Cloudflare's official **`cf` CLI (v1.3+)** configured by
[cloudflare.config.ts](../cloudflare.config.ts).

## Prerequisites

- **Node.js 22.18+** and the official Cloudflare CLI:
  ```powershell
  npm install --global cf
  cf --version
  cf auth login
  ```
  For CI or unattended deploys, set `CLOUDFLARE_API_TOKEN` instead of running
  `cf auth login`.
- **Emscripten (`EMSDK`) and `VCPKG_ROOT`** configured when building the web
  bundle locally.

## Build the public-safe `demo` bundle

Use the public `wasm-release` preset (not a private-pack preset from
`CMakeUserPresets.json`):

```powershell
cmake --preset wasm-release
cmake --build --preset wasm-release --target ManaClub_web_dist
```

If you only changed JSON/assets since the previous web build, delete the stale
`out\build\wasm-release\game\ManaClub.data` and `ManaClub.html` first so `em++`
repacks the updated content and `ManaClub_stamp_sw` stamps a fresh `CACHE_NAME`.
The Milestone 7 public `demo` bundle packages 144 cards (with v3.0 mechanics),
22 decks, 6 clubs (16 NPCs), 5 boosters, and 18 verified Lethal Duel Puzzles.

Before deploying to a public Worker URL, confirm `ManaClub.js` only preloads
files under `/packs/demo/`:

```powershell
$js = Get-Content out/build/wasm-release/web-dist/manaclub/ManaClub.js -Raw
[regex]::Matches($js, 'filename:"([^"]+)"') |
    ForEach-Object { $_.Groups[1].Value } |
    Sort-Object -Unique
```

## Configuration notes

- `cloudflare.config.ts` uses a plain default export so this C++ repository does
  not need a `package.json` or `node_modules/`.
- In `cf` v1.3+, `cloudflare.config.ts` has no `assets.directory` field for
  prebuilt static directories; the directory is passed positionally to
  `cf deploy <dir>`.
- `worker.observability` enables Workers Logs (`enabled: true`,
  `logs.enabled: true`) and Traces (`traces.enabled: true`).
- `cf` writes generated Build Output to `.cloudflare/`. Keep `.cloudflare/`
  untracked (and add it to `.gitignore` if not already ignored).

## PWA offline support & cache invalidation

- `game/web/manifest.webmanifest` configures standalone portrait installation
  (`display: "standalone"`, `orientation: "portrait"`, `theme_color: "#141824"`)
  with `<=256`-color pixel icons (`icon-192.png`, `icon-512.png`, and
  `apple-touch-icon.png`, supporting both `any` and `maskable`).
- `game/web/sw.js` uses **atomic precaching** (`cache: "reload"`, checking
  `response.ok` for every artifact before committing to Cache Storage) so a
  stale `ManaClub.wasm` is never paired with a newer `ManaClub.js` or
  `ManaClub.data`.
- During `ManaClub_web_dist`, [cmake/stamp_sw.cmake](../cmake/stamp_sw.cmake)
  runs as the `ManaClub_stamp_sw` build target and stamps `CACHE_NAME` in the
  bundled `sw.js` with a deterministic 12-hex SHA-256 content hash over
  `ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`, `manifest.webmanifest`,
  all 3 icon PNGs, and source `sw.js`. Any asset or worker change automatically
  yields a new cache version (`manaclub-pwa-<hash>`), writes into that isolated
  cache without disturbing the active cache, and prunes older `manaclub-pwa-*`
  caches on `activate`.
- Offline navigation fallback matches by `origin + pathname`, so launches with
  query strings (for example `./?source=pwa`) still resolve to the cached
  `index.html`.
- `game/web/shell.html` registers `./sw.js` on HTTPS/localhost, surfaces a
  non-intrusive update toast when a new worker reaches `installed` while a
  controller is already active, and only calls `window.location.reload()` on
  `controllerchange` when **both** a controller already existed and the user
  tapped the update toast (preventing forced reloads on first-time visits).

## Automated Web E2E smoke test

Run the zero-dependency Node 22+ CDP smoke test against the built
`out/build/wasm-release/web-dist/manaclub/` bundle (auto-discovers local
Chrome/Edge, or set `CHROME_PATH`):

```powershell
node tools/web_e2e_smoke.mjs
```

The test launches headless Chrome/Edge with SwiftShader WebGL2 at `390x844`
mobile portrait resolution, serves the bundle over `127.0.0.1`, verifies zero
console/page/WASM errors, hidden `#status`, non-blank `<canvas>`, valid
`manifest.webmanifest`, Service Worker registration, and interactive tap/key
survival before tearing down both the browser process and HTTP server.

## Desktop Release install bundle

Build and install the standalone Windows desktop bundle (with embedded
multi-size `game/icons/manaclub.ico`, runtime DLLs, fonts, notices, and only
the `demo` pack in public builds):

```powershell
cmake --preset x64-release
cmake --build --preset x64-release --target ManaClub
cmake --install out/build/x64-release --prefix out/install/x64-release
```

## Dry run

Validate the config and asset bundle without uploading:

```powershell
./scripts/deploy_web.ps1 -DryRun
```

Or invoke `cf` directly from the repository root:

```powershell
cf deploy ./out/build/wasm-release/web-dist/manaclub --dry-run
```

## Deploy

Deploy an already-built `wasm-release` bundle:

```powershell
./scripts/deploy_web.ps1
```

Build `ManaClub_web_dist` and deploy in one step:

```powershell
./scripts/deploy_web.ps1 -Build -Message "Deploy demo build"
```

Useful optional flags on `scripts/deploy_web.ps1`:

- `-Build` — configure and build `ManaClub_web_dist` before deploying
- `-Preset <name>` — CMake preset name (default: `wasm-release`)
- `-AssetsDir <path>` — override the static bundle directory
- `-DryRun` — run `cf deploy --dry-run` without uploading
- `-Message <text>` — attach a message to the Worker version
- `-Tag <tag>` — attach a tag to the Worker version

## Verify the live site

Replace `<subdomain>` with your account's `workers.dev` subdomain printed by
`cf deploy`:

```powershell
$base = "https://manaclub.<subdomain>.workers.dev"
foreach ($path in "/", "/ManaClub.wasm", "/ManaClub.data") {
    $res = Invoke-WebRequest -Uri "$base$path" -Method Head -UseBasicParsing
    "{0} -> HTTP {1} ({2})" -f $path, [int]$res.StatusCode, $res.Headers["Content-Type"]
}
```

Or with `curl.exe`:

```powershell
curl.exe -sI "$base/"
curl.exe -sI "$base/ManaClub.wasm"
curl.exe -sI "$base/ManaClub.data"
```

You can also open `$base/` on a mobile browser or desktop browser to confirm
the `288x512` portrait canvas boots and audio unlocks on the first tap.
