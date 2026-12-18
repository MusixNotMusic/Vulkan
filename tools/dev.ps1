[CmdletBinding()]
param(
    [ValidateSet('debug', 'release')]
    [string]$Config = 'debug',
    [string]$Project = 'solar_system',
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$AppArgs
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'vs-env.ps1')
Import-VsDevEnvironment

$projectSource = Join-Path $root "projects/$Project"
if (-not (Test-Path (Join-Path $projectSource 'src'))) {
    throw "Unknown scene project '$Project'. Expected projects/$Project/src."
}

& (Join-Path $PSScriptRoot 'build.ps1') -Config $Config
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$buildDir = Join-Path $root "build/$Config"
$exe = Join-Path $buildDir 'bin/VulkanFramework.exe'
$watchPaths = @(
    (Join-Path $projectSource 'src'),
    (Join-Path $projectSource 'CMakeLists.txt')
)

function Get-AppSnapshot {
    $items = foreach ($path in $watchPaths) {
        if (Test-Path $path) {
            Get-ChildItem -Path $path -Recurse -File -ErrorAction SilentlyContinue
        }
    }
    ($items | ForEach-Object { "$($_.FullName)|$($_.LastWriteTimeUtc.Ticks)" } | Sort-Object) -join "`n"
}

Write-Host ""
Write-Host "Hot reload loop active: project '$Project'" -ForegroundColor Cyan
Write-Host "  * Edit projects/$Project/src/App.cpp -> rebuild + swap project DLL automatically" -ForegroundColor Gray
Write-Host "  * Edit shaders/*.vert|frag -> recompiled by the engine at runtime (F5 to force)" -ForegroundColor Gray
Write-Host "  * F6 in the window      -> force project DLL reload" -ForegroundColor Gray
Write-Host "  * Close the window      -> stop this loop" -ForegroundColor Gray
Write-Host ""

$snapshot = Get-AppSnapshot
$arguments = @('--project', $Project)
if ($AppArgs.Count -gt 0) { $arguments += $AppArgs }
$startInfo = New-Object System.Diagnostics.ProcessStartInfo
$startInfo.FileName = $exe
$startInfo.WorkingDirectory = (Split-Path $exe)
$startInfo.UseShellExecute = $false
if ($arguments.Count -gt 0) {
    $startInfo.Arguments = ($arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
}
$process = [System.Diagnostics.Process]::Start($startInfo)

try {
    while (-not $process.HasExited) {
        Start-Sleep -Milliseconds 400
        $current = Get-AppSnapshot
        if ($current -ne $snapshot) {
            # Wait for the save operation to settle before invoking the compiler.
            Start-Sleep -Milliseconds 300
            $snapshot = Get-AppSnapshot
            Write-Host "[dev] Change detected; rebuilding $Project..." -ForegroundColor Yellow
            & cmake --build $buildDir --target $Project
            if ($LASTEXITCODE -ne 0) {
                Write-Host "[dev] Build failed. The running project keeps the previous module; fix the error and save again." -ForegroundColor Red
            } else {
                Write-Host "[dev] $Project.dll rebuilt; the engine will hot-swap it within ~1 second." -ForegroundColor Green
            }
            $snapshot = Get-AppSnapshot
        }
        $process.Refresh()
    }

    $process.WaitForExit()
    $exitCode = $process.ExitCode
    Write-Host "[dev] Application exited with code $exitCode." -ForegroundColor Cyan
    exit $exitCode
} finally {
    if ($process -and -not $process.HasExited) {
        $process.Kill()
    }
}
