<#
.SYNOPSIS
    Configures, builds, tests and packages VST Connector with the newest installed Visual Studio.
.EXAMPLE
    .\build.ps1 -Preset release -Test
#>
param(
    [ValidateSet('release', 'debug')] [string] $Preset = 'release',
    [string] $Target,
    [switch] $Test,
    [switch] $Package,
    [string[]] $CMakeArgs = @()
)

$ErrorActionPreference = 'Stop'

if (-not $env:VSCMD_VER) {
    $installer = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer'
    $env:PATH = "$installer;$env:PATH" # vcvars64.bat looks for vswhere there
    $vswhere = Join-Path $installer 'vswhere.exe'
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Visual Studio with the C++ x64 tools was not found.' }

    & cmd.exe /d /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item -LiteralPath "env:$($Matches[1])" -Value $Matches[2] }
    }
    $env:PATH = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;" +
                "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;$env:PATH"
}

Push-Location -LiteralPath $PSScriptRoot
try {
    if ($CMakeArgs.Count -gt 0 -or -not (Test-Path -LiteralPath "build/$Preset/build.ninja")) {
        cmake --preset $Preset @CMakeArgs
        if ($LASTEXITCODE) { throw 'Configure failed.' }
    }

    $buildArgs = @('--build', '--preset', $Preset)
    if ($Target) { $buildArgs += @('--target', $Target) }
    cmake @buildArgs
    if ($LASTEXITCODE) { throw 'Build failed.' }

    if ($Test) {
        ctest --preset $Preset --parallel 4
        if ($LASTEXITCODE) { throw 'Tests failed.' }
    }

    if ($Package) {
        cmake --build --preset $Preset --target package
        if ($LASTEXITCODE) { throw 'Packaging failed.' }
    }
}
finally { Pop-Location }
