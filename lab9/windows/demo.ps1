# This copy runs next to the freshly built EXEs, never in the source tree.
param([Parameter(Mandatory, Position=0)][ValidateSet('Init','Events','Verify','VerifyPartial')][string]$Action)
$ErrorActionPreference = 'Stop'
$demo = Join-Path $PSScriptRoot 'demo'
if (!(Test-Path -LiteralPath "$PSScriptRoot\Lab-09-async.exe" -PathType Leaf) -or
    (Test-Path -LiteralPath "$PSScriptRoot\Lab-09a.cpp")) { throw 'Run tools\prepare-windows.ps1 -Lab 9 first.' }
$names = 1..8 | ForEach-Object { 'file-{0:00}.bin' -f $_ }
$sentinel = 'Keep this file.'

if ($Action -eq 'Init') {
    # Refuse to reset an existing session, including partial copies.
    New-Item -ItemType Directory -Path $demo | Out-Null
    foreach ($dir in 'watch','src','collision') { New-Item -ItemType Directory -Path "$demo\$dir" | Out-Null }
    [IO.File]::WriteAllText("$demo\students.txt", "Ivanov I.I.`r`nPetrov P.P.`r`nSidorov S.S.`r`n")
    [IO.File]::WriteAllText("$demo\empty.txt", '')
    [IO.File]::WriteAllText("$demo\text.txt", "Operating systems`r`nFile input and output`r`n")
    [IO.File]::WriteAllText("$demo\gif-text.txt", 'GIF8 is the beginning of a text file.')
    $hello = -join [char[]](0x41f,0x440,0x438,0x432,0x435,0x442)
    [IO.File]::WriteAllText("$demo\cp1251.txt", $hello, [Text.Encoding]::GetEncoding(1251))
    Add-Type -AssemblyName System.Drawing
    $bitmap = [Drawing.Bitmap]::new(32, 32)
    try {
        $bitmap.SetPixel(0, 0, [Drawing.Color]::Blue)
        $bitmap.Save("$demo\image.txt", [Drawing.Imaging.ImageFormat]::Png)
        $bitmap.Save("$demo\image.bmp", [Drawing.Imaging.ImageFormat]::Bmp)
    } finally { $bitmap.Dispose() }
    $bytes = [byte[]]::new(4MB)
    $random = [Random]::new(9)
    foreach ($name in $names) {
        $random.NextBytes($bytes)
        [IO.File]::WriteAllBytes("$demo\src\$name", $bytes)
    }
    [IO.File]::WriteAllText("$demo\collision\file-01.bin", $sentinel)
    return
}

if ($Action -eq 'Events') {
    $id = [guid]::NewGuid().ToString('N').Substring(0, 8)
    $first = "$demo\watch\note-$id.txt"
    $last = "$demo\watch\renamed-$id.txt"
    New-Item -ItemType File -Path $first -Value 'First line' | Out-Null
    [IO.File]::AppendAllText($first, "`r`nSecond line")
    [IO.File]::Move($first, $last)
    [IO.File]::Delete($last)
    return
}

function Get-Names([string]$Directory) {
    Get-ChildItem -LiteralPath $Directory -Force | ForEach-Object {
        if ($_.PSIsContainer -or $_.Name -notin $names) { throw "Unexpected entry: $($_.FullName)" }
        $_.Name
    }
}
if (@(Get-Names "$demo\src").Count -ne $names.Count) { throw 'Incomplete source set.' }
if ($Action -eq 'Verify') {
    foreach ($dir in 'copy','collision') {
        if (@(Get-Names "$demo\$dir").Count -ne $names.Count) { throw "Incomplete $dir" }
        foreach ($name in $names) {
            $dst = "$demo\$dir\$name"
            if ($dir -eq 'collision' -and $name -eq 'file-01.bin') {
                $expected = [Text.Encoding]::ASCII.GetBytes($sentinel)
                if (![Linq.Enumerable]::SequenceEqual($expected, [IO.File]::ReadAllBytes($dst))) { throw 'Existing file changed.' }
            } elseif ((Get-FileHash -LiteralPath $dst).Hash -ne (Get-FileHash -LiteralPath "$demo\src\$name").Hash) {
                throw "Different content: $dst"
            }
        }
        Write-Output "PASS $dir ($($names.Count) files checked)"
    }
    return
}

# Interrupt while the first five workers are active, before any file finishes.
$parts = @(Get-Names "$demo\partial")
if ($parts.Count -ne 5) { throw "Expected five partial files, got $($parts.Count)." }
$sha = [Security.Cryptography.SHA256]::Create()
try {
    foreach ($name in $parts) {
        $source = [IO.File]::ReadAllBytes("$demo\src\$name")
        $part = [IO.File]::ReadAllBytes("$demo\partial\$name")
        if (!$part.Length -or $part.Length -ge $source.Length) { throw "Not a partial file: $name" }
        $prefix = $sha.ComputeHash($source, 0, $part.Length)
        if (![Linq.Enumerable]::SequenceEqual($prefix, $sha.ComputeHash($part))) { throw "Invalid prefix: $name" }
    }
} finally { $sha.Dispose() }
Write-Output 'PASS 5 exact non-empty prefixes, 3 files not started.'
