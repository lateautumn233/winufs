# Debug host: change the BCD on the ESP of a VHDX made by make-vhdx.ps1, then print it.
#   host.py run vhdx-bcd.ps1 bootdebug|nobootdebug|show [VHDX]
# bootdebug: bootmgr and winload break into the kernel debugger (KDNET as {dbgsettings}) too, so a boot that
# stops before the NT kernel's own KD connection can be followed there.
param([Parameter(Mandatory)][ValidateSet('bootdebug', 'nobootdebug', 'show')][string]$Action,
      [string]$Vhdx = 'I:\warsaw\pe.vhdx')
$ErrorActionPreference = 'Stop'
$disk = Mount-DiskImage -ImagePath $Vhdx -PassThru | Get-Disk
try {
    $esp = Get-Partition -DiskNumber $disk.Number | Where-Object GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
    if (-not $esp.DriveLetter) {
        $esp | Add-PartitionAccessPath -AssignDriveLetter
        $esp = Get-Partition -DiskNumber $disk.Number -PartitionNumber $esp.PartitionNumber
    }
    $bcd = "$($esp.DriveLetter):\EFI\Microsoft\Boot\BCD"
    if ($Action -ne 'show') {
        $v = if ($Action -eq 'bootdebug') { 'on' } else { 'off' }
        bcdedit /store $bcd /set '{bootmgr}' bootdebug $v | Out-Null
        bcdedit /store $bcd /set '{default}' bootdebug $v | Out-Null
    }
    bcdedit /store $bcd /enum all | Select-String 'identifier|标识符|bootdebug|debug |device|path'
} finally {
    Dismount-DiskImage -ImagePath $Vhdx | Out-Null
}
