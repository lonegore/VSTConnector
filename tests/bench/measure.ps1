<#
.SYNOPSIS
    Measures start time, CPU load and memory of the built program, without opening an audio device.
.DESCRIPTION
    Uses its own temporary data folder and devices that do not exist. The chain consists of the
    test effect, so the numbers show the host and not any particular plugin.
.EXAMPLE
    .\tests\bench\measure.ps1 -Effects 10
#>
param(
    [string] $Build = (Join-Path $PSScriptRoot '..\..\build\release'),
    [int] $Effects = 10,
    [int] $Seconds = 10
)

$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path (Join-Path $Build 'VSTConnector_artefacts\Release\VST Connector.exe')).Path
$plugin = Get-ChildItem $Build -Recurse -Filter TestGain.dll | Select-Object -First 1 -ExpandProperty FullName
$root = Join-Path $env:TEMP "vstc-measure-$([guid]::NewGuid())"

function Start-Program([int] $EffectCount, [bool] $Tray) {
    $folder = Join-Path $root ([guid]::NewGuid())
    New-Item -ItemType Directory -Force "$folder\data\profiles" | Out-Null
    $chain = @(for ($i = 0; $i -lt $EffectCount; $i++) {
        @{ id = [string][guid]::NewGuid(); name = 'TestGain'; format = 'VST'; path = $plugin; uid = '0'; legacyUid = '0'
           bypassed = $false; suspended = $false; state = ''; stateChecksum = 'cbf29ce484222325' }
    })
    $profileData = @{ format = 'vst-connector-profile'; version = 1; id = 'measure'; name = 'Measure'; effects = $chain }
    $settings = @{ version = 1; language = 'en'; bufferFrames = 480; monitorLevelDb = -18; activeProfile = 'measure'
                   startMinimised = $Tray; trayHintShown = $true; folders = @()
                   input = @{ id = 'missing-in'; label = 'Test microphone' }; output = @{ id = 'missing-out'; label = 'Test cable' } }
    $utf8 = New-Object Text.UTF8Encoding $false
    [IO.File]::WriteAllText("$folder\data\profiles\measure.vcprofile", (ConvertTo-Json $profileData -Depth 5), $utf8)
    [IO.File]::WriteAllText("$folder\data\settings.json", (ConvertTo-Json $settings -Depth 5), $utf8)

    $clock = [Diagnostics.Stopwatch]::StartNew()
    $process = Start-Process $exe "--test-folder=`"$folder`"" -PassThru
    if (-not $Tray) {
        while ($process.MainWindowHandle -eq 0 -and $clock.ElapsedMilliseconds -lt 10000) { Start-Sleep -Milliseconds 5; $process.Refresh() }
    }
    [pscustomobject]@{ Process = $process; Folder = $folder; WindowMs = $clock.ElapsedMilliseconds }
}

try {
    "Program file: {0:N2} MB" -f ((Get-Item $exe).Length / 1MB)
    $starts = foreach ($i in 1..5) {
        $run = Start-Program 0 $false
        $run.WindowMs
        $run.Process.Kill(); $run.Process.WaitForExit()
    }
    "Start to visible window: {0} ms (median of 5: {1})" -f ($starts | Sort-Object)[2], ($starts -join ', ')

    foreach ($count in 0, $Effects) {
        foreach ($tray in $false, $true) {
            $run = Start-Program $count $tray
            Start-Sleep -Seconds 3
            $process = $run.Process
            $process.Refresh()
            $before = $process.TotalProcessorTime
            Start-Sleep -Seconds $Seconds
            $process.Refresh()
            $cpu = ($process.TotalProcessorTime - $before).TotalSeconds / $Seconds * 100
            $loaded = @($process.Modules | Where-Object ModuleName -eq 'TestGain.dll').Count
            "{0,2} effects, {1,-6}: CPU {2:N2} % of one core, working set {3:N1} MB, private {4:N1} MB, handles {5}, threads {6}, plugin loaded: {7}" -f `
                $count, $(if ($tray) { 'tray' } else { 'window' }), $cpu, ($process.WorkingSet64 / 1MB), ($process.PrivateMemorySize64 / 1MB),
                $process.HandleCount, $process.Threads.Count, ($loaded -gt 0)
            $process.Kill(); $process.WaitForExit()
        }
    }
}
finally { if (Test-Path $root) { Remove-Item -Recurse -Force $root } }
