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

# Terrain Forest: ambientCG Grass004 color map (CC0).
# https://ambientcg.com/view?id=Grass004
$grassDestination = Join-Path $textureDirectory 'terrain_grass.jpg'
if ((Test-Path $grassDestination) -and -not $Force) {
    Write-Host "skip  terrain_grass.jpg" -ForegroundColor DarkGray
} else {
    $work = Join-Path ([System.IO.Path]::GetTempPath()) 'VulkanFramework-Grass004'
    $zip = Join-Path $work 'Grass004_2K-JPG.zip'
    if (Test-Path $work) { Remove-Item -Recurse -Force $work }
    New-Item -ItemType Directory -Force -Path $work | Out-Null

    Write-Host "fetch Grass004_2K-JPG.zip" -ForegroundColor Cyan
    try {
        Invoke-WebRequest -Uri 'https://ambientcg.com/get?file=Grass004_2K-JPG.zip' -OutFile $zip `
            -UseBasicParsing -TimeoutSec 180
        Expand-Archive -Path $zip -DestinationPath $work -Force
        $colorMap = Get-ChildItem -Path $work -Recurse -File -Filter '*Color*' |
            Where-Object { $_.Extension -in '.jpg', '.jpeg', '.png' } |
            Select-Object -First 1
        if (-not $colorMap) {
            throw 'Grass004 color map not found in the downloaded archive.'
        }
        Copy-Item -Force $colorMap.FullName $grassDestination
        Write-Host "  ok  terrain_grass.jpg ($([math]::Round((Get-Item $grassDestination).Length / 1KB)) KiB)" -ForegroundColor Green
    } finally {
        if (Test-Path $work) { Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue }
    }
}

if (-not (Test-Path (Join-Path $textureDirectory 'day_sky.png'))) {
    Write-Host "note  day_sky.png is missing; run: python tools/generate_sky.py" -ForegroundColor Yellow
}
if (-not (Test-Path (Join-Path $textureDirectory '..\disney_cloud\wdas_cloud_eighth_density.r8v'))) {
    Write-Host "note  WDAS cloud volume is missing; run tools/download_disney_cloud.py + tools/convert_disney_cloud.py" -ForegroundColor Yellow
}
Write-Host "Terrain: terrain_grass.jpg (ambientCG Grass004, CC0)." -ForegroundColor Yellow
