# Debug host: copy the VHDX to the phone (Android, adb root) as a pinned f2fs file, then give the phone back to
# the Linux dev box (usbip).
#   host.py run put-vhdx.ps1 [VHDX] [DIR_WITH_VHDXPUT] [SERIAL] [BUSID] [DST]
#   defaults I:\warsaw\pe.vhdx, vhdx1 (under pe46), DST /data/vhdx/pe.vhdx
# The dev box must not run an adb server meanwhile (adb kill-server there first). The file is pushed to
# /data/local/tmp, then vhdxput copies it into /data/vhdx/pe.vhdx (pinned, fallocated: in-place writes from
# Windows never need new blocks) and the temporary copy is deleted.
param([string]$Vhdx = 'I:\warsaw\pe.vhdx', [string]$Tools = 'vhdx1', [string]$Serial = $env:WINUFS_SERIAL,
      [string]$BusId = '3-4', [string]$Dst = '/data/vhdx/pe.vhdx')
$ErrorActionPreference = 'Continue'   # adb and usbipd write progress to stderr; $LASTEXITCODE is checked
function Invoke-Phone { & adb -s $Serial @args; if ($LASTEXITCODE) { throw "adb $args" } }
$tmp = '/data/local/tmp/put.vhdx'
usbipd unbind --busid $BusId 2>&1 | Out-Null
try {
    $t = (Get-Date).AddMinutes(1)
    while ((Get-Date) -lt $t -and (& adb -s $Serial get-state 2>$null) -ne 'device') { Start-Sleep 2 }
    Invoke-Phone root | Out-Null
    Start-Sleep 2
    Invoke-Phone wait-for-device
    Invoke-Phone push (Join-Path $pwd "$Tools\vhdxput") /data/local/tmp/vhdxput | Select-Object -Last 1
    Invoke-Phone push $Vhdx $tmp | Select-Object -Last 1
    Invoke-Phone shell "chmod 755 /data/local/tmp/vhdxput && mkdir -p /data/vhdx && /data/local/tmp/vhdxput $tmp $Dst; r=`$?; rm -f $tmp; exit `$r"
    Invoke-Phone shell 'ls -l /data/vhdx; df -h /data | tail -1'
} finally {
    adb kill-server 2>$null
    usbipd unbind --busid $BusId 2>&1 | Out-Null
    Start-Sleep 3
    usbipd bind --busid $BusId --force 2>&1 | Select-String -NotMatch 'hrdevmon'
}
