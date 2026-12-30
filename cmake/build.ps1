<#
.SYNOPSIS
    Configures, builds, tests and packages VST Connector with the newest installed Visual Studio.
.EXAMPLE
    .\cmake\build.ps1 -Preset release -Test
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

Push-Location -LiteralPath (Split-Path -Parent $PSScriptRoot)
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

        # Check the final archive, even when older packages are still in the build folder.
        $config = Get-Content -Raw -LiteralPath "build/$Preset/CPackConfig.cmake"
        if ($config -cnotmatch 'set\(CPACK_PACKAGE_FILE_NAME "(VST-Connector-([0-9]+\.[0-9]+\.[0-9]+)(?:-beta\.[0-9]+)?-x64)"\)') {
            throw 'Unexpected CPack archive name.'
        }
        $name = $Matches[1]
        $version = $Matches[2]
        $program = Get-Item -LiteralPath "build/$Preset/VSTConnector_artefacts/$Preset/VST Connector.exe"
        if ($program.VersionInfo.FileVersion -cne $version) { throw "Expected EXE version $version in $name." }
        $path = "build/$Preset/$name.zip"
        # Match the download and extraction limits enforced by Updates.cpp.
        if ((Get-Item -LiteralPath $path).Length -gt 32MB) { throw 'ZIP exceeds the updater download limit.' }
        $expected = @(
            'VST Connector.exe', 'README.md', 'README.ru.md', 'ASIO.md', 'LICENSE'
            'docs/ARCHITECTURE.md', 'docs/TESTING.md', 'docs/THIRD_PARTY.md', 'docs/CABLES.md', 'docs/GUIDE.md', 'docs/GUIDE.ru.md', 'tests/sar/README.md', 'docs/icon.png'
            'licenses/FST.txt', 'licenses/JUCE.md', 'licenses/VST3-SDK.txt', 'licenses/LV2.txt', 'licenses/ASIO.txt'
            'licenses/HarfBuzz.txt', 'licenses/SheenBidi.txt', 'licenses/libpng.txt', 'licenses/jpeglib.txt', 'licenses/zlib.txt'
            foreach ($lang in 'en', 'ru') {
                "docs/download-$lang.png"
                foreach ($page in 'overview', 'main', 'direct', 'asio', 'asio-mix', 'voice', 'voice-cable', 'settings', 'import', 'folders', 'application-profile', 'application-group', 'virtual-aligned') { "docs/screenshots/$version/$page-$lang.png" }
            }
        )
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $path).Path)
        try {
            $files = @($zip.Entries | Where-Object Name)
            $diff = Compare-Object ($expected | ForEach-Object { "$name/$_" }) $files.FullName -CaseSensitive
            if ($diff) { throw "Unexpected or missing package files: $($diff.InputObject -join ', ')" }
            if ($files | Where-Object Length -eq 0) { throw 'Empty file in package.' }
            $entry = $zip.GetEntry("$name/VST Connector.exe")
            if ($entry.Length -gt 64MB) { throw 'EXE exceeds the updater extraction limit.' }
            $stream = $entry.Open()
            try {
                if ((Get-FileHash -InputStream $stream).Hash -ne (Get-FileHash -LiteralPath $program.FullName).Hash) {
                    throw 'Packaged EXE differs from the built program.'
                }
            }
            finally { $stream.Dispose() }
            Write-Host "Verified $($files.Count) files in $path"
        }
        finally { $zip.Dispose() }
        if ($env:GITHUB_OUTPUT) { "archive=$path" | Out-File $env:GITHUB_OUTPUT -Encoding utf8 -Append }
    }
}
finally { Pop-Location }
