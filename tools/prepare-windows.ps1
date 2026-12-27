# Windows PowerShell 5.1. Return just the work directory on the success stream.
param([Parameter(Mandatory)][ValidateSet(8, 9)][int]$Lab, [switch]$TestOnly)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$windows = Join-Path $root "lab$Lab\windows"
$build = Join-Path $windows 'build.cmd'
if (!(Test-Path -LiteralPath $build -PathType Leaf)) { throw "Missing $build" }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (!(Test-Path -LiteralPath $vswhere)) { throw 'Install Visual Studio with Desktop development with C++.' }
$vc = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find 'VC\Auxiliary\Build\vcvars64.bat'
if (!$vc) { throw 'Visual Studio x64 C++ tools not found.' }

$base = 'C:\Users\User-6d4ec851\OS5'
if ($TestOnly) {
    $out = Join-Path ([IO.Path]::GetTempPath()) ("os-lab$Lab-" + [guid]::NewGuid().ToString('N').Substring(0, 10))
} else {
    if (!(Test-Path -LiteralPath $base -PathType Container)) { throw "Lab directory unavailable: $base" }
    $out = Join-Path $base "Lab$Lab"
    if (Test-Path -LiteralPath $out) {
        $out = Join-Path $out ('run-' + [guid]::NewGuid().ToString('N').Substring(0, 6))
    }
}
New-Item -ItemType Directory -Path $out | Out-Null
$savedPath = $env:Path
Push-Location -LiteralPath $out
try {
    # vcvars64 can run vswhere by name even when it is outside PATH.
    $env:Path = "$(Split-Path -Parent $vswhere);$savedPath"
    & $env:ComSpec /d /v:off /c "call `"$vc`" && call `"$build`" `"$out`"" | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "MSVC build failed: $LASTEXITCODE" }
    $targets = @("Lab-0${Lab}a", "Lab-0${Lab}b", "Lab-0${Lab}c")
    if ($Lab -eq 9) { $targets += 'Lab-09-async', 'test_lab09b_api' }
    foreach ($name in $targets) {
        if (!(Test-Path -LiteralPath "$out\$name.exe" -PathType Leaf)) { throw "Missing $name.exe" }
    }
    if ($Lab -eq 9) {
        Copy-Item -LiteralPath "$windows\demo.ps1" -Destination $out
        & "$out\demo.ps1" Init
    }
} finally {
    $env:Path = $savedPath
    Pop-Location
}
$out
