# Web Deployment (Cloudflare Workers Static Assets)

ManaClub's Emscripten (`wasm-release`) build produces a standalone static
bundle under `out/build/wasm-release/web-dist/manaclub/` (`index.html`,
`ManaClub.js`, `ManaClub.wasm`, `ManaClub.data`, `NOTICE.txt`, and
`BUILD.json`).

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
