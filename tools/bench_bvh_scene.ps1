param(
    [string]$Exe = (Join-Path $PSScriptRoot "..\build\release\bin\VulkanFramework.exe"),
    [int]$Width = 1280,
    [int]$Height = 800,
    [int]$Frames = 0,
    [int]$SdfFrames = 24,
    [int]$Runs = 3
)

$ErrorActionPreference = "Stop"
if (-not (Test-Path -LiteralPath $Exe)) {
    Write-Error "VulkanFramework.exe not found: $Exe (build Release first)"
    exit 1
}

$modes = @(
    @{ Name = "SAH BVH"; Accel = 0; Frames = 120 },
    @{ Name = "DDA";     Accel = 1; Frames = 120 },
    @{ Name = "Octree";  Accel = 2; Frames = 120 },
    @{ Name = "VDB";     Accel = 3; Frames = 120 },
    @{ Name = "SDF";     Accel = 4; Frames = $SdfFrames }
)

function Clear-BvhEnv {
    foreach ($name in @(
        "BVH_ACCEL", "BVH_AA", "BVH_QUALITY", "BVH_RENDER", "BVH_PAUSE", "BVH_TIME",
        "BVH_LIGHT", "BVH_YAW", "BVH_PITCH", "BVH_DIST", "BVH_PANX", "BVH_PANZ", "BVH_EXPO"
    )) {
        Remove-Item "Env:$name" -ErrorAction SilentlyContinue
    }
}

Write-Output ("bvh_scene accelerator benchmark: {0}x{1}, vsync off, AA1, shadow balanced, default camera" -f $Width, $Height)
Write-Output ("Exe: {0}" -f $Exe)
Write-Output ("Runs: {0} (median); SDF frames: {1}" -f $Runs, $SdfFrames)
Write-Output ""

$accelLine = ""
foreach ($mode in $modes) {
    $frames = $Frames
    if ($frames -le 0) {
        $frames = $mode.Frames
    }
    $fpsRuns = @()
    for ($run = 0; $run -lt $Runs; ++$run) {
        Clear-BvhEnv
        $env:BVH_ACCEL = "$($mode.Accel)"
        $env:BVH_AA = "1"
        $env:BVH_QUALITY = "1"
        $env:BVH_RENDER = "0"
        $env:BVH_PAUSE = "1"
        $env:BVH_TIME = "0.5"

        $lines = & $Exe --project bvh_scene --frames $frames --vsync off --width $Width --height $Height 2>&1 |
            ForEach-Object { "$_" }
        if ($mode.Accel -eq 0 -and $accelLine -eq "") {
            $found = $lines | Where-Object { $_ -match "BVH accelerators:" } | Select-Object -First 1
            if ($found) { $accelLine = $found.Trim() }
        }
        $readyLine = $lines | Where-Object { $_ -match "Renderer ready" } | Select-Object -Last 1
        $doneLine = $lines | Where-Object { $_ -match "Reached --frames limit" } | Select-Object -Last 1
        if (-not $readyLine -or -not $doneLine) {
            Write-Output ("{0,-8} run {1}: failed (missing timing log lines)" -f $mode.Name, ($run + 1))
            continue
        }
        $t0 = 0.0
        $t1 = 0.0
        if ($readyLine -match "\[\s*([0-9.]+)\]") { $t0 = [double]$Matches[1] }
        if ($doneLine -match "\[\s*([0-9.]+)\]") { $t1 = [double]$Matches[1] }
        $dt = $t1 - $t0
        if ($dt -le 0.0) {
            Write-Output ("{0,-8} run {1}: failed (invalid timing)" -f $mode.Name, ($run + 1))
            continue
        }
        $fpsRuns += [double]($frames - 1) / $dt
    }
    Clear-BvhEnv
    if ($fpsRuns.Count -eq 0) {
        continue
    }
    $sorted = $fpsRuns | Sort-Object
    $median = $sorted[[int][math]::Floor($sorted.Count / 2)]
    $details = ($sorted | ForEach-Object { "{0:f2}" -f $_ }) -join ", "
    Write-Output ("{0,-8} accel={1}  frames={2,3}  median_fps={3,6:f2}  runs=[{4}]" -f `
        $mode.Name, $mode.Accel, $frames, $median, $details)
}

if ($accelLine -ne "") {
    Write-Output ""
    Write-Output $accelLine
}
