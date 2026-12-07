[CmdletBinding()]
param(
    [string]$Version = "1.0.0"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
$DllSource = Join-Path $RepoRoot "build-release\YandexWave.dll"
$ModSource = Join-Path $RepoRoot "mod"
$DistDir = Join-Path $RepoRoot "dist"
$StagingDir = Join-Path $DistDir "staging"
$ZipPath = Join-Path $DistDir ("CyberYandex-v{0}.zip" -f $Version)

$RequiredDeliverables = @(
    "archive/pc/mod/YandexWave.archive",
    "red4ext/plugins/YandexWave/YandexWave.dll",
    "red4ext/plugins/YandexWave/config.example.json",
    "red4ext/plugins/RadioXL/stations/YandexWave/station.json",
    "r6/scripts/YandexWave/YandexWaveBridge.reds",
    "r6/scripts/YandexWave/YandexWaveHudToast.reds",
    "r6/scripts/YandexWave/YandexWaveRadioSync.reds",
    "r6/scripts/YandexWave/YandexWaveRadioPanel.reds"
)

if (-not (Test-Path -LiteralPath $DllSource -PathType Leaf)) {
    Write-Error "Missing release DLL: $DllSource. Build Release target YandexWave first."
    exit 1
}

if (-not (Test-Path -LiteralPath $ModSource -PathType Container)) {
    Write-Error "Missing mod directory: $ModSource"
    exit 1
}

if (Test-Path -LiteralPath $StagingDir) {
    Remove-Item -LiteralPath $StagingDir -Recurse -Force
}
New-Item -ItemType Directory -Path $StagingDir -Force | Out-Null

foreach ($subTree in @("archive", "red4ext", "r6")) {
    $srcTree = Join-Path $ModSource $subTree
    if (-not (Test-Path -LiteralPath $srcTree -PathType Container)) {
        Write-Error "Missing required mod tree: $srcTree"
        exit 1
    }
    Copy-Item -LiteralPath $srcTree -Destination $StagingDir -Recurse -Force
}

$StagingPluginDir = Join-Path $StagingDir "red4ext\plugins\YandexWave"
New-Item -ItemType Directory -Path $StagingPluginDir -Force | Out-Null
Copy-Item -LiteralPath $DllSource -Destination (Join-Path $StagingPluginDir "YandexWave.dll") -Force

$UserReadme = Join-Path $RepoRoot "docs\release\README_CyberYandex.txt"
if (Test-Path -LiteralPath $UserReadme -PathType Leaf) {
    Copy-Item -LiteralPath $UserReadme -Destination (Join-Path $StagingDir "README_CyberYandex.txt") -Force
}

$InstallerBat = Join-Path $RepoRoot "tools\Install_CyberYandex.bat"
if (Test-Path -LiteralPath $InstallerBat -PathType Leaf) {
    Copy-Item -LiteralPath $InstallerBat -Destination (Join-Path $StagingDir "Install_CyberYandex.bat") -Force
}

# Secret and log hygiene check in staging
$ForbiddenFiles = @(Get-ChildItem -LiteralPath $StagingDir -Recurse -File | Where-Object {
    $_.Name -ieq "config.json" -or $_.Extension -ieq ".log"
})
if ($ForbiddenFiles.Count -gt 0) {
    $Paths = ($ForbiddenFiles | ForEach-Object { $_.FullName }) -join "; "
    Write-Error "Forbidden secret/log file(s) found in staging directory: $Paths"
    exit 1
}

# Verify all 8 required deliverables exist in staging
foreach ($rel in $RequiredDeliverables) {
    $winRel = $rel -replace "/", "\"
    $full = Join-Path $StagingDir $winRel
    if (-not (Test-Path -LiteralPath $full -PathType Leaf)) {
        Write-Error "Missing required deliverable in staging: $rel"
        exit 1
    }
}

if (Test-Path -LiteralPath $ZipPath) {
    Remove-Item -LiteralPath $ZipPath -Force
}

Compress-Archive -Path (Join-Path $StagingDir "*") -DestinationPath $ZipPath -Force

# Verify zip contents directly
Add-Type -AssemblyName System.IO.Compression.FileSystem
$Archive = [System.IO.Compression.ZipFile]::OpenRead($ZipPath)
try {
    $EntryPaths = @($Archive.Entries | Where-Object { $_.Name -ne "" } | ForEach-Object {
        $_.FullName -replace "\\", "/"
    })
}
finally {
    $Archive.Dispose()
}

$ForbiddenZipEntries = @($EntryPaths | Where-Object {
    $leaf = [System.IO.Path]::GetFileName($_)
    $leaf -ieq "config.json" -or $leaf.ToLowerInvariant().EndsWith(".log")
})
if ($ForbiddenZipEntries.Count -gt 0) {
    Write-Error ("Forbidden secret/log entry found in zip: " + ($ForbiddenZipEntries -join ", "))
    exit 1
}

foreach ($rel in $RequiredDeliverables) {
    if ($EntryPaths -notcontains $rel) {
        Write-Error "Missing required deliverable in zip: $rel"
        exit 1
    }
}

$ZipInfo = Get-Item -LiteralPath $ZipPath
Write-Output ("Packaged {0} ({1} bytes)" -f $ZipPath, $ZipInfo.Length)
Write-Output "Verified deliverables ($($RequiredDeliverables.Count)):"
foreach ($rel in $RequiredDeliverables) {
    Write-Output "  [OK] $rel"
}
Write-Output "Secret hygiene check: 0 config.json files, 0 *.log files."

$Hash = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash
$HashPath = "$ZipPath.sha256"
Set-Content -LiteralPath $HashPath -Value ("{0}  {1}" -f $Hash, (Split-Path -Leaf $ZipPath)) -Encoding ascii
Write-Output "SHA256: $Hash"
