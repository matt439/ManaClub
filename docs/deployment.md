# Web Deployment & Release Checklist (Cloudflare Workers Static Assets)

ManaClub's Emscripten (`wasm-release`) build produces a standalone PWA
static bundle under `out/build/wasm-release/web-dist/manaclub/` (`index.html`,
`shell.css`, `shell.js` + flat ES modules `shell_{app,audio,bridge,dom,idbfs,overlays,sw,zip}.js`,
`ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`, `manifest.webmanifest`,
`sw.js`, `_headers`, `icon-192.png`, `icon-512.png`, `apple-touch-icon.png`,
`NOTICE.txt`, `BUILD.json`, plus flat lazy-loaded mode BGM files:
`duel_bgm.ogg`, `boss_bgm.ogg`, `cup_bgm.ogg`, `puzzle_bgm.ogg`, and
`victory_bgm.ogg`).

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
  For CI or unattended deploys, set both `CLOUDFLARE_API_TOKEN` and
  `CLOUDFLARE_ACCOUNT_ID` instead (`cloudflare.config.ts` does not pin an
  `accountId`, and CI skips deploy jobs if either secret is missing).
- **Emscripten (`EMSDK`) and `VCPKG_ROOT`** configured when building locally.

## Build the public-safe `demo` bundle

Use the public `wasm-release` preset (never a private-pack preset from
`CMakeUserPresets.json`). Emscripten Release builds compile/link with `-Oz` and
`-sLZ4=1`, enforce `MANACLUB_BUNDLE_ONLY_ACTIVE=ON`, and split non-hub mode BGMs
out of `ManaClub.data` into flat files warmed asynchronously by `sw.js`.

```powershell
cmake --preset wasm-release
cmake --build --preset wasm-release --target ManaClub_web_dist
```

The public `demo` bundle packages **192 cards (188 collectible, 4 tokens), 46
decks, 6 clubs (18 NPCs: 16 regular + 2 secret challengers, 8 NPCs with
`ai_profile`/`ai_tells`, 13 `ClubProp` lore props, 1 Champion `EmblemDef`), 9
boosters, 32 verified Duel Puzzles (10 easy, 11 medium, 11 hard; 29 lethal, 3
survive), 5 quests, 5 bounties, 5 pack achievements, 1 recurring rival arc (3
stages, all with `ai_profile`/`ai_tells`), optional `tutorial.json` (12
declarative hints, `tutorial_coach_rowan`, seed `1001`), 13 cosmetics (2
`quest_only`), and 1 curated 120-card singleton cube (`dusk_showcase_cube`)**.

Confirm `ManaClub.js` only preloads `/manifest.json`, `/active_pack.json`,
`/fonts/*`, and `/packs/demo/*` under `/packs/` (with no other pack IDs and
none of the 5 lazy mode BGM `.ogg` files):

```powershell
$js = Get-Content out/build/wasm-release/web-dist/manaclub/ManaClub.js -Raw
[regex]::Matches($js, 'filename:"([^"]+)"') |
    ForEach-Object { $_.Groups[1].Value } |
    Sort-Object -Unique
```

## Response headers & strict CSP (`game/web/_headers`)

[game/web/_headers](../game/web/_headers) sets cache, MIME, and strict
Content-Security-Policy headers (zero `'unsafe-inline'`, `frame-ancestors 'none'`):

| Path | Key Headers |
|---|---|
| `/`, `/index.html` | `Cache-Control: no-cache, must-revalidate`, `X-Content-Type-Options: nosniff`, strict `Content-Security-Policy` (`script-src 'self' 'wasm-unsafe-eval'; style-src 'self'; frame-ancestors 'none'`) |
| `/sw.js` | `Cache-Control: no-cache, must-revalidate`, `X-Content-Type-Options: nosniff` |
| `/shell.css`, `/shell.js` | `Cache-Control: public, max-age=0, must-revalidate`, `X-Content-Type-Options: nosniff` |
| `/manifest.webmanifest` | `Content-Type: application/manifest+json`, `Cache-Control: public, max-age=0, must-revalidate`, `X-Content-Type-Options: nosniff` |
| `/ManaClub.wasm`, `/ManaClub.data`, `/ManaClub.js` | `Cache-Control: public, max-age=0, must-revalidate`, `X-Content-Type-Options: nosniff` |
| `/duel_bgm.ogg`, `/boss_bgm.ogg`, `/cup_bgm.ogg`, `/puzzle_bgm.ogg`, `/victory_bgm.ogg` | `Cache-Control: public, max-age=0, must-revalidate`, `X-Content-Type-Options: nosniff` |

## PWA offline bundle, boot splash & shell resilience

- **Externalized flat ES-module shell (`game/web/shell.{html,css,js}` +
  `shell_{app,audio,bridge,dom,idbfs,overlays,sw,zip}.js`):** zero inline scripts,
  inline styles, or event-handler attributes. Includes streaming `.zip` import
  validation aligned with `game/zip_import.cpp` (strict lowercase extensions,
  `200:1` ratio cap) and `webglcontextlost`/`webglcontextrestored` recovery UI.
- **ARIA live narration & modal focus trap:** visually hidden `.sr-only`
  `#mc-aria-polite` (`role="status"`) and `#mc-aria-assertive` (`role="alert"`)
  regions updated via `window.ManaClubBridge.announce(text, assertive)`
  (`textContent`-only, 512-char surrogate-safe cap, 250 ms repeat suppression,
  clear-then-reannounce timer), plus capture-phase `Tab`/`Shift+Tab`/`Escape`
  and `focusin` trap on `#mc-modal` (`tabindex="-1"` fallback,
  `<main aria-hidden="true">` while open, `aria-describedby="mc-modal-hint"`).
- **Portrait boot splash:** zero-request inline SVG emblem proportioned to
  `288x512` with `role="progressbar"`, Emscripten
  `setStatus`/`monitorRunDependencies` phase tracking, and an `"Offline Ready"`
  Service Worker badge.
- **Mobile guards:** `black-translucent` status bar, `visualViewport` modal
  height clamping, session-dismissible mobile landscape `#mc-rotate-overlay`,
  iOS gesture/drag/select and `18 px` edge-swipe guards, synchronous Copy/Paste
  modal buttons (`maxlength="8192"` matching `MC2:` max code length), and
  `visibilitychange`/`pagehide`/`freeze` audio pause + IDBFS flush.
- **Atomic precaching (`game/web/sw.js` + `cmake/stamp_sw.cmake`):**
  `PRECACHE_URLS` covers `./`, `./index.html`, `./shell.css`, `./shell.js`,
  `./ManaClub.js`, `./ManaClub.wasm`, `./ManaClub.data`,
  `./manifest.webmanifest`, and all 3 icon PNGs; `OPTIONAL_AUDIO_URLS` warms
  the 5 lazy `.ogg` BGM tracks asynchronously after load. `stamp_sw.cmake`
  stamps `CACHE_NAME` with a 12-hex SHA-256 over `sw.js`,
  `ManaClub.html`/`index.html`, `shell.css`, `shell.js`, `ManaClub.js`,
  `ManaClub.wasm`, `ManaClub.data`, `manifest.webmanifest`, and all 3 icons.
- **Web Audio & Safari persistence:** handles `interrupted` recovery via
  `#mc-audio-toast`, requests `navigator.storage.persist()`, and displays a
  dismissible non-standalone WebKit storage warning banner (`#mc-storage-banner`)
  plus a Settings indicator.

## Deterministic builds

Root `CMakeLists.txt` and CMake staging/stamping scripts support reproducible
ManaClub builds without modifying `external/labrador`:

- **Source path prefix maps & reproducible link flags:** Clang/GCC/Emscripten
  pass `-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.` when supported; MSVC Release
  passes `/d1trimfile:${CMAKE_SOURCE_DIR}/`, `/Brepro`, and `/INCREMENTAL:NO`.
- **`SOURCE_DATE_EPOCH`:** set to a non-negative integer timestamp to enable
  deterministic staging/stamping checks in
  [cmake/stage_content.cmake](../cmake/stage_content.cmake) and
  [cmake/stamp_sw.cmake](../cmake/stamp_sw.cmake) (invalid values fail loudly).
  Both scripts sort file lists case-sensitively before computing SHA-256 stamps.
- **Optional caching & static analysis:** `-DMANACLUB_USE_CCACHE=ON` enables
  `sccache`/`ccache` (switching MSVC Debug/RelWithDebInfo to `/Z7`);
  `-DMANACLUB_ENABLE_CLANG_TIDY=ON` enables `.clang-tidy` (automatically turning
  off `MANACLUB_ENABLE_PCH`); `manaclub_format_check` checks `.clang-format`.

## Automated Web E2E smoke test & golden regression checks

Run the zero-dependency Node 22+ CDP test against
`out/build/wasm-release/web-dist/manaclub/`:

```powershell
node tools/web_e2e_smoke.mjs            # fast smoke test
node tools/web_e2e_smoke.mjs --full-e2e # CSP, splash, campaign, IDBFS, offline PWA, touch-drag, modal, zip-import UI & rotate checks
node tools/web_e2e_smoke.mjs --golden   # compare WebGL2 288x512 Title, Settings & StarterPicker against desktop golden PNGs
```

- **Desktop golden regression harness (`game/golden_capture.*`):** non-null
  native builds register `ManaClubGoldenTests`, running
  `ManaClub --golden-check --golden-dir tests/golden` via
  `Renderer::read_back_buffer()` across **15 checked-in frames** in
  `tests/golden/manifest.json` (`title_288x512`, `duel_288x512`, `duel_288x640`,
  `duel_colorblind_288x512`, `duel_lcd_288x512`, `duel_lcd_576x1024` [2x scale],
  `duel_crt_288x512`, `starter_picker_288x512`, `club_overworld_288x512`,
  `deck_builder_288x512`, `card_gallery_288x512`, `shop_288x512`,
  `settings_288x512`, `puzzle_288x512`, `skirmish_288x512`).
  Default tolerances: `max_channel_diff <= 4`, `diff_pixel_ratio <= 0.025`,
  `mean_abs_error <= 1.5`. Flags: `--golden-check` (verify), `--golden-update`
  (regenerate PNGs and `manifest.json`; mutually exclusive with
  `--golden-check`), `--golden-dir <path>` (default `tests/golden`), and
  `--golden-report <file>`.
- **Cross-backend WebGL2 golden comparison:** `web_e2e_smoke.mjs --golden
  [--golden-dir <path>]` compares **3 WebGL2 `288x512` frames** (`TitleState`,
  `SettingsState`, and `StarterPickerState`) against their desktop golden PNGs
  by downsampling to `36x64` RGB grids, requiring non-blank output,
  `mae <= 18.0`, `lumaCorr >= 0.85`, and `rgbCorr >= 0.85`.
- **Puzzle solvability CI gate (`ManaClubBalanceTool --mode puzzles`):**
  ```powershell
  out/build/x64-debug-null/ManaClubBalanceTool.exe --pack content/packs/demo --mode puzzles --puzzle-max-nodes 10000 --json --out out/puzzles.json
  ```
  Returns exit code `2` if any puzzle in `puzzles.json` cannot be solved within
  `--puzzle-max-nodes` (default `10000`, max `10000000`). Also supports
  `--mode limited` (`--limited-format`, `--pods`) and `--modifiers`.

## Desktop Release install bundles

- **Windows:** multi-size `game/icons/manaclub.ico` (`ICON_FILE`), DPI manifest,
  runtime DLLs, fonts, notices, and demo pack:
  ```powershell
  cmake --preset x64-release
  cmake --build --preset x64-release --target ManaClub
  cmake --install out/build/x64-release --prefix out/install/x64-release
  ```
- **Linux:** installs `manaclub.desktop` (`share/applications/`) and
  `manaclub.png` (`share/icons/hicolor/512x512/apps/`).
- **macOS:** generates/installs `Info.plist` (`com.manaclub.game`,
  `NSHighResolutionCapable`, `LSMinimumSystemVersion = 11.0`) and `icon-512.png`.
- Desktop save export/import and clipboard transfer work across both Windows
  and POSIX (`game/platform_transfer.cpp`, symlink-safe atomic backups under
  `<user_save_directory("ManaClub")>/backups/` + SDL3 clipboard guarded for
  headless builds).

## Strict release gates in `scripts/deploy_web.ps1`

Before calling `cf deploy`, [scripts/deploy_web.ps1](../scripts/deploy_web.ps1)
enforces 6 gates:

1. **Public-repo audit:** runs `python tools/audit_public_repo.py`.
2. **Required bundle files (14) & `_headers` validation:** checks `index.html`,
   `shell.css`, `shell.js`, `ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`,
   `manifest.webmanifest`, `icon-192.png`, `icon-512.png`,
   `apple-touch-icon.png`, `sw.js`, `_headers`, `NOTICE.txt`, and `BUILD.json`;
   verifies `must-revalidate`, `nosniff`, `application/manifest+json`, strict
   CSP (no `'unsafe-inline'`, requires `frame-ancestors 'none'`), and headers
   for any staged lazy BGM `.ogg` files.
3. **Exact `sw.js` SHA-256 stamp:** rejects unstamped `CACHE_PREFIX + "v1"` or
   mismatched hash against `stamp_sw.cmake` inputs.
4. **`BUILD.json` verification:** requires exact file list (no subdirs), byte
   lengths, and SHA-256 hashes; non-`-DryRun` deploys also require a 40-char
   `HEAD` commit SHA, `build_type == "Release"`, and `dirty == false`.
5. **Brotli quality-11 budgets:** `ManaClub.wasm` **1024 KiB**, `ManaClub.data`
   **2048 KiB**, `ManaClub.js` **128 KiB**, total bundle **3584 KiB**.
6. **Full Web E2E CDP gate:** runs `node tools/web_e2e_smoke.mjs --dir <dir> --full-e2e`.

## Dry run & deploy

```powershell
./scripts/deploy_web.ps1 -DryRun
./scripts/deploy_web.ps1 -Build -Message "Deploy demo build"
```

Useful flags: `-Build`, `-Preset <name>`, `-AssetsDir <path>`, `-DryRun`,
`-Message <text>`, `-Tag <tag>`.

## Automated CI & tagged releases

- **`.github/workflows/ci.yml`** runs on pushes to `master` and pull requests
  with `headless-build-and-test`, `native-release-and-materials`,
  `wasm-build-and-e2e` (including CDP `--full-e2e`), and the
  `sanitizers-asan-ubsan` matrix (Linux, macOS, Windows; Linux builds and runs
  all 6 split seeded libFuzzer targets: `fuzz_deck_code`, `fuzz_match_replay`,
  `fuzz_pack_loader`, `fuzz_resume_io`, `fuzz_save_io`, and `fuzz_zip_import`).
  Also runs enforcing `manaclub_format_check` and `.clang-tidy` checks. On same-repo pull
  requests, `deploy-web-preview` validates the bundle via
  `deploy_web.ps1 -DryRun -SkipE2E`, uploads a non-production Worker Version
  tagged/aliased `pr-<number>` via `cf workers versions create`, and comments
  the preview URL on the PR. On pushes to `master` (after all four build/test
  jobs pass), `deploy-web-prod` deploys live via `deploy_web.ps1`. Both deploy
  jobs skip cleanly if either `CLOUDFLARE_API_TOKEN` or `CLOUDFLARE_ACCOUNT_ID`
  is unset.
- **`.github/workflows/release.yml`** runs on `v*.*.*` tags (or manual
  `workflow_dispatch`), runs `tools/audit_public_repo.py`, builds and tests
  desktop Release bundles (`ManaClub-windows-x64.zip`,
  `ManaClub-linux-x64.tar.gz`, `ManaClub-macos.tar.gz`) plus
  `ManaClub-web-dist.zip` (with `web_e2e_smoke.mjs --full-e2e`), generates
  `SHA256SUMS.txt`, and publishes a GitHub Release (auto-marking tags
  containing `-` as prereleases).

## Real-device mobile QA checklist

Run this checklist on at least one physical **iOS Safari** and one **Android
Chrome** device (both browser tab and installed Home Screen / PWA standalone
mode) before cutting a public release:

- [ ] **Boot splash & CSP:** inline SVG portrait splash appears immediately
      with progress bar advancing cleanly through download/compile/start; zero
      CSP errors or blank frames.
- [ ] **Portrait layout & safe areas:** header/footer clear notch, Dynamic
      Island, and home-indicator safe areas on tall (`288x640`-class) screens;
      `#mc-rotate-overlay` appears in landscape and dismisses cleanly for the
      session.
- [ ] **Touch & gestures:** hand focus-spread fan, drag-to-cast,
      drag-to-attack/block, long-press Card Inspector, `18 px` iOS edge-swipe
      guard, and `TAP-ONLY` accessibility toggle all behave reliably.
- [ ] **Web Audio lifecycle:** first tap unlocks BGM/SFX; locking the screen or
      switching apps pauses audio cleanly; returning shows/clears `#mc-audio-toast`
      and resumes without crackle or stuck ducking.
- [ ] **Lazy BGM & offline PWA:** after first load, enable airplane mode and
      relaunch — cached shell loads with `"Offline Ready"` badge and hub/mode
      music plays without network errors.
- [ ] **IDBFS persistence & Safari warning:** non-standalone Safari displays
      the dismissible storage warning banner; campaign save and mid-duel resume
      survive force-closing and reopening the app.
- [ ] **Transfers, modals & accessibility:** Export/Import Save JSON and
      `MC2:` Copy/Paste modal buttons work synchronously; `visualViewport` keeps
      modal actions visible when the OS keyboard is open; `#mc-modal` traps
      `Tab`/`Shift+Tab` and returns focus on `Escape`; screen readers announce
      turn/phase/modal changes via `#mc-aria-polite` / `#mc-aria-assertive`.
- [ ] **Accessibility & display:** verify `COLORBLIND`, `HIGH CONTRAST`,
      `LARGE TEXT`, `LEFT-HANDED`, `REDUCE MOTION`, and `HANDHELD LCD`/`RETRO CRT`
      filters remain crisp and readable at device DPR.

## Verify the live site

```powershell
$base = "https://manaclub.<subdomain>.workers.dev"
foreach ($path in "/", "/shell.css", "/shell.js", "/sw.js", "/ManaClub.wasm", "/ManaClub.data") {
    $res = Invoke-WebRequest -Uri "$base$path" -Method Head -UseBasicParsing
    "{0} -> HTTP {1} ({2}; {3})" -f $path, [int]$res.StatusCode, $res.Headers["Content-Type"], $res.Headers["Cache-Control"]
}
```
