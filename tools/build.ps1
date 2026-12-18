[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Config = 'debug',
    [switch]$Clean,
    [switch]$Run,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$RunArgs
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'vs-env.ps1')
Import-VsDevEnvironment

$buildDir = Join-Path $root "build/$Config"
if ($Clean -and (Test-Path $buildDir)) {
    Write-Host "Removing $buildDir" -ForegroundColor Yellow
    Remove-Item -Recurse -Force $buildDir
}

if (-not (Test-Path (Join-Path $buildDir 'CMakeCache.txt'))) {
    Write-Host "Configuring $Config..." -ForegroundColor Cyan
    cmake --preset $Config
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

Write-Host "Building $Config..." -ForegroundColor Cyan
cmake --build --preset $Config
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$exe = Join-Path $buildDir 'bin/VulkanFramework.exe'
Write-Host "Built: $exe" -ForegroundColor Green

if ($Run) {
    & $exe @RunArgs
    exit $LASTEXITCODE
}
