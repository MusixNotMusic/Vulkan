[CmdletBinding()]
param(
    [switch]$SkipBuild,
    [switch]$NoZip,
    [string]$OutputDirectory = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'vs-env.ps1')
Import-VsDevEnvironment

if (-not $SkipBuild) {
    Write-Host "Building release..." -ForegroundColor Cyan
    & (Join-Path $PSScriptRoot 'build.ps1') -Config release
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}

$releaseBin = Join-Path $root 'build/release/bin'
$exe = Join-Path $releaseBin 'VulkanFramework.exe'
if (-not (Test-Path $exe)) {
    throw "Release executable not found in $releaseBin. Build release first."
}

# Read the same scene project manifest used by CMake.
$manifestPath = Join-Path $root 'projects/projects.manifest'
$projects = @()
foreach ($line in Get-Content $manifestPath) {
    $line = $line.Trim()
    if ($line -eq '' -or $line.StartsWith('#')) { continue }
    $parts = $line.Split('|')
    if ($parts.Count -lt 2) { throw "Invalid project manifest line: $line" }
    $projects += [pscustomobject]@{
        Id = $parts[0].Trim()
        Name = $parts[1].Trim()
    }
}
if ($projects.Count -eq 0) { throw "No scene projects found in $manifestPath." }
$defaultProject = $projects[0].Id

$distRoot = if ($OutputDirectory) { [System.IO.Path]::GetFullPath($OutputDirectory) } else { Join-Path $root 'dist' }
$packageName = 'VulkanSolarSystem-win64'
$staging = Join-Path $distRoot $packageName
$zipPath = Join-Path $distRoot "$packageName.zip"
New-Item -ItemType Directory -Force -Path $distRoot | Out-Null
if (Test-Path $staging) {
    Remove-Item -Recurse -Force $staging
}
New-Item -ItemType Directory -Force -Path $staging | Out-Null

Write-Host "Staging $packageName..." -ForegroundColor Cyan
Copy-Item -Force $exe $staging
foreach ($project in $projects) {
    $dll = Join-Path $releaseBin "$($project.Id).dll"
    if (-not (Test-Path $dll)) {
        throw "Scene project DLL not found: $dll"
    }
    Copy-Item -Force $dll $staging
}
Copy-Item -Recurse -Force (Join-Path $root 'shaders') $staging
Copy-Item -Recurse -Force (Join-Path $root 'assets') $staging
Copy-Item -Force (Join-Path $root 'packaging/README.txt') $staging
Copy-Item -Force (Join-Path $root 'packaging/THIRD_PARTY_NOTICES.txt') $staging
Copy-Item -Force (Join-Path $root 'docs/screenshot.png') $staging
Copy-Item -Force (Join-Path $root 'docs/volumetric_clouds.png') $staging
Copy-Item -Force (Join-Path $root 'docs/volumetric_clouds_clean.png') $staging
Copy-Item -Force (Join-Path $root 'docs/volumetric_clouds_emission.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/volumetric_clouds_scatter.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/volumetric_clouds_presets.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/volumetric_clouds_density.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/whale_girl.png') $staging
Copy-Item -Force (Join-Path $root 'docs/rdr2_clouds.png') $staging
Copy-Item -Force (Join-Path $root 'docs/glass_cup.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bvh_scene.png') $staging
Copy-Item -Force (Join-Path $root 'docs/pbr_sampling.png') $staging
Copy-Item -Force (Join-Path $root 'docs/ray_differentials_on.png') $staging
Copy-Item -Force (Join-Path $root 'docs/ray_differentials_off.png') $staging
Copy-Item -Force (Join-Path $root 'docs/ray_differentials_ewa.png') $staging
Copy-Item -Force (Join-Path $root 'docs/texture_mapping_uv.png') $staging
Copy-Item -Force (Join-Path $root 'docs/texture_mapping_planar.png') $staging
Copy-Item -Force (Join-Path $root 'docs/texture_mapping_spherical.png') $staging
Copy-Item -Force (Join-Path $root 'docs/texture_mapping_cylindrical.png') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_grid.png') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_ewa.png') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_trilinear.png') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_debug.png') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_wrap_modes.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_bump_compare.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/image_texture_height.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_lit.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_bump_off.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_close.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_rotated.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_height.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_normal.png') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_compare.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/bump_floor_atlas.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_lit.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_scatter.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_nofog.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_rear.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_close.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_porcelain.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_jade.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_forward.png') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_compare.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_materials.jpg') $staging
Copy-Item -Force (Join-Path $root 'docs/dragon_fog_sdf.jpg') $staging

# Runtime shader compiler (self-contained, no Vulkan SDK required).
$glslc = $null
if ($env:VULKAN_SDK) {
    $candidate = Join-Path $env:VULKAN_SDK 'Bin/glslc.exe'
    if (Test-Path $candidate) { $glslc = $candidate }
}
if (-not $glslc) {
    $command = Get-Command glslc.exe -ErrorAction SilentlyContinue
    if ($command) { $glslc = $command.Source }
}
if (-not $glslc) {
    throw "glslc.exe was not found. Install the Vulkan SDK or put glslc.exe on PATH."
}
Copy-Item -Force $glslc $staging
Write-Host "  glslc: $glslc" -ForegroundColor DarkGray

# VC++ runtime (needed by the app and glslc on machines without the redist).
$crtNames = @('MSVCP140.dll', 'VCRUNTIME140.dll', 'VCRUNTIME140_1.dll')
$redistRoots = @()
if ($env:VCToolsRedistDir) {
    $redistRoots += $env:VCToolsRedistDir
}
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
        $redist = Join-Path $vsPath 'VC/Redist/MSVC'
        if (Test-Path $redist) { $redistRoots += $redist }
    }
}

foreach ($name in $crtNames) {
    $crtFile = $null
    foreach ($redistRoot in $redistRoots) {
        if (-not (Test-Path $redistRoot)) { continue }
        $crtFile = Get-ChildItem -Path $redistRoot -Recurse -Filter $name -File -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match '\\x64\\' -and $_.FullName -notmatch '\\onecore\\' -and $_.FullName -match 'Microsoft\.VC14' } |
            Sort-Object FullName -Descending |
            Select-Object -First 1
        if ($crtFile) { break }
    }
    if (-not $crtFile) {
        throw "Could not locate the x64 VC runtime file $name."
    }
    Copy-Item -Force $crtFile.FullName $staging
    Write-Host "  runtime: $($crtFile.FullName)" -ForegroundColor DarkGray
}

# Vulkan loader. The target machine still needs a Vulkan-capable GPU driver.
$loaderCandidates = @('C:\Windows\System32\vulkan-1.dll')
if ($env:VULKAN_SDK) {
    $loaderCandidates += (Join-Path $env:VULKAN_SDK 'Bin/vulkan-1.dll')
    $loaderCandidates += (Join-Path $env:VULKAN_SDK 'Redist/vulkan-1.dll')
}
$loader = $loaderCandidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if ($loader) {
    Copy-Item -Force $loader $staging
    Write-Host "  loader: $loader" -ForegroundColor DarkGray
} else {
    Write-Warning "vulkan-1.dll was not found. The package will use the system Vulkan loader."
}

$licenses = Join-Path $staging 'LICENSES'
New-Item -ItemType Directory -Force -Path $licenses | Out-Null
if ($env:VULKAN_SDK) {
    $sdkLicense = Join-Path $env:VULKAN_SDK 'Licenses/LICENSE.txt'
    if (Test-Path $sdkLicense) {
        Copy-Item -Force $sdkLicense (Join-Path $licenses 'VulkanSDK-LICENSE.txt')
    }
}

function Write-Launcher {
    param(
        [string]$Path,
        [string]$Title,
        [string]$Executable,
        [string]$Arguments
    )
    $content = @"
@echo off
setlocal
cd /d "%~dp0"
title $Title
echo $Title
echo.
"%~dp0$Executable" $Arguments --shader-dir "%~dp0shaders" --assets "%~dp0assets" %*
if errorlevel 1 (
    echo.
    echo The application exited with an error. See the messages above.
    pause
)
"@
    Set-Content -Path $Path -Value $content -Encoding ASCII
}

Write-Launcher -Path (Join-Path $staging 'start.cmd') -Title "Vulkan Solar System ($($projects[0].Name))" `
    -Executable 'VulkanFramework.exe' -Arguments "--project $defaultProject"
foreach ($project in $projects) {
    Write-Launcher -Path (Join-Path $staging "start-$($project.Id).cmd") -Title "Vulkan Solar System - $($project.Name)" `
        -Executable 'VulkanFramework.exe' -Arguments "--project $($project.Id)"
}

$projectLines = ($projects | ForEach-Object { "$($_.Id)=$($_.Name)" }) -join "`n"
$buildInfo = @"
Vulkan Solar System / Volumetric Clouds / RDR2 Clouds / Whale Girl / Glass Cup / BVH Scene / PBR Sampling / Ray Differentials / Texture Mapping / Image Texture / Bump Floor / Dragon Fog
=========================================================================================================================================================================================
Package: $packageName
Platform: Windows x64
Build configuration: RelWithDebInfo (Release)
Built: $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss')
Vulkan SDK: $env:VULKAN_SDK
Renderer: Vulkan 1.3, dynamic rendering, 4x MSAA (if supported)
Textures: Solar System Scope (CC BY 4.0)
Cloud model: Walt Disney Animation Studios Cloud Data Set, 8th-res R8 volume
  (c) 2017 Disney Enterprises, Inc., CC BY-SA 3.0; reference photo Kevin Udy (CC BY-SA 3.0)
  See assets/disney_cloud/ATTRIBUTION.md and THIRD_PARTY_NOTICES.txt.
Dragon assets: xyzrgb_dragon.obj (Stanford 3D Scanning Repository) converted for dragon_fog
  and DragonAttenuation via Khronos glTF Sample Assets for stanford_dragon;
  see assets/xyzrgb_dragon/ATTRIBUTION.md and assets/stanford_dragon/ATTRIBUTION.md.

Scene projects:
$projectLines
"@
Set-Content -Path (Join-Path $staging 'BUILD_INFO.txt') -Value $buildInfo -Encoding UTF8

$itemCount = (Get-ChildItem -Path $staging -Recurse -File | Measure-Object).Count
$packageBytes = (Get-ChildItem -Path $staging -Recurse -File | Measure-Object -Property Length -Sum).Sum
Write-Host "Staged $itemCount files ($([math]::Round($packageBytes / 1MB, 1)) MiB)." -ForegroundColor Green

if (-not $NoZip) {
    if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
    Write-Host "Creating $zipPath..." -ForegroundColor Cyan
    Compress-Archive -Path $staging -DestinationPath $zipPath -CompressionLevel Optimal
    $zipItem = Get-Item $zipPath
    $hash = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash
    Set-Content -Path (Join-Path $distRoot 'SHA256SUMS.txt') -Value "$hash  $($zipItem.Name)" -Encoding ASCII
    Write-Host ""
    Write-Host "Release package:" -ForegroundColor Green
    Write-Host "  Folder: $staging"
    Write-Host "  Zip:    $zipPath ($([math]::Round($zipItem.Length / 1MB, 1)) MiB)"
    Write-Host "  SHA256: $hash"
    Write-Host ""
    Write-Host "Launch with start.cmd or start-<project>.cmd." -ForegroundColor Yellow
} else {
    Write-Host ""
    Write-Host "Release folder: $staging" -ForegroundColor Green
    Write-Host "Launch with start.cmd or start-<project>.cmd." -ForegroundColor Yellow
}
