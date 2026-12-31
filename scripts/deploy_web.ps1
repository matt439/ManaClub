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

    $requiredFiles = @("index.html", "ManaClub.js", "ManaClub.wasm", "ManaClub.data")
    foreach ($file in $requiredFiles) {
        $fullPath = Join-Path $AssetsDir $file
        if (-not (Test-Path -LiteralPath $fullPath -PathType Leaf)) {
            throw "Missing required web bundle file: $fullPath. Run with -Build or build the '$Preset' ManaClub_web_dist target first."
        }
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
