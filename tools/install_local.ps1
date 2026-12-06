[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$GameDir
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $GameDir -PathType Container)) {
    Write-Error "GameDir does not exist or is not a directory: $GameDir"
    exit 1
}

$ResolvedGameDir = (Resolve-Path -LiteralPath $GameDir).Path
$RepoRoot = Split-Path -Parent $PSScriptRoot
$DllSource = Join-Path $RepoRoot "build-release\YandexWave.dll"
$ModSource = Join-Path $RepoRoot "mod"

if (-not (Test-Path -LiteralPath $DllSource -PathType Leaf)) {
    Write-Error "Missing release DLL: $DllSource. Build Release target YandexWave first."
    exit 1
}

$GameExe = Join-Path $ResolvedGameDir "bin\x64\Cyberpunk2077.exe"
if (-not (Test-Path -LiteralPath $GameExe -PathType Leaf)) {
    Write-Warning "Cyberpunk2077.exe was not found at $GameExe. Continuing installation into $ResolvedGameDir."
}

$FileCopies = @(
    @{
        Source = (Join-Path $ModSource "archive\pc\mod\YandexWave.archive")
        Dest   = (Join-Path $ResolvedGameDir "archive\pc\mod\YandexWave.archive")
    },
    @{
        Source = $DllSource
        Dest   = (Join-Path $ResolvedGameDir "red4ext\plugins\YandexWave\YandexWave.dll")
    },
    @{
        Source = (Join-Path $ModSource "red4ext\plugins\YandexWave\config.example.json")
        Dest   = (Join-Path $ResolvedGameDir "red4ext\plugins\YandexWave\config.example.json")
    },
    @{
        Source = (Join-Path $ModSource "red4ext\plugins\RadioXL\stations\YandexWave\station.json")
        Dest   = (Join-Path $ResolvedGameDir "red4ext\plugins\RadioXL\stations\YandexWave\station.json")
    },
    @{
        Source = (Join-Path $ModSource "r6\scripts\YandexWave\YandexWaveBridge.reds")
        Dest   = (Join-Path $ResolvedGameDir "r6\scripts\YandexWave\YandexWaveBridge.reds")
    },
    @{
        Source = (Join-Path $ModSource "r6\scripts\YandexWave\YandexWaveHudToast.reds")
        Dest   = (Join-Path $ResolvedGameDir "r6\scripts\YandexWave\YandexWaveHudToast.reds")
    },
    @{
        Source = (Join-Path $ModSource "r6\scripts\YandexWave\YandexWaveRadioSync.reds")
        Dest   = (Join-Path $ResolvedGameDir "r6\scripts\YandexWave\YandexWaveRadioSync.reds")
    },
    @{
        Source = (Join-Path $ModSource "r6\scripts\YandexWave\YandexWaveRadioPanel.reds")
        Dest   = (Join-Path $ResolvedGameDir "r6\scripts\YandexWave\YandexWaveRadioPanel.reds")
    }
)

foreach ($item in $FileCopies) {
    if (-not (Test-Path -LiteralPath $item.Source -PathType Leaf)) {
        Write-Error "Missing source deliverable: $($item.Source)"
        exit 1
    }
    $destParent = Split-Path -Parent $item.Dest
    if (-not (Test-Path -LiteralPath $destParent -PathType Container)) {
        New-Item -ItemType Directory -Path $destParent -Force | Out-Null
    }
    Copy-Item -LiteralPath $item.Source -Destination $item.Dest -Force
    Write-Output "Installed: $($item.Dest)"
}

$ConfigPath = Join-Path $ResolvedGameDir "red4ext\plugins\YandexWave\config.json"
if (Test-Path -LiteralPath $ConfigPath -PathType Leaf) {
    Write-Output "Preserved existing config.json (not overwritten): $ConfigPath"
} else {
    Write-Output "Next step: configure your OAuth token in $ConfigPath"
    Write-Output "  Run: python tools\get_yandex_token.py --game-dir `"$ResolvedGameDir`""
}

$AudioXlIni = Join-Path $ResolvedGameDir "red4ext\plugins\AudioXL\AudioXL.ini"
if (Test-Path -LiteralPath $AudioXlIni -PathType Leaf) {
    $iniText = Get-Content -LiteralPath $AudioXlIni -Raw -ErrorAction SilentlyContinue
    if ($iniText -notmatch "allowHttpConnections\s*=\s*true" -or $iniText -notmatch "allowedHost\s*=\s*127\.0\.0\.1") {
        Write-Warning "Check ${AudioXlIni}: ensure [Network] has allowHttpConnections = true and allowedHost = 127.0.0.1"
    }
} else {
    Write-Warning "AudioXL.ini not found at $AudioXlIni. Ensure AudioXL is installed and allows HTTP on 127.0.0.1."
}
