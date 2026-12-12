# Offline, exported ARM64 WinPE index 1. Never service the running host.
param([Parameter(Mandatory)][string]$Iso)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$mount = "$root\mount"
$wim = "$root\media\sources\boot.wim"
$sys = "$mount\Windows\System32"
function Invoke-Servicing {
    & dism.exe /English @args | Select-Object -Last 3
    if ($LASTEXITCODE) {throw 'DISM failed'}
}
if ((Test-Path "$root\media") -or (Test-Path "$root\boot.wim")) {throw 'Use a fresh KD work directory'}
$Iso=(Resolve-Path -LiteralPath $Iso).Path
& 7z.exe e $Iso "-o$root" 'sources\boot.wim' | Select-Object -Last 3
if ($LASTEXITCODE) {throw 'WIM extraction failed'}
& 7z.exe x $Iso "-o$root\media" 'efi\*' 'boot\boot.sdi' | Select-Object -Last 3
if ($LASTEXITCODE) {throw 'EFI extraction failed'}
New-Item -ItemType Directory -Path "$root\media\sources",$mount | Out-Null
if ((Get-FileHash "$root\boot.wim").Hash -ne '50F861F68052C38D4813D770D032857968EF11CB94279676C32943830F159D07') {throw 'Unexpected ISO WIM'}
Invoke-Servicing /Export-Image "/SourceImageFile:$root\boot.wim" /SourceIndex:1 "/DestinationImageFile:$wim" /Bootable /Compress:fast
Invoke-Servicing /Mount-Image "/ImageFile:$wim" /Index:1 "/MountDir:$mount"
try {
    foreach ($file in 'kdnet.dll','kd_8003_5143.dll','boot\winload.efi','drivers\storufs.sys') {
        (Get-Item "$sys\$file").VersionInfo | Select-Object OriginalFilename,FileVersion
    }
    if (Test-Path "$sys\winpeshl.ini") {throw 'Unexpected shell override'}
    $hive='HKLM\WinUfsKdOffline'
    reg.exe load $hive "$sys\config\SYSTEM"
    if ($LASTEXITCODE) {throw 'Cannot load offline SYSTEM'}
    try {
        $sets = reg.exe query $hive | Select-String '\\ControlSet[0-9]+$'
        if ($sets.Count -ne 1 -or "$sets" -notmatch 'ControlSet001$') {throw 'Unexpected control sets'}
        $svc="$hive\ControlSet001\Services\storufs"
        $values=reg.exe query $svc
        if ($LASTEXITCODE -or "$values" -match 'StartOverride') {throw 'Check storufs'}
        reg.exe add $svc /v Start /t REG_DWORD /d 4 /f
        if ($LASTEXITCODE -or "$(reg.exe query $svc /v Start)" -notmatch 'REG_DWORD\s+0x4\b') {throw 'storufs active'}
    } finally {
        reg.exe unload $hive
        if ($LASTEXITCODE) {throw 'SYSTEM still mounted'}
    }
    (Get-Content "$root\p0-start.cmd").Replace('BYDJ-4.0.3-28000','ARM64-25H2-KD') | Set-Content "$sys\startnet.cmd" -Encoding Ascii
} catch {
    Invoke-Servicing /Unmount-Image "/MountDir:$mount" /Discard
    throw
}
Invoke-Servicing /Unmount-Image "/MountDir:$mount" /Commit
(Get-FileHash $wim).Hash
