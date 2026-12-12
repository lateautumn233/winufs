param([switch]$BootDebug)
$ErrorActionPreference = 'Stop'
$bcd = Join-Path $PSScriptRoot 'media\efi\microsoft\boot\bcd'
if (!(Test-Path -LiteralPath $bcd -PathType Leaf)) {throw 'Missing offline BCD'}
function Set-OfflineBcd {
    $output = & bcdedit.exe /store $bcd @args
    if ($LASTEXITCODE) {throw "Offline BCD operation failed: $($args[0]) $($args[1])"}
}
# The key remains in the private working store. Do not echo dbgsettings.
Set-OfflineBcd /dbgsettings NET HOSTIP:169.254.255.255 PORT:50005 NEWKEY NODHCP
Set-OfflineBcd /set '{dbgsettings}' busparams 1
Set-OfflineBcd /debug '{default}' on
Set-OfflineBcd /bootdebug '{default}' $(if ($BootDebug) {'on'} else {'off'})
$settings = & bcdedit.exe /store $bcd /enum all
if ($LASTEXITCODE) {throw 'Cannot read BCD'}
foreach ($entry in 'busparams\s+1','debugtype\s+NET','hostip\s+169\.254\.255\.255','port\s+50005','dhcp\s+No','debug\s+Yes') {
    if (!($settings -match "^$entry\s*$")) {throw "BCD verification failed: $entry"}
}
$settings | Where-Object {$_ -match '^(busparams|debugtype|hostip|port|dhcp|debug|bootdebug)\s'}
