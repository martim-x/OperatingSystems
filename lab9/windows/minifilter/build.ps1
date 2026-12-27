[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$WdkRoot,
    [Parameter(Mandatory)][string]$OutputDirectory,
    [string]$SdkRoot = "${env:ProgramFiles(x86)}\Windows Kits\10",
    [string]$MsvcRoot = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\MSVC\14.44.35207",
    [string]$KitVersion = "10.0.26100.0"
)
$ErrorActionPreference = 'Stop'
$src = $PSScriptRoot
$wdk = (Resolve-Path -LiteralPath $WdkRoot).Path
$sdk = (Resolve-Path -LiteralPath $SdkRoot).Path
$msvc = (Resolve-Path -LiteralPath $MsvcRoot).Path
$bin = Join-Path $msvc 'bin\Hostx64\x64'
$kitbin = Join-Path $sdk "bin\$KitVersion\x64"
$km = Join-Path $wdk "Include\$KitVersion\km"
$shared = Join-Path $sdk "Include\$KitVersion\shared"
$lib = Join-Path $wdk "Lib\$KitVersion\km\x64"
function Run-Tool([string]$Exe, [string[]]$Arguments) {
    Write-Host "$([IO.Path]::GetFileName($Exe)) $($Arguments -join ' ')"
    & $Exe @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Exe failed: $LASTEXITCODE" }
}
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$out = (Resolve-Path -LiteralPath $OutputDirectory).Path
Push-Location $out
try {
    Run-Tool "$kitbin\mc.exe" @('-h','.','-r','.','-c',"$src\messages.mc")
    Run-Tool "$kitbin\rc.exe" @('/nologo','/fo','messages.res','messages.rc')
    Run-Tool "$bin\cl.exe" @('/nologo','/TC','/c','/kernel','/W4','/WX','/O2','/GS','/Zl',
        '/D_AMD64_','/DAMD64','/D_WIN64','/D_WIN32_WINNT=0x0A00',
        '/DNTDDI_VERSION=0x0A000010',"/I$km","/I$km\crt","/I$shared","/I$msvc\include",
        '/I.','/Folab09mf.obj',"$src\lab09mf.c")
    Run-Tool "$bin\link.exe" @('/NOLOGO','/DRIVER','/SUBSYSTEM:NATIVE','/MACHINE:X64',
        '/ENTRY:GsDriverEntry','/NODEFAULTLIB','/MANIFEST:NO','/DYNAMICBASE','/NXCOMPAT',
        '/INTEGRITYCHECK','/OUT:Lab09Mf.sys','lab09mf.obj','messages.res',
        "/LIBPATH:$lib",'FltMgr.lib','ntoskrnl.lib','BufferOverflowFastFailK.lib')
    New-Item -ItemType Directory -Force -Path (Join-Path $out 'package') | Out-Null
    Copy-Item -LiteralPath "$src\Lab09Mf.inf","$out\Lab09Mf.sys" -Destination (Join-Path $out 'package')
    $verif = Join-Path $wdk "tools\$KitVersion\x64\infverif.exe"
    if (Test-Path -LiteralPath $verif) {
        Run-Tool $verif @('/w','/v','package\Lab09Mf.inf')
    }
    $cat = Join-Path $wdk "bin\$KitVersion\x86\Inf2Cat.exe"
    if (Test-Path -LiteralPath $cat) { Run-Tool $cat @("/driver:$out\package",'/os:10_GE_X64','/verbose') }
    Run-Tool "$bin\dumpbin.exe" @('/headers','/imports','Lab09Mf.sys')
    Get-FileHash -Algorithm SHA256 Lab09Mf.sys
} finally { Pop-Location }
