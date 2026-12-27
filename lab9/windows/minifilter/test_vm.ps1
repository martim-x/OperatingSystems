<#
.SYNOPSIS
  Reproducible, fail-closed Lab09Mf 9-10 test; disposable Windows VM only.
.DESCRIPTION
  Requires a dedicated empty NTFS data volume, matching UUID/serial/volume
  identity, test-signing already enabled inside that guest, a valid existing
  test certificate in LocalMachine My, Root and TrustedPublisher, and the
  exact unsigned lab package plus validated WDK SDK tool closure.
  No formatting, boot changes, certificate import, ACL changes or production
  signing. Does not use any host credentials or shared folders.
  ToolsRoot layout: sign\signtool.exe and its SDK manifest/DLL closure;
  cat\Inf2Cat.exe and its WDK managed dependency files. See tool hash manifest.
  Example (replace all identities with values verified inside your clone):
  .\test_vm.ps1 -IsolatedVmConfirmed -ExpectedVmUuid <UUID> -Volume X: `
    -ExpectedVolumeUniqueId '<volume UniqueId>' -ExpectedDiskSerial '<serial>' `
    -PackageDirectory D:\package -ToolsRoot D:\tools -TestCertificateThumbprint '<thumbprint>'
  Requires elevated Windows PowerShell 5.1. Never run on the host.
#>
[CmdletBinding()]
param(
 [Parameter(Mandatory)][switch]$IsolatedVmConfirmed,
 [Parameter(Mandatory)][guid]$ExpectedVmUuid,
 [Parameter(Mandatory)][ValidatePattern('^[A-Za-z]:$')][string]$Volume,
 [Parameter(Mandatory)][string]$ExpectedVolumeUniqueId,
 [Parameter(Mandatory)][string]$ExpectedDiskSerial,
 [Parameter(Mandatory)][string]$PackageDirectory,
 [Parameter(Mandatory)][string]$ToolsRoot,
 [Parameter(Mandatory)][ValidatePattern('^[A-Fa-f0-9]{40}$')][string]$TestCertificateThumbprint
)
$ErrorActionPreference='Stop'
if(-not $IsolatedVmConfirmed){throw 'Disposable VM approval required'}
$vm=Get-CimInstance Win32_ComputerSystem
$uuid=[guid](Get-CimInstance Win32_ComputerSystemProduct).UUID
if($vm.Model -notmatch 'VirtualBox|VMware|Virtual Machine|KVM|QEMU' -or $uuid -ne $ExpectedVmUuid -or $vm.PartOfDomain){throw 'Unexpected VM identity or domain membership'}
$admin=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
if(-not $admin.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){throw 'Elevated guest PowerShell only'}
if($Volume -eq $env:SystemDrive){throw 'Dedicated data volume required'}
$vol=Get-Volume -DriveLetter $Volume.Substring(0,1);$part=Get-Partition -DriveLetter $Volume.Substring(0,1);$disk=Get-Disk -Number $part.DiskNumber
if($vol.FileSystem -ne 'NTFS' -or $vol.UniqueId -ne $ExpectedVolumeUniqueId -or $disk.SerialNumber.Trim() -ne $ExpectedDiskSerial -or $disk.IsBoot -or $disk.IsSystem -or $disk.IsOffline -or $disk.IsReadOnly){throw 'Unexpected data disk identity/status'}
if([int](Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion').CurrentBuild -lt 26100){throw 'Windows 11 build >=26100 required for this INF'}
function Assert([bool]$Condition,[string]$What){if(-not $Condition){throw "FAIL: $What"};Write-Host "PASS: $What"}
function Invoke-LabNative([string]$Exe,[string[]]$Arguments){
 $quoted=foreach($a in $Arguments){if($a -match '[\x00\r\n]'){throw 'Invalid native argument'};'"'+([regex]::Replace([regex]::Replace($a,'(\\*)"','$1$1\"'),'(\\+)$','$1$1'))+'"'}
 $si=[Diagnostics.ProcessStartInfo]::new();$si.FileName=$Exe;$si.Arguments=$quoted -join ' ';$si.UseShellExecute=$false;$si.RedirectStandardOutput=$true;$si.RedirectStandardError=$true;$si.CreateNoWindow=$true
 $proc=[Diagnostics.Process]::new();$proc.StartInfo=$si
 try{if(-not $proc.Start()){throw "Cannot launch $Exe"};$outTask=$proc.StandardOutput.ReadToEndAsync();$errTask=$proc.StandardError.ReadToEndAsync();$proc.WaitForExit();$stdout=$outTask.GetAwaiter().GetResult();$stderr=$errTask.GetAwaiter().GetResult();[pscustomobject]@{ExitCode=$proc.ExitCode;Stdout=$stdout;Stderr=$stderr;Text=($stdout+"`n"+$stderr)}}finally{$proc.Dispose()}
}
function Show-NativeResult($R){if($R.Stdout){Write-Host $R.Stdout.TrimEnd()};if($R.Stderr){Write-Host ('[stderr] '+$R.Stderr.TrimEnd())};Write-Host "NATIVE_EXIT=$($R.ExitCode)"}
function Run([string]$Exe,[string[]]$Arguments){Write-Host "$([IO.Path]::GetFileName($Exe)) $($Arguments -join ' ')";$r=Invoke-LabNative $Exe $Arguments;Show-NativeResult $r;if($r.ExitCode -ne 0){throw "$Exe failed: $($r.ExitCode)"}}
function CheckHash([string]$Path,[string]$Expected){$actual=(Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash;Write-Host "SHA256 $([IO.Path]::GetFileName($Path)) $actual";Assert ($actual -eq $Expected) "Expected hash: $Path"}
function Write-VerifiedCopy([string]$Source,[string]$Destination,[string]$Hash){CheckHash $Source $Hash;if(Test-Path -LiteralPath $Destination){throw "Refusing to overwrite: $Destination"};[IO.File]::WriteAllBytes($Destination,[IO.File]::ReadAllBytes($Source));Assert (-not(Get-Item -LiteralPath $Destination).IsReadOnly) 'Fresh writable file';$h=[IO.File]::Open($Destination,[IO.FileMode]::Open,[IO.FileAccess]::ReadWrite,[IO.FileShare]::None);$h.Dispose();CheckHash $Destination $Hash}
function FiltersClear {$r=Invoke-LabNative 'fltmc.exe' @('filters');Show-NativeResult $r;Assert ($r.ExitCode -eq 0 -and $r.Text -notmatch '\bLab09Mf\b|\b385123\b') 'Lab09Mf filter and altitude absent'}
function LabPackages { @(Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -like '*\Lab09Mf.inf' }) }
function GetLabEvents { @(Get-WinEvent -LogName System -FilterXPath "*[System[Provider[@Name='Lab09Mf']]]" -ErrorAction SilentlyContinue | Where-Object RecordId -gt $script:baseline | Sort-Object RecordId) }
function SaveLabEvents([string]$Name){$rows=@(GetLabEvents);if(-not $rows.Count){throw 'No new Lab09Mf records to export'};$csv=Join-Path $evidence "$Name.csv";$evtx=Join-Path $evidence "$Name.evtx";if((Test-Path -LiteralPath $csv) -or (Test-Path -LiteralPath $evtx)){throw 'Evidence already exists'};$rows|Select-Object RecordId,TimeCreated,Id,ProviderName,@{n='FileName';e={$_.Properties[1].Value}},@{n='Message';e={try{$_.Message}catch{''}}}|Export-Csv -Encoding UTF8 -NoTypeInformation $csv;Run 'wevtutil.exe' @('epl','System',$evtx,"/q:*[System[Provider[@Name='Lab09Mf'] and EventRecordID>$script:baseline]]",'/ow:false')}
function CountEvent($Rows,[int]$Id,[string]$Name){@($Rows|Where-Object {$_.Id -eq $Id -and $_.Properties.Count -ge 2 -and $_.Properties[1].Value -eq $Name}).Count}
function CreateNewFile([string]$Path){$f=[IO.File]::Open($Path,[IO.FileMode]::CreateNew);try{$f.WriteByte(65)}finally{$f.Dispose()}}
# Preflight boot policy is read-only. Configure it only through a separately
# approved disposable guest workflow, not through this experiment script.
if(Confirm-SecureBootUEFI){throw 'Guest Secure Boot test configuration not ready'}
$bcd=Invoke-LabNative 'bcdedit.exe' @('/enum','{current}');Show-NativeResult $bcd
Assert ($bcd.ExitCode -eq 0 -and (($bcd.Stdout -split '\r?\n') -match '^\s*testsigning\s+(Yes|Да|On|1)\s*$')) 'Guest test-signing enabled'
FiltersClear;Assert (@(LabPackages).Count -eq 0) 'No pre-existing Lab09Mf package';$key='HKLM:\SYSTEM\CurrentControlSet\Services\Lab09Mf';Assert (-not(Test-Path -LiteralPath $key)) 'No pre-existing Lab09Mf service'
$thumb=$TestCertificateThumbprint.ToUpperInvariant();$my=Get-Item -LiteralPath "Cert:\LocalMachine\My\$thumb";$trustedRoot=Get-Item -LiteralPath "Cert:\LocalMachine\Root\$thumb"
Assert ($my.HasPrivateKey -and $my.Subject -eq $my.Issuer -and $my.Thumbprint -eq $trustedRoot.Thumbprint -and $my.NotAfter -gt (Get-Date).AddHours(1) -and $my.NotBefore -le (Get-Date)) 'Existing valid test signing key and root'
$eku=@($my.Extensions|Where-Object {$_.Oid.Value -eq '2.5.29.37'}|ForEach-Object {$_.EnhancedKeyUsages}|ForEach-Object {$_.Value});Assert ($eku -contains '1.3.6.1.5.5.7.3.3') 'Code-signing EKU'
$store=[Security.Cryptography.X509Certificates.X509Store]::new('TrustedPublisher',[Security.Cryptography.X509Certificates.StoreLocation]::LocalMachine)
try{$store.Open([Security.Cryptography.X509Certificates.OpenFlags]::ReadOnly -bor [Security.Cryptography.X509Certificates.OpenFlags]::OpenExistingOnly);$found=@($store.Certificates.Find([Security.Cryptography.X509Certificates.X509FindType]::FindByThumbprint,$thumb,$false));Assert ($found.Count -eq 1 -and $found[0].Subject -eq $my.Subject) 'Existing matching TrustedPublisher certificate'}finally{$store.Close()}
$rsa=[Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPrivateKey($my);$pub=[Security.Cryptography.X509Certificates.RSACertificateExtensions]::GetRSAPublicKey($my)
if(-not $rsa -or -not $pub){throw 'Existing RSA key inaccessible'}
try{$probe=[Text.Encoding]::UTF8.GetBytes('Lab09Mf disposable VM key possession test only');$proof=$rsa.SignData($probe,[Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1);Assert ($pub.VerifyData($probe,$proof,[Security.Cryptography.HashAlgorithmName]::SHA256,[Security.Cryptography.RSASignaturePadding]::Pkcs1)) 'Existing test key signature verified'}finally{$rsa.Dispose();$pub.Dispose()}
$dir="$Volume\Lab09-mf-Test";$outside="$Volume\Lab09-mf-Outside"
if((Test-Path -LiteralPath $dir) -or (Test-Path -LiteralPath $outside)){throw 'Existing test fixtures: use a fresh dedicated test disk, never overwrite'}
$id=[guid]::NewGuid().ToString('N');$work=Join-Path ($env:SystemDrive+'\') "Lab09MfRun-$id";$evidence="$Volume\Lab9Evidence-$id"
if((Test-Path -LiteralPath $work) -or (Test-Path -LiteralPath $evidence)){throw 'Unexpected output path exists'}
New-Item -ItemType Directory -Path $work,$evidence|Out-Null
Start-Transcript -Path (Join-Path $evidence 'runtime-transcript.txt')
$primary=$null;$cleanupErrors=@();$loaded=$false;$attached=$false;$published=$null;$installed=$false;$installAttempted=$false;$expectedPath=$null;$script:baseline=$null
try{
 Write-Host "ISOLATED_VM_UUID=$uuid DEDICATED_DISK_SERIAL=$($disk.SerialNumber) VOLUME=$Volume"
 $packageHashes=@{
  'Lab09Mf.sys'='1A160AAB261B6B7B2CB9CE3A369DF95EBE7DCC539E6ECA0C770264EC5AF7EAA9'
  'Lab09Mf.inf'='3AFAEB7FAC3FA12F7C8FC0FC5FA63251E8899D4682A6C0C8CC0B27870933B934'
  'lab09mf.cat'='0839D9B62088328EE4BE5DB6E562F7353585CAC8A655DD347A6D222950CED4AA'
 }
 $toolHashes=@{
  'sign\appxpackaging.dll'='DFD97CB53F559227927A3209B302C38B29B014FC0F025C9162736430240F9D51'
  'sign\appxsip.dll'='69CF9267428FE86D596DD3E4C423089CFFB399147B5FB549A7D150830950F0A5'
  'sign\Microsoft.Windows.Build.Appx.AppxPackaging.dll.manifest'='F75D57FC67FDC20A80F0A309250E34F76F74F89533B74422BE09EECB9E184A2F'
  'sign\Microsoft.Windows.Build.Appx.AppxSip.dll.manifest'='BF9DADC2A05E46F479F8BDC4EBDA515682449CFE04794AFB9B8A9CF12EDF7F4E'
  'sign\Microsoft.Windows.Build.Appx.OpcServices.dll.manifest'='7BABCE6A576B434C71B93797AC6968963A9C23FEEA56D8D45FAEEAA8175907EC'
  'sign\Microsoft.Windows.Build.Signing.mssign32.dll.manifest'='E0C65F5B5F5AE116ABBB566DC7DDF95B666FC9A7F327AFA67502100954D8D713'
  'sign\Microsoft.Windows.Build.Signing.wintrust.dll.manifest'='9A6E1A316F4148EAACE69326F5F99A6A7AC4E9B58B5C22082F6603DD964BFAD9'
  'sign\mssign32.dll'='5532C1E7CE8320010B1AEE94FD6F3C2B07FB18F5EB8DAF59C224719A0BDD9BF9'
  'sign\opcservices.dll'='91BD01CDFC90397E55AEB0D6182545545EC62A14C43A358817D9D7F9BFDF3419'
  'sign\signtool.exe'='0D0189AF3356554A462C2A60D0D59F6006B68D743F5C0CC93C530B083706F075'
  'sign\signtool.exe.manifest'='C1A768E47B3D054EEE0D8AB9027EBA122A52BF6A058AE1C02E4DDCB96CF4B09F'
  'sign\wintrust.dll'='380C0A0C4EFF9E0B267FCF95E77D6D6023C97C0CCA26770B64DEBC9826FC6754'
  'sign\wintrust.dll.ini'='CA458C3FF25D27A7C61674EE9547F13FC70C7208583CBFBA75CA39B4098FA21C'
  'cat\Inf2Cat.exe'='B594728D38B271979367ABC8060A971B8E42422738009BE126710B1F5DD0FCBC'
  'cat\Microsoft.UniversalStore.HardwareWorkflow.Cabinets.dll'='0E6CFFC7B944B1357A7FEFE6FCE63221462CA06EAEF3D4CAD73ADC6D19F6B290'
  'cat\Microsoft.UniversalStore.HardwareWorkflow.Catalogs.dll'='7117E47751B1847BB7689275877494A1E3F3F89CCBAABA0D8C5F129B33B897D5'
  'cat\Microsoft.UniversalStore.HardwareWorkflow.InfReader.dll'='EB390CE8B00FDE9240351DE0AD4220885E5F8C0F23ED9E49442DFBEE76C27753'
  'cat\Microsoft.UniversalStore.HardwareWorkflow.SubmissionBuilder.dll'='3F3BFA00C54420BD5D4DB1E863B13A4029E0B4949C3504E13A9B412AE5842A18'
  'cat\WindowsProtectedFiles.xml'='B6DCF5D577C4EB96A63DBA8E8F952CC9A1B6E7C21C6C5784AEC82B261ABEC640'
 }
 $pkg=Join-Path $work 'package';$tool=Join-Path $work 'tools';New-Item -ItemType Directory -Path $pkg,"$tool\sign","$tool\cat"|Out-Null
 foreach($n in $toolHashes.Keys){Write-VerifiedCopy (Join-Path $ToolsRoot $n) (Join-Path $tool $n) $toolHashes[$n]}
 foreach($n in @('Lab09Mf.sys','Lab09Mf.inf')){Write-VerifiedCopy (Join-Path $PackageDirectory $n) (Join-Path $pkg $n) $packageHashes[$n]}
 Write-VerifiedCopy (Join-Path $PackageDirectory 'lab09mf.cat') (Join-Path $work 'original-catalog.cat') $packageHashes['lab09mf.cat']
 $sign="$tool\sign\signtool.exe";$cat="$tool\cat\Inf2Cat.exe"
 $r=Invoke-LabNative $sign @('/?');Show-NativeResult $r;Assert ($r.ExitCode -eq 0 -and $r.Text -match 'Usage: signtool') 'SignTool help launch'
 $r=Invoke-LabNative $cat @('/?');Show-NativeResult $r;Assert ($r.ExitCode -eq 0 -and $r.Text -match 'INF2CAT') 'Inf2Cat help launch'
 Run $sign @('sign','/sm','/s','My','/sha1',$thumb,'/fd','SHA256',"$pkg\Lab09Mf.sys")
 Run $cat @("/driver:$pkg",'/os:10_GE_X64','/verbose')
 Run $sign @('sign','/sm','/s','My','/sha1',$thumb,'/fd','SHA256',"$pkg\lab09mf.cat")
 foreach($n in @('Lab09Mf.sys','lab09mf.cat')){$sig=Get-AuthenticodeSignature -FilePath "$pkg\$n";Assert ($sig.Status -eq 'Valid' -and $sig.SignerCertificate.Thumbprint -eq $thumb) "Valid test signature: $n"}
 Run $sign @('verify','/pa','/v','/c',"$pkg\lab09mf.cat","$pkg\Lab09Mf.sys")
 Get-ChildItem -LiteralPath $pkg -File|Get-FileHash -Algorithm SHA256|Format-List
 Write-Host 'SIGNATURE_AND_CATALOG_PASS (test certificate, not production signing)'
 $script:baseline=(Get-WinEvent -LogName System -MaxEvents 1).RecordId
 $installAttempted=$true
 Run 'pnputil.exe' @('/add-driver',"$pkg\Lab09Mf.inf",'/install');$installed=$true
 $m=@(LabPackages);Assert ($m.Count -eq 1 -and $m[0].Driver -match '^oem\d+\.inf$') 'Exact published package identified'
 $published=$m[0].Driver;CheckHash $m[0].OriginalFileName $packageHashes['Lab09Mf.inf'];Write-Host "PUBLISHED_INF=$published"
 $s=Get-ItemProperty -LiteralPath $key;$expectedPath=$s.ImagePath
 Assert ($expectedPath -match '(?i)^\\SystemRoot\\System32\\DriverStore\\FileRepository\\lab09mf\.inf_amd64_[0-9a-f]+\\Lab09Mf\.sys$' -and $s.Type -eq 2 -and $s.Start -eq 3 -and @($s.DependOnService).Count -eq 1 -and $s.DependOnService -contains 'FltMgr') 'Exact installed demand-start filesystem filter service'
 New-Item -ItemType Directory -Path $dir,"$dir\sub",$outside|Out-Null
 Run 'fltmc.exe' @('load','Lab09Mf');$loaded=$true;Run 'fltmc.exe' @('filters')
 Run 'fltmc.exe' @('attach','Lab09Mf',$Volume);$attached=$true;Run 'fltmc.exe' @('instances','-f','Lab09Mf')
 CreateNewFile "$dir\new.txt";$h=[IO.File]::Open("$dir\new.txt",[IO.FileMode]::Open);$h.Dispose()
 try{$h=[IO.File]::Open("$dir\new.txt",[IO.FileMode]::CreateNew);$h.Dispose();throw 'Unexpected collision success'}catch [IO.IOException]{Write-Host 'PASS: existing-name create failed'}
 $h=[IO.FileStream]::new("$dir\delete.txt",[IO.FileMode]::CreateNew,[IO.FileAccess]::Write,[IO.FileShare]::ReadWrite,4096,[IO.FileOptions]::DeleteOnClose);try{$h.WriteByte(66)}finally{$h.Dispose()}
 Assert (-not(Test-Path -LiteralPath "$dir\delete.txt")) 'Actual DeleteOnClose removed fixture'
 CreateNewFile "$dir\sub\nested.txt";CreateNewFile "$outside\outside.txt"
 $deadline=(Get-Date).AddSeconds(30)
 do{Start-Sleep -Milliseconds 500;$rows=@(GetLabEvents)}until(((CountEvent $rows 2305 'new.txt') -ge 1 -and (CountEvent $rows 2306 'new.txt') -ge 1 -and (CountEvent $rows 2305 'delete.txt') -ge 1 -and ((CountEvent $rows 2306 'delete.txt')+(CountEvent $rows 2307 'delete.txt')) -ge 1) -or (Get-Date) -ge $deadline)
 $rows|Select-Object RecordId,TimeCreated,Id,ProviderName,@{n='FileName';e={$_.Properties[1].Value}},Message|Format-Table -Wrap
 Assert ((CountEvent $rows 2305 'new.txt') -eq 1) 'CREATE once, including existing open and failed create controls'
 Assert ((CountEvent $rows 2306 'new.txt') -ge 1) 'CLEANUP new.txt'
 Assert ((CountEvent $rows 2305 'delete.txt') -eq 1) 'CREATE delete.txt'
 Assert (((CountEvent $rows 2306 'delete.txt')+(CountEvent $rows 2307 'delete.txt')) -ge 1) 'CLEANUP for physically deleted file'
 if((CountEvent $rows 2307 'delete.txt') -ge 1){Write-Host 'ADDITIONAL_2307_INTENT_MARKER_OBSERVED'}else{Write-Host 'ADDITIONAL_2307_INTENT_MARKER_NOT_OBSERVED (nonrequired; actual deletion and CLEANUP verified)'}
 Assert (-not(@($rows|Where-Object {$_.Properties.Count -ge 2 -and $_.Properties[1].Value -in @('nested.txt','outside.txt')}).Count)) 'No nested/outside events'
 SaveLabEvents 'runtime-events'
 Run 'fltmc.exe' @('detach','Lab09Mf',$Volume);$attached=$false;Run 'fltmc.exe' @('unload','Lab09Mf');$loaded=$false;FiltersClear
 $before=@(GetLabEvents);CreateNewFile "$dir\after-unload.txt";Start-Sleep -Seconds 5;$after=@(GetLabEvents)
 Assert (($before.RecordId -join ',') -eq ($after.RecordId -join ',')) 'No new Lab09Mf events after unload'
 Write-Host 'RUNTIME_ASSERTIONS_PASS'
}catch{$primary=$_;Write-Host "PRIMARY_FAILURE: $($_.Exception.Message)"}finally{
 if($attached){try{Run 'fltmc.exe' @('detach','Lab09Mf',$Volume);$attached=$false}catch{$cleanupErrors += $_.Exception.Message}}
 if($loaded){try{Run 'fltmc.exe' @('unload','Lab09Mf');$loaded=$false}catch{$cleanupErrors += $_.Exception.Message}}
 if($installed -and $published -and $expectedPath -and -not $loaded -and -not $attached){
  try{
   FiltersClear;Run 'pnputil.exe' @('/delete-driver',$published,'/uninstall');Assert (@(LabPackages).Count -eq 0 -and -not(Test-Path -LiteralPath "$env:windir\INF\$published")) 'Published driver package absent'
   if(Test-Path -LiteralPath $key){
    $s=Get-ItemProperty -LiteralPath $key;$expectedDisplay="@$published,%DisplayName%;Lab09Mf educational file monitor"
    Assert ($s.Type -eq 2 -and $s.Start -in @(3,4) -and $s.ImagePath -eq $expectedPath -and $s.DisplayName -eq $expectedDisplay -and @($s.DependOnService).Count -eq 1 -and $s.DependOnService -contains 'FltMgr') 'Exact residual own test service identity'
    $svc=Get-Service -Name 'Lab09Mf' -ErrorAction SilentlyContinue;$svcStopped=$false;if($svc){try{$svcStopped=$svc.Status -eq 'Stopped'}finally{$svc.Dispose()}}
    $q=Invoke-LabNative 'sc.exe' @('query','Lab09Mf');Show-NativeResult $q
    if($q.ExitCode -eq 0){Assert (($q.Text -match '(?im)^\s*(STATE|СОСТОЯНИЕ)\s*:\s*1\b') -and (-not $svc -or $svcStopped)) 'SCM stopped status';Run 'sc.exe' @('delete','Lab09Mf')}
    elseif($q.ExitCode -notin @(1060,1072)){throw 'Unexpected SCM status; no deletion'}
   }
   $deadline=(Get-Date).AddSeconds(10);do{Start-Sleep -Milliseconds 500;$q=Invoke-LabNative 'sc.exe' @('query','Lab09Mf')}until($q.ExitCode -eq 1060 -or (Get-Date) -ge $deadline);Show-NativeResult $q
   Assert ($q.ExitCode -eq 1060 -and -not(Test-Path -LiteralPath $key)) 'SCM service and registry key absent';FiltersClear
   Write-Host 'UNINSTALL_PASS'
  }catch{$cleanupErrors += $_.Exception.Message}
 }elseif($installed){$cleanupErrors += 'Package installed but cleanup identity or runtime state uncertain; inspect disposable guest manually'}elseif($installAttempted){$cleanupErrors += 'Install attempted but success or exact identity unconfirmed; inspect dedicated guest driver store before reuse'}
 if($script:baseline -and @(GetLabEvents).Count){try{SaveLabEvents 'final-events'}catch{$cleanupErrors += $_.Exception.Message}}
 if($cleanupErrors.Count){Write-Host ('CLEANUP_ERRORS: '+($cleanupErrors -join '; '))}
 if(-not $primary -and -not $cleanupErrors.Count){Write-Host 'LAB09_MF_WINDOWS_ASSIGNMENT_ACCEPTANCE_PASS'}
 Stop-Transcript
}
if($primary){throw $primary};if($cleanupErrors.Count){throw 'Cleanup/evidence verification failed; preserve disposable guest and inspect'}
Write-Host "Evidence: $evidence"
