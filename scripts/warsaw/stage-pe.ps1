# Debug host: copy a RAM image to the phone (running AuxiliaryOS) and create the EFI runtime over it.
#   host.py run stage-pe.ps1 F:\Warsaw45\ufs56.img
# Checks: AuxiliaryOS, root, /run tmpfs; prints the UFS read-only lines of dmesg. The loop and ESP are read-only.
param([Parameter(Mandatory)][string]$Image, [string]$Serial = $env:WINUFS_SERIAL)
$ErrorActionPreference = 'Continue'   # adb writes progress to stderr; failures are checked through $LASTEXITCODE
function Invoke-Phone { & adb -s $Serial @args; if ($LASTEXITCODE) { throw "adb $args" } }
# wait up to 3 minutes for the phone to come up in AuxiliaryOS after kexec
$deadline = (Get-Date).AddMinutes(3)
while ((Get-Date) -lt $deadline) {
    $os = (& adb -s $Serial shell uname -s 2>$null)
    if ("$os".Trim() -eq 'AuxiliaryOS') { break }
    Start-Sleep 3
}
if ((Invoke-Phone shell uname -s).Trim() -ne 'AuxiliaryOS') { throw 'phone is not in AuxiliaryOS' }
Invoke-Phone root
Start-Sleep 2
if ((Invoke-Phone shell id) -notmatch '^uid=0') { throw 'root' }
if (!((Invoke-Phone shell mount) -match 'tmpfs on /run type tmpfs')) { throw '/run is not tmpfs' }
Invoke-Phone shell 'dmesg' | Select-String 'write.protect|UFS.*read.only|UFS.*readonly' |
    ForEach-Object { $_.Line.Substring(0, [Math]::Min(130, $_.Line.Length)) }
Invoke-Phone push -Z $Image /run/kd34.img
Invoke-Phone shell 'ktools losetup -r /run/kd34.img && mkdir -p /mnt/esp && mount -t vfat -o ro /dev/loop01 /mnt/esp && ls /mnt/esp/EFI/Boot && efi create --pages 4096 --execution native --handoff kexec --boot-disk loop0'
Invoke-Phone shell 'dmesg | tail -5'
