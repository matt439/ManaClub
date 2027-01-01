# Web Deployment (Cloudflare Workers Static Assets)

ManaClub's Emscripten (`wasm-release`) build produces a standalone PWA
static bundle under `out/build/wasm-release/web-dist/manaclub/` (`index.html`,
`ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`, `manifest.webmanifest`,
`sw.js`, `_headers`, `icon-192.png`, `icon-512.png`, `apple-touch-icon.png`,
`NOTICE.txt`, and `BUILD.json`).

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

`cmake/stage_content.cmake` performs incremental content-checked copies and
updates `${CMAKE_BINARY_DIR}/staged_content/.stage.stamp` whenever staged files
or hashes change. Because `.stage.stamp` is wired into `CONTENT_DEPENDS`,
rebuilding `ManaClub_web_dist` automatically repacks `ManaClub.data`, updates
`ManaClub.html`, and re-runs `ManaClub_stamp_sw` (you only need to remove
`ManaClub.data`/`ManaClub.html` manually if recovering from an interrupted build).
The public `demo` bundle packages 144 cards (with v3.0 mechanics), 22 decks,
6 clubs (16 NPCs), 5 boosters, and 18 verified Lethal Duel Puzzles.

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
  untracked.

## Response headers (`game/web/_headers`)

Bundled via `EXTRA_FILES` in `game/CMakeLists.txt`, [game/web/_headers](../game/web/_headers)
sets Cloudflare Workers Static Assets cache and MIME policies (relying on
Cloudflare's automatic content-hashed `ETag` and `304 Not Modified` handling):

| Path | Headers |
|---|---|
| `/`, `/index.html`, `/sw.js` | `Cache-Control: no-cache, must-revalidate`, `X-Content-Type-Options: nosniff` |
| `/manifest.webmanifest` | `Content-Type: application/manifest+json`, `Cache-Control: public, max-age=0, must-revalidate`, `X-Content-Type-Options: nosniff` |
| `/ManaClub.wasm`, `/ManaClub.data`, `/ManaClub.js` | `Cache-Control: public, max-age=0, must-revalidate`, `X-Content-Type-Options: nosniff` |

## PWA offline support & cache invalidation

- `game/web/manifest.webmanifest` configures standalone portrait installation
  (`display: "standalone"`, `orientation: "portrait"`, `theme_color: "#141824"`)
  with `<=256`-color pixel icons (`icon-192.png`, `icon-512.png`, and
  `apple-touch-icon.png`, supporting both `any` and `maskable`).
- `game/web/sw.js` uses **atomic precaching** (`cache: "reload"`, checking
  `response.ok` for every artifact before committing to Cache Storage, and
  rolling back with `caches.delete(CACHE_NAME)` in a `try/catch` on partial
  failure while preserving the original error) so a stale `ManaClub.wasm` is
  never paired with a newer `ManaClub.js` or `ManaClub.data`.
- During `ManaClub_web_dist`, [cmake/stamp_sw.cmake](../cmake/stamp_sw.cmake)
  runs as the `ManaClub_stamp_sw` build target and stamps `CACHE_NAME` in the
  bundled `sw.js` with a deterministic 12-hex SHA-256 content hash over
  **`sw.js`, `ManaClub.html`, `ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`,
  `manifest.webmanifest`, and all 3 icon PNGs**. Any HTML, asset, or worker
  change yields a new cache version (`manaclub-pwa-<hash>`) and prunes older
  `manaclub-pwa-*` caches on `activate`.
- `fetch` handling uses a path map (`origin + pathname`) so query strings are
  normalized **only** for known precached paths (launches like `./?source=pwa`
  still resolve cleanly to cached `index.html`).

## Mobile Safari / WebKit & shell resilience (`game/web/shell.html`)

- **Top-center safe-area notice stack (`#mc-top-notices`):** keeps `#mc-sw-toast`,
  `#mc-audio-toast`, and the dismissible `#mc-storage-banner` clear of the
  bottom thumb action bar.
- **Web Audio `interrupted` recovery:** monitors `statechange`,
  `visibilitychange`, and `pageshow` across `Module.labradorAudio?.devices`,
  displays `#mc-audio-toast` if audio pauses, and unlocks on `touchend` /
  `pointerup`.
- **Safari storage persistence warning:** calls `navigator.storage.persist()` on
  startup, runtime init, and first save transfer, and shows a dismissible banner
  (plus a Settings indicator via `is_non_standalone_webkit()` and
  `labrador::save_sync_status()`) on non-standalone WebKit advising users to
  Add to Home Screen or export a backup.
- **IDBFS flush & safe SW reload coordination:** registers `./sw.js` with
  `{ scope: "./", updateViaCache: "none" }`, throttles `visibilitychange`
  update checks, flushes `FS.syncfs(false, ...)` defensively on `pagehide`,
  awaits any pending `globalThis.__labradorIdbfsSync` before reloading on
  `controllerchange`, and coordinates cross-tab reloads via `BroadcastChannel`.
- **Error recovery & bounded transfers:** `#status.error` shows a Retry reload
  button (while preserving `#status` text/hidden behavior for E2E checks).
  `ManaClubBridge` sanitizes exported backup filenames (including Windows
  reserved names), supports `navigator.share({ files })` with `AbortError`
  handling and 30 s `URL.revokeObjectURL` cleanup, and enforces strict byte caps
  (`<= 1 MiB` save JSON imports; `<= 64 KiB` / `maxlength="16384"` deck-code
  paste modal) before `_malloc()`.

## Automated Web E2E smoke test

Run the zero-dependency Node 22+ CDP test against
`out/build/wasm-release/web-dist/manaclub/` (auto-discovers local Chrome/Edge,
or set `CHROME_PATH`):

```powershell
node tools/web_e2e_smoke.mjs            # fast smoke test
node tools/web_e2e_smoke.mjs --full-e2e # deep campaign + PWA + touch-drag + modal checks
```

- **Default mode** serves the bundle over `127.0.0.1` in headless Chrome/Edge
  with SwiftShader WebGL2 at `390x844` mobile portrait resolution (`DPR 2`),
  verifies zero console/page/WASM errors, hidden `#status`, non-blank
  `<canvas>`, valid `manifest.webmanifest`, Service Worker registration, and
  interactive tap/key survival.
- **`--full-e2e` mode** additionally walks `TitleState` → `StarterPickerState`
  → `ClubOverworldState` → `DuelState` mulligan & turn-1 checkpoint, checks
  `touch-action: none` and multi-step touch-drag gestures, validates IndexedDB
  `/save` `FILE_DATA` across `Page.reload`, verifies offline reload via
  `sw.js`, and exercises `ManaClubBridge.requestPasteText` / `copyText`.

## Desktop Release install bundle

Build and install the standalone Windows desktop bundle (with embedded
multi-size `game/icons/manaclub.ico`, runtime DLLs, fonts, notices, and only
the `demo` pack in public builds):

```powershell
cmake --preset x64-release
cmake --build --preset x64-release --target ManaClub
cmake --install out/build/x64-release --prefix out/install/x64-release
```

## Strict release gates in `scripts/deploy_web.ps1`

Before calling `cf deploy`, [scripts/deploy_web.ps1](../scripts/deploy_web.ps1)
enforces:

1. **Required bundle files (11):** `index.html`, `ManaClub.js`, `ManaClub.wasm`,
   `ManaClub.data`, `manifest.webmanifest`, `icon-192.png`, `icon-512.png`,
   `apple-touch-icon.png`, `sw.js`, `_headers`, and `BUILD.json`.
2. **Stamped Service Worker:** rejects any `sw.js` still containing the
   unstamped placeholder `CACHE_PREFIX + "v1"`.
3. **Clean Release build (non-`-DryRun`):** requires `BUILD.json` to contain
   `build_type == "Release"` and boolean `dirty == false` (warns under
   `-DryRun`).
4. **Brotli quality-11 size budgets:** prints sizes from `BUILD.json` and fails
   if any limit is exceeded:
   - `ManaClub.wasm`: **1024 KiB** (1 MiB)
   - `ManaClub.data`: **2048 KiB** (2 MiB)
   - `ManaClub.js`: **128 KiB**
   - Total bundle: **3584 KiB** (3.5 MiB)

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
foreach ($path in "/", "/sw.js", "/ManaClub.wasm", "/ManaClub.data") {
    $res = Invoke-WebRequest -Uri "$base$path" -Method Head -UseBasicParsing
    "{0} -> HTTP {1} ({2}; {3})" -f $path, [int]$res.StatusCode, $res.Headers["Content-Type"], $res.Headers["Cache-Control"]
}
```

Or with `curl.exe`:

```powershell
curl.exe -sI "$base/"
curl.exe -sI "$base/sw.js"
curl.exe -sI "$base/ManaClub.wasm"
curl.exe -sI "$base/ManaClub.data"
```

You can also open `$base/` on a mobile or desktop browser to confirm the
adaptive portrait canvas (`288x512`–`288x640`) boots and audio unlocks on the
first tap.
