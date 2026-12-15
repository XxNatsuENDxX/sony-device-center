param(
    [Parameter(Mandatory = $true)]
    [string]$Destination
)

$ErrorActionPreference = "Stop"

New-Item -ItemType Directory -Force -Path $Destination | Out-Null

$winRoot = $env:SystemRoot
if (-not $winRoot) {
    $winRoot = "C:\Windows"
}

$repoRoot = Join-Path $winRoot "System32\DriverStore\FileRepository"
$sourceDir = $null
$infSource = $null
$sysSource = $null

if (Test-Path $repoRoot) {
    $candidates = Get-ChildItem -Path $repoRoot -Directory -Filter "winusb.inf_*" -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTimeUtc -Descending
    foreach ($dir in $candidates) {
        $infCandidate = Join-Path $dir.FullName "winusb.inf"
        $sysCandidate = Join-Path $dir.FullName "winusb.sys"
        if ((Test-Path $infCandidate) -and (Test-Path $sysCandidate)) {
            $sourceDir = $dir.FullName
            $infSource = $infCandidate
            $sysSource = $sysCandidate
            break
        }
    }
}

if (-not $infSource) {
    $fallbackInf = Join-Path $winRoot "INF\winusb.inf"
    $fallbackSys = Join-Path $winRoot "System32\drivers\winusb.sys"
    if ((Test-Path $fallbackInf) -and (Test-Path $fallbackSys)) {
        $sourceDir = Join-Path $winRoot "INF"
        $infSource = $fallbackInf
        $sysSource = $fallbackSys
    }
}

if (-not $infSource -or -not $sysSource) {
    Write-Warning "Windows inbox WinUSB driver files were not found on this host; leaving '$Destination' empty for runtime download fallback."
    exit 0
}

Copy-Item -Force -Path $infSource -Destination (Join-Path $Destination "winusb.inf")
Copy-Item -Force -Path $sysSource -Destination (Join-Path $Destination "winusb.sys")

if ($sourceDir) {
    $cats = Get-ChildItem -Path $sourceDir -Filter "*.cat" -File -ErrorAction SilentlyContinue
    foreach ($cat in $cats) {
        Copy-Item -Force -Path $cat.FullName -Destination (Join-Path $Destination $cat.Name)
    }
}

$manifestLines = @(
    "Sony Device Center - Bundled WinUSB Driver Package"
    "GeneratedUtc: $((Get-Date).ToUniversalTime().ToString('o'))"
    "Source: $sourceDir"
    "Files:"
)
Get-ChildItem -Path $Destination -File | Where-Object { $_.Name -ne "winusb-manifest.txt" } | Sort-Object Name | ForEach-Object {
    $manifestLines += "  - $($_.Name) ($($_.Length) bytes)"
}
Set-Content -Path (Join-Path $Destination "winusb-manifest.txt") -Value $manifestLines -Encoding UTF8

Write-Host "Staged offline WinUSB driver package into $Destination"
