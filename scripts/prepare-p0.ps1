# Run only on a disposable copy of the BYDJ ARM64 rescue media.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Work)
$ErrorActionPreference = 'Stop'
$Work = (Resolve-Path $Work).Path
$mount = Join-Path $Work 'mount'
$media = Join-Path $Work 'media'
$wim = Join-Path $media 'sources\boot.wim'
$sys = Join-Path $mount 'Windows\System32'
$hive = 'HKLM\WinUfsP0'
function Invoke-Checked([string]$Tool, [string[]]$Arguments) {
    & $Tool @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Tool failed ($LASTEXITCODE)" }
}
function Invoke-DismChecked([string[]]$Options) {
    Invoke-Checked dism.exe (@('/English') + $Options) | Select-Object -Last 4
}
function Update-RescueHive([bool]$VerifyOnly) {
    Invoke-Checked reg.exe @('load',$hive,"$sys\config\SYSTEM")
    try {
        $key = "$hive\ControlSet001\Services\storufs"
        $sets = & reg.exe query $hive | Select-String '\\ControlSet[0-9]+$'
        if ($sets.Count -ne 1 -or "$sets" -notmatch 'ControlSet001$') { throw 'Unexpected control sets' }
        if (!(Test-Path "$sys\drivers\storufs.sys") -or !(Test-Path "$sys\drivers\storport.sys")) {
            throw 'Unexpected storage package layout'
        }
        # Keep registry handles in reg.exe so PowerShell cannot pin the WIM.
        $service = Invoke-Checked reg.exe @('query',$key)
        if ("$service" -match '\\StartOverride\b') {
            throw 'Review StartOverride before proceeding'
        }
        if (!$VerifyOnly) {
            Invoke-Checked reg.exe @('add',$key,'/v','Start','/t','REG_DWORD','/d','4','/f')
        }
        $start = Invoke-Checked reg.exe @('query',$key,'/v','Start')
        if ("$start" -notmatch 'REG_DWORD\s+0x4\b') { throw 'storufs is not disabled' }
        Write-Output 'storufs Start=4 (inbox package retained)'
    } finally {
        Invoke-Checked reg.exe @('unload',$hive)
    }
}
foreach ($path in 'efi\boot\bootaa64.efi','efi\microsoft\boot\bcd','boot\boot.sdi','sources\boot.wim') {
    if (!(Test-Path "$media\$path" -PathType Leaf)) { throw "Missing $path" }
}
if ((Get-FileHash $wim).Hash -ne '7B3A783ECCFEDB31429054BEB63176826AB4C3CD02C8C60334C148264B4F53C4') {
    throw 'Expected pristine BYDJ 4.0.3-VI boot.wim'
}
if (!(Test-Path $mount)) { New-Item -Type Directory $mount | Out-Null }
$mounted = $false
try {
    Invoke-DismChecked @('/Mount-Image',"/ImageFile:$wim",'/Index:1',"/MountDir:$mount")
    $mounted = $true
    Update-RescueHive $false
    $startup = Get-Content "$PSScriptRoot\p0-start.cmd"
    Set-Content "$sys\startnet.cmd" $startup -Encoding Ascii
    Set-Content "$sys\winpeshl.ini" @('[LaunchApps]','%SYSTEMROOT%\System32\cmd.exe, /k %SYSTEMROOT%\System32\startnet.cmd') -Encoding Ascii
    Invoke-DismChecked @('/Unmount-Image',"/MountDir:$mount",'/Commit')
    $mounted = $false
    Invoke-DismChecked @('/Mount-Image',"/ImageFile:$wim",'/Index:1',"/MountDir:$mount")
    $mounted = $true
    Update-RescueHive $true
    if (Compare-Object $startup (Get-Content "$sys\startnet.cmd") -SyncWindow 0) { throw 'Startup script mismatch' }
    if (!(Select-String -Path "$sys\winpeshl.ini" -SimpleMatch 'startnet.cmd')) { throw 'Missing launch entry' }
    foreach ($name in 'boot\winload.efi','sc.exe','findstr.exe','wpeinit.exe','pnputil.exe','cmd.exe') {
        if (!(Test-Path "$sys\$name")) { throw "Missing $name" }
    }
} finally {
    if ($mounted) { Invoke-DismChecked @('/Unmount-Image',"/MountDir:$mount",'/Discard') }
}
Get-FileHash $wim | Format-List
