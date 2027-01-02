[CmdletBinding()]
param(
    [switch]$Build,
    [string]$Preset = "wasm-release",
    [string]$AssetsDir = "",
    [switch]$DryRun,
    [switch]$SkipE2E,
    [string]$Message = "",
    [string]$Tag = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($AssetsDir)) {
    $AssetsDir = Join-Path $repoRoot "out/build/$Preset/web-dist/manaclub"
} elseif (-not [System.IO.Path]::IsPathRooted($AssetsDir)) {
    $AssetsDir = Join-Path $repoRoot $AssetsDir
}

Push-Location $repoRoot
try {
    if ($Build) {
        if ([string]::IsNullOrWhiteSpace($env:EMSDK)) {
            throw "EMSDK environment variable is not set. Activate your Emscripten SDK before running with -Build."
        }
        if ([string]::IsNullOrWhiteSpace($env:VCPKG_ROOT)) {
            throw "VCPKG_ROOT environment variable is not set."
        }

        Write-Host "Configuring preset '$Preset' with MANACLUB_BUNDLE_ONLY_ACTIVE=ON..."
        & cmake --preset $Preset -DMANACLUB_BUNDLE_ONLY_ACTIVE=ON
        if ($LASTEXITCODE -ne 0) {
            throw "cmake --preset $Preset failed with exit code $LASTEXITCODE."
        }

        Write-Host "Building target 'ManaClub_web_dist' for preset '$Preset'..."
        & cmake --build --preset $Preset --target ManaClub_web_dist
        if ($LASTEXITCODE -ne 0) {
            throw "cmake --build --preset $Preset --target ManaClub_web_dist failed with exit code $LASTEXITCODE."
        }
    }

    # 1. Public-repo IP boundary & PNG palette gate.
    $pyCmd = Get-Command python -ErrorAction SilentlyContinue
    if ($null -eq $pyCmd) {
        $pyCmd = Get-Command python3 -ErrorAction SilentlyContinue
    }
    if ($null -eq $pyCmd) {
        throw "Python interpreter ('python' or 'python3') was not found on PATH; required to run tools/audit_public_repo.py."
    }
    Write-Host "Running public-repo audit (tools/audit_public_repo.py)..."
    & $pyCmd.Source (Join-Path $repoRoot "tools/audit_public_repo.py")
    if ($LASTEXITCODE -ne 0) {
        throw "tools/audit_public_repo.py failed with exit code $LASTEXITCODE."
    }

    # All PRECACHE_URLS assets ("./" and "./index.html" both map to index.html),
    # plus sw.js, Cloudflare _headers, NOTICE.txt, and bundle metadata BUILD.json.
    $requiredFiles = @(
        "index.html",
        "shell.css",
        "shell.js",
        "shell_app.js",
        "shell_dom.js",
        "shell_idbfs.js",
        "shell_audio.js",
        "shell_overlays.js",
        "shell_bridge.js",
        "shell_zip.js",
        "shell_sw.js",
        "ManaClub.js",
        "ManaClub.wasm",
        "ManaClub.data",
        "manifest.webmanifest",
        "icon-192.png",
        "icon-512.png",
        "apple-touch-icon.png",
        "sw.js",
        "_headers",
        "NOTICE.txt",
        "BUILD.json"
    )
    foreach ($file in $requiredFiles) {
        $fullPath = Join-Path $AssetsDir $file
        if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
            throw "Missing required web bundle file: $fullPath. Run with -Build or build the '$Preset' ManaClub_web_dist target first."
        }
    }

    # Browser Pack Studio files staged separately under studio/ (excluded from
    # player PWA ManaClub.data, sw.js precache, and root BUILD.json budgets).
    $requiredStudioFiles = @(
        "studio/index.html",
        "studio/studio.css",
        "studio/studio.js",
        "studio/studio_worker.js",
        "studio/studio_zip.js",
        "studio/ManaClubStudioCore.js",
        "studio/ManaClubStudioCore.wasm"
    )
    $studioDir = Join-Path $AssetsDir "studio"
    if (-not (Test-Path -LiteralPath $studioDir -PathType Container)) {
        throw "Missing required Browser Pack Studio directory: $studioDir. Rebuild target 'ManaClub_web_dist' so ManaClub_stage_studio runs."
    }
    $studioUnexpectedDirs = @(Get-ChildItem -LiteralPath $studioDir -Directory)
    if ($studioUnexpectedDirs.Count -gt 0) {
        throw "Unexpected subdirectories inside '$studioDir': $($studioUnexpectedDirs.Name -join ', ')"
    }
    [string[]]$expectedStudioNames = @($requiredStudioFiles | ForEach-Object { Split-Path -Leaf $_ })
    [System.Array]::Sort($expectedStudioNames, [System.StringComparer]::Ordinal)
    [string[]]$actualStudioNames = @(Get-ChildItem -LiteralPath $studioDir -File | ForEach-Object { $_.Name })
    [System.Array]::Sort($actualStudioNames, [System.StringComparer]::Ordinal)
    if (($actualStudioNames -join "`n") -ne ($expectedStudioNames -join "`n")) {
        throw "Browser Pack Studio file list mismatch in '$studioDir'.`n  On disk:  $($actualStudioNames -join ', ')`n  Expected: $($expectedStudioNames -join ', ')"
    }
    foreach ($studioFile in $requiredStudioFiles) {
        $fullStudioPath = Join-Path $AssetsDir $studioFile
        if (-not (Test-Path -LiteralPath $fullStudioPath -PathType Leaf)) {
            throw "Missing required Browser Pack Studio file: $fullStudioPath. Rebuild target 'ManaClub_web_dist' so ManaClub_stage_studio runs."
        }
        $studioItem = Get-Item -LiteralPath $fullStudioPath
        if ([int64]$studioItem.Length -le 0) {
            throw "Browser Pack Studio file is empty: $fullStudioPath"
        }
    }
    $studioWasmWarnBytes = [int64](3 * 1024 * 1024)
    $studioWasmMaxBytes = [int64](6 * 1024 * 1024)
    $studioWasmBytes = [int64](Get-Item -LiteralPath (Join-Path $AssetsDir "studio/ManaClubStudioCore.wasm")).Length
    Write-Host ("Studio WASM size: {0} B ({1:N1} KiB raw, {2:N1} KiB warn / {3:N1} KiB cap)" -f $studioWasmBytes, ($studioWasmBytes / 1024.0), ($studioWasmWarnBytes / 1024.0), ($studioWasmMaxBytes / 1024.0))
    if ($studioWasmBytes -gt $studioWasmMaxBytes) {
        throw "studio/ManaClubStudioCore.wasm ($studioWasmBytes B) exceeds size cap of $studioWasmMaxBytes B."
    } elseif ($studioWasmBytes -gt $studioWasmWarnBytes) {
        Write-Warning "studio/ManaClubStudioCore.wasm ($studioWasmBytes B) exceeds warning threshold of $studioWasmWarnBytes B."
    }

    # 2. Verify Cloudflare _headers directives for cache invalidation and MIME safety.
    $headersPath = Join-Path $AssetsDir "_headers"
    $headersRaw = Get-Content -LiteralPath $headersPath -Raw -Encoding UTF8
    $headerSections = @{}
    $currentSection = ""
    foreach ($rawLine in ($headersRaw -split "`r?`n")) {
        $trimmed = $rawLine.Trim()
        if ([string]::IsNullOrWhiteSpace($trimmed) -or $trimmed.StartsWith("#")) {
            continue
        }
        if ($trimmed.StartsWith("/")) {
            $currentSection = $trimmed
            if (-not $headerSections.ContainsKey($currentSection)) {
                $headerSections[$currentSection] = @()
            }
        } elseif ($currentSection -ne "") {
            $headerSections[$currentSection] += $trimmed
        }
    }
    $requiredHeaderRoutes = @(
        "/",
        "/index.html",
        "/shell.css",
        "/shell.js",
        "/shell_app.js",
        "/shell_dom.js",
        "/shell_idbfs.js",
        "/shell_audio.js",
        "/shell_overlays.js",
        "/shell_bridge.js",
        "/shell_zip.js",
        "/shell_sw.js",
        "/sw.js",
        "/manifest.webmanifest",
        "/icon-192.png",
        "/icon-512.png",
        "/apple-touch-icon.png",
        "/ManaClub.wasm",
        "/ManaClub.data",
        "/ManaClub.js",
        "/studio/",
        "/studio/index.html",
        "/studio/studio.css",
        "/studio/studio.js",
        "/studio/studio_worker.js",
        "/studio/studio_zip.js",
        "/studio/ManaClubStudioCore.js",
        "/studio/ManaClubStudioCore.wasm"
    )
    foreach ($route in $requiredHeaderRoutes) {
        if (-not $headerSections.ContainsKey($route)) {
            throw "_headers is missing required route section '$route': $headersPath"
        }
        $lines = $headerSections[$route]
        if (-not ($lines | Where-Object { $_ -match '^Cache-Control:\s*.*must-revalidate' })) {
            throw "_headers route '$route' must specify Cache-Control with must-revalidate."
        }
        if (-not ($lines | Where-Object { $_ -match '^X-Content-Type-Options:\s*nosniff$' })) {
            throw "_headers route '$route' must specify 'X-Content-Type-Options: nosniff'."
        }
    }
    foreach ($cspRoute in @("/", "/index.html", "/studio/", "/studio/index.html")) {
        $cspLines = @($headerSections[$cspRoute] | Where-Object { $_ -match '^Content-Security-Policy:\s*' })
        if ($cspLines.Count -eq 0) {
            throw "_headers route '$cspRoute' must specify a Content-Security-Policy header."
        }
        $cspValue = $cspLines[0]
        if ($cspValue -match "'unsafe-inline'") {
            throw "_headers route '$cspRoute' Content-Security-Policy must not allow 'unsafe-inline'."
        }
        if ($cspValue -notmatch "frame-ancestors\s+'none'") {
            throw "_headers route '$cspRoute' Content-Security-Policy must include frame-ancestors 'none'."
        }
        if ($cspRoute.StartsWith("/studio/")) {
            if ($cspValue -notmatch "script-src\s+'self'\s+'wasm-unsafe-eval'") {
                throw "_headers route '$cspRoute' Content-Security-Policy must include script-src 'self' 'wasm-unsafe-eval'."
            }
            if ($cspValue -notmatch "worker-src\s+'self'") {
                throw "_headers route '$cspRoute' Content-Security-Policy must include worker-src 'self'."
            }
        }
        $refLines = @($headerSections[$cspRoute] | Where-Object { $_ -match '^Referrer-Policy:\s*strict-origin-when-cross-origin$' })
        if ($refLines.Count -eq 0) {
            throw "_headers route '$cspRoute' must specify 'Referrer-Policy: strict-origin-when-cross-origin'."
        }
        $permLines = @($headerSections[$cspRoute] | Where-Object { $_ -match '^Permissions-Policy:\s*' })
        if ($permLines.Count -eq 0) {
            throw "_headers route '$cspRoute' must specify a Permissions-Policy header."
        }
        $permValue = $permLines[0]
        foreach ($disabledFeature in @("camera=\(\)", "microphone=\(\)", "geolocation=\(\)", "payment=\(\)", "usb=\(\)")) {
            if ($permValue -notmatch $disabledFeature) {
                throw "_headers route '$cspRoute' Permissions-Policy must disable '$($disabledFeature -replace '\\', '')'."
            }
        }
        foreach ($allowedFeature in @("gamepad=\(\)", "fullscreen=\(\)", "clipboard-read=\(\)", "clipboard-write=\(\)")) {
            if ($permValue -match $allowedFeature) {
                throw "_headers route '$cspRoute' Permissions-Policy must not disable '$($allowedFeature -replace '\\', '')'."
            }
        }
    }
    if (-not ($headerSections["/manifest.webmanifest"] | Where-Object { $_ -match '^Content-Type:\s*application/manifest\+json$' })) {
        throw "_headers route '/manifest.webmanifest' must specify 'Content-Type: application/manifest+json'."
    }
    foreach ($noCacheRoute in @("/", "/index.html", "/sw.js", "/studio/", "/studio/index.html")) {
        if (-not ($headerSections[$noCacheRoute] | Where-Object { $_ -match '^Cache-Control:\s*no-cache,\s*must-revalidate$' })) {
            throw "_headers route '$noCacheRoute' must specify 'Cache-Control: no-cache, must-revalidate'."
        }
    }
    # Require explicit cache/MIME safety headers for any lazily staged BGM files.
    $lazyBgmFiles = @(
        "duel_bgm.ogg",
        "boss_bgm.ogg",
        "cup_bgm.ogg",
        "puzzle_bgm.ogg",
        "victory_bgm.ogg",
        "spire_bgm.ogg",
        "duel_tension_stem.ogg",
        "duel_low_life_stem.ogg"
    )
    foreach ($lazyBgm in $lazyBgmFiles) {
        if (Test-Path -LiteralPath (Join-Path $AssetsDir $lazyBgm) -PathType Leaf) {
            $route = "/$lazyBgm"
            if (-not $headerSections.ContainsKey($route)) {
                throw "_headers is missing required route section '$route' for staged lazy BGM: $headersPath"
            }
            $lines = $headerSections[$route]
            if (-not ($lines | Where-Object { $_ -match '^Cache-Control:\s*.*must-revalidate' })) {
                throw "_headers route '$route' must specify Cache-Control with must-revalidate."
            }
            if (-not ($lines | Where-Object { $_ -match '^X-Content-Type-Options:\s*nosniff$' })) {
                throw "_headers route '$route' must specify 'X-Content-Type-Options: nosniff'."
            }
        }
    }

    # 3. Verify exact sw.js content hash matching cmake/stamp_sw.cmake
    #    (sorted case-sensitively by label, formatted as "<label> <sha256>\n",
    #    including any staged lazy BGM .ogg files).
    $swPath = Join-Path $AssetsDir "sw.js"
    $swContent = Get-Content -LiteralPath $swPath -Raw -Encoding UTF8
    if ($swContent.Contains('CACHE_PREFIX + "v1"')) {
        throw "Service worker '$swPath' is unstamped (still contains 'CACHE_PREFIX + ""v1""'). Rebuild target 'ManaClub_web_dist' so ManaClub_stamp_sw runs."
    }
    if ($swContent.Contains("/*__MANACLUB_OPTIONAL_AUDIO_URLS__*/")) {
        throw "Service worker '$swPath' is unstamped (still contains '/*__MANACLUB_OPTIONAL_AUDIO_URLS__*/'). Rebuild target 'ManaClub_web_dist' so ManaClub_stamp_sw runs."
    }
    $optAudioMatch = [regex]::Match($swContent, 'const\s+OPTIONAL_AUDIO_URLS\s*=\s*\[(?<entries>[^\]]*)\];')
    if (-not $optAudioMatch.Success) {
        throw "Service worker '$swPath' is missing a valid OPTIONAL_AUDIO_URLS array declaration."
    }
    [string[]]$swOptionalAudioEntries = @(
        [regex]::Matches($optAudioMatch.Groups["entries"].Value, '"([^"]+)"') |
        ForEach-Object { $_.Groups[1].Value }
    )
    [string[]]$expectedOptionalAudioEntries = @(
        Get-ChildItem -LiteralPath $AssetsDir -File -Filter "*.ogg" |
        ForEach-Object { "./$($_.Name)" }
    )
    [System.Array]::Sort($swOptionalAudioEntries, [System.StringComparer]::Ordinal)
    [System.Array]::Sort($expectedOptionalAudioEntries, [System.StringComparer]::Ordinal)
    if (($swOptionalAudioEntries -join "`n") -ne ($expectedOptionalAudioEntries -join "`n")) {
        throw "Service worker OPTIONAL_AUDIO_URLS mismatch in '$swPath'.`n  Stamped: [$($swOptionalAudioEntries -join ', ')]`n  Staged:  [$($expectedOptionalAudioEntries -join ', ')]"
    }
    $swHashMap = @{
        "sw.js"                = (Join-Path $repoRoot "game/web/sw.js")
        "index.html"           = (Join-Path $AssetsDir "index.html")
        "shell.css"            = (Join-Path $AssetsDir "shell.css")
        "shell.js"             = (Join-Path $AssetsDir "shell.js")
        "shell_app.js"         = (Join-Path $AssetsDir "shell_app.js")
        "shell_dom.js"         = (Join-Path $AssetsDir "shell_dom.js")
        "shell_idbfs.js"       = (Join-Path $AssetsDir "shell_idbfs.js")
        "shell_audio.js"       = (Join-Path $AssetsDir "shell_audio.js")
        "shell_overlays.js"    = (Join-Path $AssetsDir "shell_overlays.js")
        "shell_bridge.js"      = (Join-Path $AssetsDir "shell_bridge.js")
        "shell_zip.js"         = (Join-Path $AssetsDir "shell_zip.js")
        "shell_sw.js"          = (Join-Path $AssetsDir "shell_sw.js")
        "ManaClub.js"          = (Join-Path $AssetsDir "ManaClub.js")
        "ManaClub.wasm"        = (Join-Path $AssetsDir "ManaClub.wasm")
        "ManaClub.data"        = (Join-Path $AssetsDir "ManaClub.data")
        "manifest.webmanifest" = (Join-Path $AssetsDir "manifest.webmanifest")
        "icon-192.png"         = (Join-Path $AssetsDir "icon-192.png")
        "icon-512.png"         = (Join-Path $AssetsDir "icon-512.png")
        "apple-touch-icon.png" = (Join-Path $AssetsDir "apple-touch-icon.png")
    }
    foreach ($lazyBgm in $lazyBgmFiles) {
        $lazyBgmPath = Join-Path $AssetsDir $lazyBgm
        if (Test-Path -LiteralPath $lazyBgmPath -PathType Leaf) {
            $swHashMap[$lazyBgm] = $lazyBgmPath
        }
    }
    [string[]]$swLabels = @($swHashMap.Keys)
    [System.Array]::Sort($swLabels, [System.StringComparer]::Ordinal)
    $combinedHashes = ""
    foreach ($label in $swLabels) {
        $hashFile = $swHashMap[$label]
        if (-not (Test-Path -LiteralPath $hashFile -PathType Leaf)) {
            throw "Missing sw.js hash input file: $hashFile"
        }
        $fileHash = (Get-FileHash -LiteralPath $hashFile -Algorithm SHA256).Hash.ToLowerInvariant()
        $combinedHashes += "$label $fileHash`n"
    }
    $sha256 = [System.Security.Cryptography.SHA256]::Create()
    try {
        $combinedBytes = [System.Text.Encoding]::UTF8.GetBytes($combinedHashes)
        $digestBytes = $sha256.ComputeHash($combinedBytes)
        $expectedShortHash = ([System.BitConverter]::ToString($digestBytes) -replace "-", "").ToLowerInvariant().Substring(0, 12)
    } finally {
        $sha256.Dispose()
    }
    $expectedCacheLine = "const CACHE_NAME = CACHE_PREFIX + `"$expectedShortHash`";"
    if (-not $swContent.Contains($expectedCacheLine)) {
        throw "Service worker hash mismatch in '$swPath': expected '$expectedCacheLine'. Rebuild target 'ManaClub_web_dist' so ManaClub_stamp_sw matches bundle artifacts."
    }

    # 4. Validate BUILD.json metadata, commit, exact file list, bytes, and SHA-256 hashes.
    $buildJsonPath = Join-Path $AssetsDir "BUILD.json"
    $buildInfo = Get-Content -LiteralPath $buildJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
    foreach ($requiredKey in @("commit", "build_type", "dirty", "files")) {
        if (-not ($buildInfo.PSObject.Properties.Name -contains $requiredKey)) {
            throw "BUILD.json is missing required field '$requiredKey': $buildJsonPath"
        }
    }

    $commitStr = [string]$buildInfo.commit
    $isValidCommit = $commitStr -match '^[0-9a-f]{40}$'
    $isClean = ($buildInfo.dirty -is [bool]) -and (-not $buildInfo.dirty)
    if (-not $DryRun) {
        if (-not $isValidCommit) {
            throw "Refusing non-DryRun deploy: BUILD.json commit='$commitStr' is not a 40-char git SHA."
        }
        $headCommitRaw = & git rev-parse --verify HEAD
        if ($LASTEXITCODE -ne 0 -or $null -eq $headCommitRaw -or [string]::IsNullOrWhiteSpace([string]$headCommitRaw)) {
            throw "Refusing non-DryRun deploy: failed to resolve git HEAD commit via 'git rev-parse --verify HEAD'."
        }
        $headCommit = ([string]$headCommitRaw).Trim().ToLowerInvariant()
        if ($commitStr.ToLowerInvariant() -ne $headCommit) {
            throw "Refusing non-DryRun deploy: BUILD.json commit='$commitStr' does not match HEAD '$headCommit'."
        }
        if ($buildInfo.build_type -ne "Release") {
            throw "Refusing non-DryRun deploy: BUILD.json reports build_type='$($buildInfo.build_type)' (expected 'Release')."
        }
        if (-not $isClean) {
            throw "Refusing non-DryRun deploy: BUILD.json reports dirty='$($buildInfo.dirty)' (expected false)."
        }
    } elseif (-not $isValidCommit -or $buildInfo.build_type -ne "Release" -or -not $isClean) {
        Write-Warning "BUILD.json reports commit='$commitStr', build_type='$($buildInfo.build_type)', dirty='$($buildInfo.dirty)'. Non-DryRun deploys require a clean HEAD Release build."
    }

    $actualFiles = @(Get-ChildItem -LiteralPath $AssetsDir -File | Where-Object { $_.Name -ne "BUILD.json" } | ForEach-Object { $_.Name } | Sort-Object)
    $recordedFiles = @($buildInfo.files.PSObject.Properties | ForEach-Object { $_.Name } | Sort-Object)
    $unexpectedDirs = @(Get-ChildItem -LiteralPath $AssetsDir -Directory | Where-Object { $_.Name -ne "studio" })
    if ($unexpectedDirs.Count -gt 0) {
        throw "Unexpected subdirectories inside bundle '$AssetsDir' (only 'studio/' is allowed): $($unexpectedDirs.Name -join ', ')"
    }
    $studioRecorded = @($recordedFiles | Where-Object { $_ -match '^studio([\\/]|$)' })
    if ($studioRecorded.Count -gt 0) {
        throw "Root BUILD.json must remain isolated from 'studio/' assets; found: $($studioRecorded -join ', ')"
    }
    if (($actualFiles -join "`n") -ne ($recordedFiles -join "`n")) {
        throw "BUILD.json file list mismatch.`n  On disk:  $($actualFiles -join ', ')`n  Recorded: $($recordedFiles -join ', ')"
    }
    foreach ($prop in ($buildInfo.files.PSObject.Properties | Sort-Object Name)) {
        $fileName = $prop.Name
        $record = $prop.Value
        foreach ($field in @("bytes", "brotli", "sha256")) {
            if (-not ($record.PSObject.Properties.Name -contains $field)) {
                throw "BUILD.json entry '$fileName' is missing required field '$field'."
            }
        }
        $diskPath = Join-Path $AssetsDir $fileName
        $diskItem = Get-Item -LiteralPath $diskPath
        if ([int64]$diskItem.Length -ne [int64]$record.bytes) {
            throw "BUILD.json byte size mismatch for '$fileName': disk=$($diskItem.Length), recorded=$($record.bytes)."
        }
        $diskHash = (Get-FileHash -LiteralPath $diskPath -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($diskHash -ne ([string]$record.sha256).ToLowerInvariant()) {
            throw "BUILD.json sha256 mismatch for '$fileName': disk=$diskHash, recorded=$($record.sha256)."
        }
    }

    # 5. Brotli bundle size budgets (quality 11 values recorded in BUILD.json).
    $brotliBudgets = [ordered]@{
        "ManaClub.wasm" = [int64](1024 * 1024)   # 1024 KiB (1 MiB)
        "ManaClub.data" = [int64](2048 * 1024)   # 2048 KiB (2 MiB)
        "ManaClub.js"   = [int64](128 * 1024)    # 128 KiB
    }
    $totalBrotliBudget = [int64](3584 * 1024)    # 3584 KiB (3.5 MiB)

    foreach ($budgetFile in $brotliBudgets.Keys) {
        if (-not ($buildInfo.files.PSObject.Properties.Name -contains $budgetFile)) {
            throw "BUILD.json is missing Brotli budget entry '$budgetFile': $buildJsonPath"
        }
    }

    $totalBrotli = [int64]0
    $budgetViolations = @()
    Write-Host "Bundle Brotli sizes (from BUILD.json):"
    foreach ($prop in ($buildInfo.files.PSObject.Properties | Sort-Object Name)) {
        $fileName = $prop.Name
        $record = $prop.Value
        if (-not ($record.PSObject.Properties.Name -contains "brotli")) {
            throw "BUILD.json entry '$fileName' is missing required field 'brotli'."
        }
        $brotliBytes = [int64]$record.brotli
        $totalBrotli += $brotliBytes
        if ($brotliBudgets.Contains($fileName)) {
            $budgetBytes = [int64]$brotliBudgets[$fileName]
            $pct = [math]::Round(($brotliBytes * 100.0) / $budgetBytes, 1)
            Write-Host ("  {0,-24} {1,9} B ({2,6:N1} KiB / {3:N0} KiB budget, {4,5:N1}%)" -f $fileName, $brotliBytes, ($brotliBytes / 1024.0), ($budgetBytes / 1024.0), $pct)
            if ($brotliBytes -gt $budgetBytes) {
                $budgetViolations += ("{0}: {1} B exceeds Brotli budget of {2} B" -f $fileName, $brotliBytes, $budgetBytes)
            }
        } else {
            Write-Host ("  {0,-24} {1,9} B ({2,6:N1} KiB)" -f $fileName, $brotliBytes, ($brotliBytes / 1024.0))
        }
    }
    $totalPct = [math]::Round(($totalBrotli * 100.0) / $totalBrotliBudget, 1)
    Write-Host ("  {0,-24} {1,9} B ({2,6:N1} KiB / {3:N0} KiB budget, {4,5:N1}%)" -f "TOTAL", $totalBrotli, ($totalBrotli / 1024.0), ($totalBrotliBudget / 1024.0), $totalPct)
    if ($totalBrotli -gt $totalBrotliBudget) {
        $budgetViolations += ("TOTAL: {0} B exceeds Brotli budget of {1} B" -f $totalBrotli, $totalBrotliBudget)
    }
    if ($budgetViolations.Count -gt 0) {
        throw ("Brotli bundle size budget exceeded:`n  - " + ($budgetViolations -join "`n  - "))
    }

    # 6. Full Web E2E CDP verification gate (skippable when caller already ran it).
    if (-not $SkipE2E) {
        $nodeCmd = Get-Command node -ErrorAction SilentlyContinue
        if ($null -eq $nodeCmd) {
            throw "Node.js 22+ ('node') was not found on PATH; required to run tools/web_e2e_smoke.mjs."
        }
        Write-Host "Running Web E2E gate (tools/web_e2e_smoke.mjs --full-e2e)..."
        & $nodeCmd.Source (Join-Path $repoRoot "tools/web_e2e_smoke.mjs") --dir $AssetsDir --full-e2e
        if ($LASTEXITCODE -ne 0) {
            throw "tools/web_e2e_smoke.mjs --full-e2e failed with exit code $LASTEXITCODE."
        }
    } else {
        Write-Host "Skipping Web E2E gate (-SkipE2E)."
    }

    $cfCommand = Get-Command cf -ErrorAction SilentlyContinue
    if ($null -eq $cfCommand) {
        $cfCommand = Get-Command cloudflare -ErrorAction SilentlyContinue
    }
    if ($null -eq $cfCommand) {
        throw "Cloudflare CLI ('cf') was not found on PATH. Install it with: npm install --global cf@1.3.0"
    }

    $deployArgs = @("deploy", $AssetsDir)
    if ($DryRun) {
        $deployArgs += "--dry-run"
    }
    if (-not [string]::IsNullOrWhiteSpace($Message)) {
        $deployArgs += @("--message", $Message)
    }
    if (-not [string]::IsNullOrWhiteSpace($Tag)) {
        $deployArgs += @("--tag", $Tag)
    }

    Write-Host "Running: $($cfCommand.Name) $($deployArgs -join ' ')"
    & $cfCommand.Source @deployArgs
    if ($LASTEXITCODE -ne 0) {
        throw "cf deploy failed with exit code $LASTEXITCODE."
    }
}
finally {
    Pop-Location
}
