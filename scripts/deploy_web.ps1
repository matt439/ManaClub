[CmdletBinding()]
param(
    [switch]$Build,
    [string]$Preset = "wasm-release",
    [string]$AssetsDir = "",
    [switch]$DryRun,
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

        Write-Host "Configuring preset '$Preset'..."
        & cmake --preset $Preset
        if ($LASTEXITCODE -ne 0) {
            throw "cmake --preset $Preset failed with exit code $LASTEXITCODE."
        }

        Write-Host "Building target 'ManaClub_web_dist' for preset '$Preset'..."
        & cmake --build --preset $Preset --target ManaClub_web_dist
        if ($LASTEXITCODE -ne 0) {
            throw "cmake --build --preset $Preset --target ManaClub_web_dist failed with exit code $LASTEXITCODE."
        }
    }

    # All 9 PRECACHE_URLS assets ("./" and "./index.html" both map to index.html),
    # plus sw.js, Cloudflare _headers, and bundle metadata BUILD.json.
    $requiredFiles = @(
        "index.html",
        "ManaClub.js",
        "ManaClub.wasm",
        "ManaClub.data",
        "manifest.webmanifest",
        "icon-192.png",
        "icon-512.png",
        "apple-touch-icon.png",
        "sw.js",
        "_headers",
        "BUILD.json"
    )
    foreach ($file in $requiredFiles) {
        $fullPath = Join-Path $AssetsDir $file
        if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
            throw "Missing required web bundle file: $fullPath. Run with -Build or build the '$Preset' ManaClub_web_dist target first."
        }
    }

    $swPath = Join-Path $AssetsDir "sw.js"
    $swContent = Get-Content -LiteralPath $swPath -Raw -Encoding UTF8
    if ($swContent.Contains('CACHE_PREFIX + "v1"')) {
        throw "Service worker '$swPath' is unstamped (still contains 'CACHE_PREFIX + ""v1""'). Rebuild target 'ManaClub_web_dist' so ManaClub_stamp_sw runs."
    }

    $buildJsonPath = Join-Path $AssetsDir "BUILD.json"
    $buildInfo = Get-Content -LiteralPath $buildJsonPath -Raw -Encoding UTF8 | ConvertFrom-Json
    foreach ($requiredKey in @("build_type", "dirty", "files")) {
        if (-not ($buildInfo.PSObject.Properties.Name -contains $requiredKey)) {
            throw "BUILD.json is missing required field '$requiredKey': $buildJsonPath"
        }
    }

    $isClean = ($buildInfo.dirty -is [bool]) -and (-not $buildInfo.dirty)
    if (-not $DryRun) {
        if ($buildInfo.build_type -ne "Release") {
            throw "Refusing non-DryRun deploy: BUILD.json reports build_type='$($buildInfo.build_type)' (expected 'Release')."
        }
        if (-not $isClean) {
            throw "Refusing non-DryRun deploy: BUILD.json reports dirty='$($buildInfo.dirty)' (expected false)."
        }
    } elseif ($buildInfo.build_type -ne "Release" -or -not $isClean) {
        Write-Warning "BUILD.json reports build_type='$($buildInfo.build_type)', dirty='$($buildInfo.dirty)'. Non-DryRun deploys require build_type='Release' and dirty=false."
    }

    # Brotli bundle size budgets (quality 11 values recorded in BUILD.json).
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

    $cfCommand = Get-Command cf -ErrorAction SilentlyContinue
    if ($null -eq $cfCommand) {
        $cfCommand = Get-Command cloudflare -ErrorAction SilentlyContinue
    }
    if ($null -eq $cfCommand) {
        throw "Cloudflare CLI ('cf') was not found on PATH. Install it with: npm install --global cf"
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
