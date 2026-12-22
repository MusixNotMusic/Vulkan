[CmdletBinding()]
param(
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$textureDirectory = Join-Path $root 'assets/textures'
New-Item -ItemType Directory -Force -Path $textureDirectory | Out-Null

# Solar System Scope textures, CC BY 4.0:
# https://www.solarsystemscope.com/textures/
$textures = @(
    '2k_sun.jpg',
    '2k_mercury.jpg',
    '2k_venus_surface.jpg',
    '2k_earth_daymap.jpg',
    '2k_earth_clouds.jpg',
    '2k_mars.jpg',
    '2k_jupiter.jpg',
    '2k_saturn.jpg',
    '2k_saturn_ring_alpha.png',
    '2k_uranus.jpg',
    '2k_neptune.jpg',
    '2k_moon.jpg',
    '2k_stars_milky_way.jpg'
)

$downloaded = 0
foreach ($name in $textures) {
    $destination = Join-Path $textureDirectory $name
    if ((Test-Path $destination) -and -not $Force) {
        Write-Host "skip  $name" -ForegroundColor DarkGray
        continue
    }

    $url = "https://www.solarsystemscope.com/textures/download/$name"
    Write-Host "fetch $name" -ForegroundColor Cyan
    try {
        Invoke-WebRequest -Uri $url -OutFile $destination -UseBasicParsing -TimeoutSec 120
        $size = (Get-Item $destination).Length
        if ($size -lt 1024) {
            throw "Downloaded file is suspiciously small ($size bytes)."
        }
        Write-Host "  ok  $([math]::Round($size / 1KB)) KiB" -ForegroundColor Green
        $downloaded++
    } catch {
        if (Test-Path $destination) { Remove-Item -Force $destination }
        throw "Failed to download $name : $($_.Exception.Message)"
    }
}

Write-Host ""
Write-Host "Textures: $downloaded downloaded, source Solar System Scope (CC BY 4.0)." -ForegroundColor Yellow
Write-Host "See assets/textures/ATTRIBUTION.md for details." -ForegroundColor Yellow

if (-not (Test-Path (Join-Path $textureDirectory '..\disney_cloud\wdas_cloud_eighth_density.r8v'))) {
    Write-Host "note  WDAS cloud volume is missing; run tools/download_disney_cloud.py + tools/convert_disney_cloud.py" -ForegroundColor Yellow
}
