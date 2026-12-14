# Debug host: prepare booting the VHDX on the phone's /data. AuxiliaryOS (kexec-auxos.sh, FBE probe on by default)
# mounts the decrypted userdata on /data, publishes it as block device userdata-view, and its vhdmap unit maps the
# /data/*.vhdx and /data/<plain dir>/*.vhdx files at boot as read-only dm disks scanned for partitions (f2fs
# extents + VHDX BAT -> dm linear table).
#   host.py run stage-vhdx.ps1 [SERIAL] [VHDX]     VHDX: the file to boot, default /vhdx/pe.vhdx (other VHDX files on
#   /data, such as a scratch disk, are mapped too)
# Steps: check the boot-time mapping (map /vhdx here if the unit did not, comparing spread reads with the reference
# reader), mount the VHDX's ESP (the FAT partition; Windows puts an MSR first) read-only at /mnt/esp and create the
# EFI runtime without a boot disk (a kexec boot disk must be a RAM loop): every disk is published, the dm disk
# read-only, UFS behind the firewall. Then efi-run.ps1 starts /mnt/esp/EFI/Boot/bootaa64.efi and bootmgr finds its
# disk through the loaded image's device path. The boot menu offers the same loader; its default stays AuxiliaryOS.
param([string]$Serial = $env:WINUFS_SERIAL, [string]$Vhdx = '/vhdx/pe.vhdx')
$ErrorActionPreference = 'Continue'
function Invoke-Phone { & adb -s $Serial @args; if ($LASTEXITCODE) { throw "adb $args" } }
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
Invoke-Phone shell 'dmesg' | Select-String 'userdata view|DE ready|FBE unlock|firewall' |
    ForEach-Object { $_.Line.Substring(0, [Math]::Min(140, $_.Line.Length)) }
# /run/vhdmap/<disk> holds "<source device> <file>": the disk of $Vhdx
# (AuxiliaryOS' adb shell does not expand wildcards: read each file)
function Find-Disk {
    foreach ($d in @(& adb -s $Serial shell 'ls /run/vhdmap 2>/dev/null' | ForEach-Object { "$_".Trim() } | Where-Object { $_ })) {
        if ("$(& adb -s $Serial shell "cat /run/vhdmap/$d")".Trim() -match " $([regex]::Escape($Vhdx))$") { $d }
    }
}
$disk = @(Find-Disk)
if (!$disk) { Invoke-Phone shell 'vhdmap --scan=/vhdx --depth 0 --source /dev/userdata-view --verify 16'; $disk = @(Find-Disk) }
if ($disk.Count -ne 1) { throw "expected one mapped disk for $Vhdx, got '$($disk -join ' ')'" }
$disk = $disk[0]
Invoke-Phone shell "cat /run/vhdmap/$disk; ls /dev | grep $disk"
Invoke-Phone shell "mkdir -p /mnt/esp; for p in 1 2 3 4; do mount -t vfat -o ro /dev/$disk`$p /mnt/esp 2>/dev/null && echo ESP=$disk`$p && break; done; ls /mnt/esp/EFI/Boot && efi create --pages 4096 --execution native --handoff kexec"
Invoke-Phone shell 'dmesg | tail -5'
