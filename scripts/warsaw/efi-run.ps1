# Debug host: start bootaa64.efi from the staged ESP (after stage-pe.ps1). The phone leaves AuxiliaryOS for WinPE.
#   host.py run efi-run.ps1 [IMAGE]    another EFI program, e.g. /run/f2fsboot.efi after stage-vhdx.ps1
param([string]$Image = '/mnt/esp/EFI/Boot/bootaa64.efi', [string]$Serial = $env:WINUFS_SERIAL)
$ErrorActionPreference = 'Continue'
adb -s $Serial root
Start-Sleep 2
if ((adb -s $Serial shell id) -notmatch '^uid=0') { throw 'root' }
adb -s $Serial shell "killall -STOP desktop-session; killall -TERM window-manager notificationd assistive desktop-shell; sleep 1; setsid -f nohup efi run --runtime 2 --debug-yield $Image </dev/null >/run/kd-result  2>&1"
'efi run started'
