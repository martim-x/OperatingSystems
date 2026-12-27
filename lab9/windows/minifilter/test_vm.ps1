[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[A-Za-z]:$')][string]$Volume,
    [Parameter(Mandatory)][switch]$IsolatedVmConfirmed
)
$ErrorActionPreference = 'Stop'
if (-not $IsolatedVmConfirmed) { throw 'Use an explicitly approved disposable Windows VM only.' }
$computer = Get-CimInstance Win32_ComputerSystem
if ($computer.Model -notmatch 'VirtualBox|VMware|Virtual Machine|KVM|QEMU') {
    throw 'No recognised VM model. Refusing driver test.'
}
if ($Volume -eq $env:SystemDrive) { throw 'Use a separate empty test NTFS volume, not the system volume.' }
$volumeInfo = Get-Volume -DriveLetter $Volume.Substring(0,1)
if ($volumeInfo.FileSystem -ne 'NTFS') { throw 'An NTFS test volume is required.' }
$dir = "$Volume\Lab09-mf-Test"
$outside = "$Volume\Lab09-mf-Outside"
if ((Test-Path -LiteralPath $dir) -or (Test-Path -LiteralPath $outside)) {
    throw 'Fixture directories already exist; refuse to overwrite them.'
}
if (Get-Service -Name Lab09Mf -ErrorAction SilentlyContinue) {
    $status = (Get-Service -Name Lab09Mf).Status
    if ($status -ne 'Stopped') { throw 'Existing Lab09Mf service is not stopped.' }
} else { throw 'Install an appropriately signed package in the VM first.' }
function Flt([string[]]$A) {
    & fltmc.exe @A
    if ($LASTEXITCODE -ne 0) { throw "fltmc $A failed: $LASTEXITCODE" }
}
function Events([datetime]$Since) {
    @(Get-WinEvent -FilterHashtable @{LogName='System'; ProviderName='Lab09Mf'; StartTime=$Since} -ErrorAction SilentlyContinue)
}
function HasEvent($Events, [int]$Id, [string]$Name) {
    @($Events | Where-Object {
        $_.Id -eq $Id -and ($_.Message -match [regex]::Escape($Name) -or
            ($_.Properties | ForEach-Object Value) -contains $Name)
    }).Count -gt 0
}
function Assert([bool]$Condition,[string]$What) {
    if (-not $Condition) { throw "FAIL: $What" }; Write-Host "PASS: $What"
}
New-Item -ItemType Directory -Path $dir,$outside | Out-Null
New-Item -ItemType Directory -Path "$dir\sub" | Out-Null
$loaded=$false; $attached=$false
$start=(Get-Date).AddSeconds(-1)
try {
    Flt @('load','Lab09Mf'); $loaded=$true
    Flt @('filters')
    Flt @('attach','Lab09Mf',$Volume); $attached=$true
    Flt @('instances','-f','Lab09Mf')
    $new = [IO.File]::Open("$dir\new.txt",[IO.FileMode]::CreateNew)
    try { $new.WriteByte(65) } finally { $new.Dispose() }
    $existing = [IO.File]::Open("$dir\new.txt",[IO.FileMode]::Open)
    $existing.Dispose()
    try {
        $collision = [IO.File]::Open("$dir\new.txt",[IO.FileMode]::CreateNew)
        $collision.Dispose()
        throw 'Unexpected CreateNew success'
    } catch [IO.IOException] { Write-Host 'PASS: existing-name create failed' }
    $delete = [IO.FileStream]::new("$dir\delete.txt",[IO.FileMode]::CreateNew,
        [IO.FileAccess]::Write,[IO.FileShare]::ReadWrite,4096,[IO.FileOptions]::DeleteOnClose)
    try { $delete.WriteByte(66) } finally { $delete.Dispose() }
    Assert (-not (Test-Path -LiteralPath "$dir\delete.txt")) 'DeleteOnClose removed fixture'
    [IO.File]::WriteAllText("$dir\sub\nested.txt",'nested')
    [IO.File]::WriteAllText("$outside\outside.txt",'outside')
    $deadline=(Get-Date).AddSeconds(30)
    do {
        Start-Sleep -Milliseconds 500
        $events=Events $start
    } until ((HasEvent $events 0x901 'new.txt') -and (HasEvent $events 0x903 'delete.txt') -or (Get-Date) -ge $deadline)
    $events | Sort-Object TimeCreated | Format-Table TimeCreated,Id,ProviderName,Message -Wrap
    Assert (HasEvent $events 0x901 'new.txt') 'new.txt CREATE'
    Assert (HasEvent $events 0x902 'new.txt') 'new.txt CLEANUP'
    Assert ((@($events | Where-Object { $_.Id -eq 0x901 -and $_.Message -match 'new\.txt' }).Count) -eq 1) 'existing open and failed create do not duplicate CREATE'
    Assert (HasEvent $events 0x901 'delete.txt') 'delete.txt CREATE'
    Assert (HasEvent $events 0x903 'delete.txt') 'delete.txt CLEANUP_DELETE_PENDING'
    Assert (-not (HasEvent $events 0x901 'nested.txt')) 'no nested file event'
    Assert (-not (HasEvent $events 0x901 'outside.txt')) 'no outside file event'
    Flt @('detach','Lab09Mf',$Volume); $attached=$false
    Flt @('unload','Lab09Mf'); $loaded=$false
    $after=(Get-Date)
    [IO.File]::WriteAllText("$dir\after.txt",'after')
    Start-Sleep -Seconds 3
    $afterEvents=Events $after
    Assert (-not (HasEvent $afterEvents 0x901 'after.txt')) 'no event after unload'
    Flt @('filters')
    Assert ((Get-Service Lab09Mf).Status -eq 'Stopped') 'filter stopped'
    Write-Host 'LAB09_MF_WINDOWS_PASS'
} finally {
    # Never unload another driver's filter or remove existing directories.
    if ($attached) { & fltmc.exe detach Lab09Mf $Volume }
    if ($loaded) { & fltmc.exe unload Lab09Mf }
    # Keep fixtures and event evidence in the VM for inspection.
}
