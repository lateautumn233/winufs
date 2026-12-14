param(
    [switch]$BootDebug, [switch]$BootManagerDebug, [switch]$KeepKey, [switch]$Eem,
    [ipaddress]$HostIp = "169.254.3.4",
    [ValidateSet(1,2)][int]$BusParams = 1
)
$ErrorActionPreference = 'Stop'
if ($HostIp.AddressFamily -ne 'InterNetwork' -or $HostIp.IPAddressToString -in '0.0.0.0','169.254.255.255','255.255.255.255') {
    throw 'Specify the IPv4 address of the Windows USB-EEM adapter'
}
$bcd = Join-Path $PSScriptRoot 'media\efi\microsoft\boot\bcd'
if (!(Test-Path -LiteralPath $bcd -PathType Leaf)) {throw 'Missing offline BCD'}
function Set-OfflineBcd {
    $output = & bcdedit.exe /store $bcd @args
    if ($LASTEXITCODE) {throw "Offline BCD operation failed: $($args[0]) $($args[1])"}
}
$previousEem = @{}
foreach ($id in '{bootmgr}','{default}','{dbgsettings}') {
    $entries = & bcdedit.exe /store $bcd /enum $id
    if ($LASTEXITCODE) {throw "Cannot inspect $id"}
    $previousEem[$id] = [bool]($entries -match '^loadoptions\s+EEM\s*$')
    if ($Eem -and ($entries -match '^loadoptions\s') -and !$previousEem[$id]) {
        throw "Refusing to overwrite custom loadoptions for $id"
    }
}
# The key remains in the private working store. Do not echo dbgsettings.
if (!$KeepKey) {
    Set-OfflineBcd /dbgsettings NET "HOSTIP:$HostIp" PORT:50000 NEWKEY
}
Set-OfflineBcd /set '{dbgsettings}' hostip $HostIp.IPAddressToString
Set-OfflineBcd /set '{dbgsettings}' port 50000
Set-OfflineBcd /set '{dbgsettings}' dhcp yes
if ($Eem) { Set-OfflineBcd /set '{default}' dbgtransport kdnet.dll }
if ($BootManagerDebug) {
    $dir=Split-Path -Parent $bcd
    & 7z.exe e -y "$PSScriptRoot\media\sources\boot.wim" "-o$dir" 'Windows\Boot\EFI\kd_8003_5143.dll' | Out-Null
    if ($LASTEXITCODE -gt 1 -or !(Test-Path "$dir\kd_8003_5143.dll")) {throw 'Missing EFI debug extension'}
    Copy-Item "$dir\kd_8003_5143.dll" "$PSScriptRoot\media\efi\boot\kd_8003_5143.dll"
}
Set-OfflineBcd /bootdebug '{bootmgr}' $(Set-OfflineBcd /set '{dbgsettings}' hostip $HostIp.IPAddressToString
Set-OfflineBcd /set '{dbgsettings}' port 50000
Set-OfflineBcd /set '{dbgsettings}' dhcp yes
if ($Eem) { Set-OfflineBcd /set '{default}' dbgtransport kdnet.dll }
if ($BootManagerDebug) {'on'} else {'off'})
Set-OfflineBcd /set '{dbgsettings}' busparams $BusParams
foreach ($id in '{bootmgr}','{default}','{dbgsettings}') {
    if ($Eem) {
        Set-OfflineBcd /set $id loadoptions EEM
    } elseif ($previousEem[$id]) {
        Set-OfflineBcd /deletevalue $id loadoptions
    }
}
Set-OfflineBcd /debug '{default}' on
Set-OfflineBcd /bootdebug '{default}' $(if ($BootDebug) {'on'} else {'off'})
$settings = & bcdedit.exe /store $bcd /enum all
if ($LASTEXITCODE) {throw 'Cannot read BCD'}
$dbg = & bcdedit.exe /store $bcd /enum '{dbgsettings}'
if ($LASTEXITCODE -or !($dbg -match "^busparams\s+$BusParams\s*$")) {throw 'Unexpected DBG2 index'}
foreach ($entry in 'debugtype\s+NET',('hostip\s+' + [regex]::Escape($HostIp.IPAddressToString)),'port\s+50000','dhcp\s+Yes') {
    if (!($dbg -match "^$entry\s*$")) {throw "BCD verification failed: $entry"}
}
if (!($settings -match '^debug\s+Yes\s*$')) {throw 'Kernel debugging disabled'}
foreach ($id in '{bootmgr}','{default}') {
    $entries = & bcdedit.exe /store $bcd /enum $id
    $expected = if (($id -eq '{bootmgr}' -and $BootManagerDebug) -or ($id -eq '{default}' -and $BootDebug)) {'Yes'} else {'No'}
    if ($LASTEXITCODE -or !($entries -match "^bootdebug\s+$expected\s*$")) {throw "Unexpected bootdebug for $id"}
    if ([bool]($entries -match '^loadoptions\s+EEM\s*$') -ne $Eem.IsPresent) {throw "Unexpected EEM setting for $id"}
    Write-Output "$id bootdebug $expected"
}
$settings | Where-Object {$_ -match '^(busparams|debugtype|hostip|port|dhcp|debug|bootdebug|loadoptions)\s'}
