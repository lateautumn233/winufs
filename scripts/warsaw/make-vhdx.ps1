# Debug host: install a WinPE flat (no RAM disk) into a fixed VHDX for booting from the phone's /data/vhdx
# (winf2fs docs/vhdx-boot-plan.md; on the phone AuxiliaryOS vhdmap maps it for bootmgr, f2fsvd.sys is the system disk).
#   host.py run make-vhdx.ps1 PKG OVERLAY VD [OUT] [SIZEMB]   e.g. pkg66 overlay66 vhdx1\f2fsvd.sys (positional:
#   host.py passes arguments as strings, so -Name does not bind)
# Pkg (under pe46): a package pack-pe.ps1 has already signed (winufs.inf/.sys/.cat, f2fs.sys). Vd (under pe46):
# f2fsvd.sys, signed here. Result: GPT = ESP (bootmgr + BCD: test signing, KDNET as bcd53) + NTFS "PE" with
# boot.wim applied, winufs added, f2fs and f2fsvd as boot services, the overlay copied over it, and the NTFS
# volume preassigned X: (BYDJ's and the overlay's scripts expect X:). Windows' fixed VHDX has every block
# allocated in order, so writes at boot land on blocks the file already owns. 4 KiB logical sectors (4Kn).
param(
    [Parameter(Mandatory)][string]$Pkg,
    [string]$Overlay = '',
    [string]$Vd = '',
    [string]$Out = 'I:\warsaw\pe.vhdx',
    [int]$SizeMB = 8192,
    [string]$Wim = 'F:\Library\Downloads\BYDJ-PE-V4.0.3-VI\data\boot\BOOT\boot.wim',
    [string]$VhdxPath = '/vhdx/pe.vhdx',
    [string]$Cert = 'Warsaw WinUFS RAM Test 53',
    [string]$KdNet = 'kdnet-28000\kdnet.dll'
)
$ErrorActionPreference = 'Stop'
$tool = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe'
$pkgDir = Join-Path $pwd $Pkg
foreach ($f in 'winufs.inf', 'winufs.sys', 'winufs.cat') {
    if (!(Test-Path "$pkgDir\$f")) { throw "$f missing in $pkgDir (run pack-pe.ps1 on it first)" }
}
if ($Vd) {
    $vdSys = Join-Path $pwd $Vd
    & $tool sign /fd certHash /s My /n $Cert $vdSys | Select-Object -Last 1
    if ($LASTEXITCODE) { throw 'sign f2fsvd' }
}
New-Item -ItemType Directory -Force (Split-Path $Out) | Out-Null
if (Test-Path $Out) {
    Dismount-DiskImage -ImagePath $Out -ErrorAction SilentlyContinue | Out-Null
    Remove-Item $Out
}
# 4 KiB logical sectors like the UFS below: AuxiliaryOS maps the VHDX as a dm disk with the decrypted userdata
# view's 4 KiB blocks (its GPT must be at byte 4096), and in-place writes from Windows need no read-modify-write
New-VHD -Path $Out -SizeBytes ([int64]$SizeMB * 1MB) -Fixed -LogicalSectorSizeBytes 4096 -PhysicalSectorSizeBytes 4096 | Out-Null

$disk = Mount-DiskImage -ImagePath $Out -PassThru | Get-Disk
try {
    Initialize-Disk -Number $disk.Number -PartitionStyle GPT
    $esp = New-Partition -DiskNumber $disk.Number -Size 260MB -GptType '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'
    Format-Volume -Partition $esp -FileSystem FAT32 -NewFileSystemLabel EFI -Confirm:$false | Out-Null
    $esp | Add-PartitionAccessPath -AssignDriveLetter
    $sys = New-Partition -DiskNumber $disk.Number -UseMaximumSize -AssignDriveLetter
    Format-Volume -Partition $sys -FileSystem NTFS -NewFileSystemLabel PE -Confirm:$false | Out-Null
    $esp = Get-Partition -DiskNumber $disk.Number -PartitionNumber $esp.PartitionNumber
    $sys = Get-Partition -DiskNumber $disk.Number -PartitionNumber $sys.PartitionNumber
    $s = $esp.DriveLetter
    $v = $sys.DriveLetter
    "VHDX disk $($disk.Number): ESP ${s}:, PE ${v}:"

    dism /English /Apply-Image "/ImageFile:$Wim" /Index:1 "/ApplyDir:${v}:\" | Select-Object -Last 1
    if ($LASTEXITCODE) { throw 'apply-image' }
    dism /English "/Image:${v}:\" /Add-Driver "/Driver:$pkgDir\winufs.inf" | Select-Object -Last 1
    if ($LASTEXITCODE) { throw 'add-driver winufs' }
    if ($Overlay) {
        robocopy (Join-Path $pwd $Overlay) "${v}:\" /E /NFL /NDL /NJH /NP | Select-Object -Last 3
        if ($LASTEXITCODE -ge 8) { throw 'overlay' }
    }
    if (Test-Path "$pkgDir\f2fs.sys") { Copy-Item "$pkgDir\f2fs.sys" "${v}:\Windows\System32\drivers\f2fs.sys" -Force }
    if ($Vd) { Copy-Item $vdSys "${v}:\Windows\System32\drivers\f2fsvd.sys" -Force }
    # BYDJ's winpeshl.ini runs its own chain (wpeinit, WinPE initialization.ps1, the Startup folder's StartUp.cmd),
    # never startnet.cmd: the overlay's startnet (netup, pe-sshd) did not run in round 91. Start it from the same
    # Startup folder, next to BYDJ's own; X:\boots.txt gets a line per boot (the persistence check).
    if (Test-Path "${v}:\Program Files\StartAllBack\StartUp.cmd") {
        $st = "${v}:\ProgramData\Microsoft\Windows\Start Menu\Programs\Startup"
        New-Item -ItemType Directory -Force $st | Out-Null
        Set-Content "$st\winufs.cmd" @(
            '@echo off',
            'echo boot %date% %time% >> X:\boots.txt',
            # pe46's base has this rule built in, BYDJ has none
            'netsh advfirewall firewall add rule name=Warsaw-SSH dir=in action=allow protocol=TCP localport=22 remoteip=169.254.3.4 > X:\winufs-fw.log 2>&1',
            'call X:\Windows\System32\startnet.cmd > X:\winufs-startup.log 2>&1'
        ) -Encoding Ascii
        'Startup\winufs.cmd added'
    }
    # Pristine BYDJ has no kdnet.dll: the kernel's KDNET (BCD dbgtransport kdnet.dll) then never starts while
    # bootmgr and winload debug fine (round 88). It must match the build: pe46\boot.wim carries a 26100 one, which
    # made winload reset (round 89); kdnet-28000\ holds the 26H1 ADK arm64 WinPE's (10.0.28000.1, add-on
    # 10.1.28000.3481). The image's copy belongs to TrustedInstaller.
    $kd = "${v}:\Windows\System32\kdnet.dll"
    $want = (Get-Item $KdNet).VersionInfo.FileVersion
    if (!(Test-Path $kd) -or (Get-Item $kd).VersionInfo.FileVersion -ne $want) {
        if (Test-Path $kd) {
            takeown /f $kd | Out-Null
            icacls $kd /grant '*S-1-5-32-544:F' | Out-Null
        }
        Copy-Item $KdNet $kd -Force
        "kdnet.dll -> $want"
    }

    reg load HKLM\WinufsVhdx "${v}:\Windows\System32\config\SYSTEM" | Out-Null
    try {
        if (Test-Path "$pkgDir\f2fs.sys") {
            $k = 'HKLM\WinufsVhdx\ControlSet001\Services\f2fs'
            reg add $k /v Type /t REG_DWORD /d 2 /f | Out-Null
            reg add $k /v Start /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v ErrorControl /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v Group /t REG_SZ /d 'File System' /f | Out-Null
            reg add $k /v ImagePath /t REG_EXPAND_SZ /d '\SystemRoot\System32\drivers\f2fs.sys' /f | Out-Null
            'f2fs service added'
        }
        if ($Vd) {
            # same service as winf2fs tests/boot/edit-pe.ps1 vd
            $k = 'HKLM\WinufsVhdx\ControlSet001\Services\f2fsvd'
            reg add $k /v Type /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v Start /t REG_DWORD /d 0 /f | Out-Null
            reg add $k /v ErrorControl /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v Group /t REG_SZ /d 'SCSI Class' /f | Out-Null
            reg add $k /v ImagePath /t REG_EXPAND_SZ /d 'System32\drivers\f2fsvd.sys' /f | Out-Null
            reg add $k /v DisplayName /t REG_SZ /d 'f2fs VHDX boot disk' /f | Out-Null
            reg add $k /v VhdxPath /t REG_SZ /d $VhdxPath /f | Out-Null
            # only the winufs userdata disk: the raw UFS LUN shows the same userdata but never takes writes
            reg add $k /v WinufsOnly /t REG_DWORD /d 1 /f | Out-Null
            'f2fsvd service added'
        }
        # the system volume as X: (mount manager: "DMIO:ID:" + GPT partition GUID)
        $guid = [guid]$sys.Guid
        $data = ([Text.Encoding]::ASCII.GetBytes('DMIO:ID:') + $guid.ToByteArray() | ForEach-Object { $_.ToString('x2') }) -join ''
        reg add 'HKLM\WinufsVhdx\MountedDevices' /v '\DosDevices\X:' /t REG_BINARY /d $data /f | Out-Null
        "X: = $guid"
    } finally {
        [gc]::Collect()
        reg unload HKLM\WinufsVhdx | Out-Null
    }

    # /offline: otherwise bcdboot picks the 2023-CA EFI_EX files by the debug host's own Secure Boot db (BYDJ has none)
    bcdboot "${v}:\Windows" /s "${s}:" /f UEFI /offline
    if ($LASTEXITCODE) { throw 'bcdboot' }
    $bcd = "${s}:\EFI\Microsoft\Boot\BCD"
    bcdedit /store $bcd /set '{default}' testsigning on | Out-Null
    bcdedit /store $bcd /set '{default}' debug on | Out-Null
    bcdedit /store $bcd /set '{default}' ems on | Out-Null
    bcdedit /store $bcd /set '{default}' detecthal on | Out-Null
    bcdedit /store $bcd /set '{dbgsettings}' debugtype NET | Out-Null
    bcdedit /store $bcd /set '{dbgsettings}' hostip 169.254.3.4 | Out-Null
    bcdedit /store $bcd /set '{dbgsettings}' port 50000 | Out-Null
    bcdedit /store $bcd /set '{dbgsettings}' key 1.2.3.4 | Out-Null
    bcdedit /store $bcd /set '{dbgsettings}' busparams 1 | Out-Null
    # as bcd53 (the RAM images): without EEM the kernel's KDNET never comes up on the phone's USB (round 87:
    # bootmgr and winload debugged fine, the kernel never connected, so no network and no SSH either)
    bcdedit /store $bcd /set '{dbgsettings}' loadoptions EEM | Out-Null
    bcdedit /store $bcd /set '{dbgsettings}' dhcp yes | Out-Null
    bcdedit /store $bcd /set '{default}' loadoptions EEM | Out-Null
    bcdedit /store $bcd /set '{default}' dbgtransport kdnet.dll | Out-Null
    bcdedit /store $bcd /timeout 0 | Out-Null
    bcdedit /store $bcd /enum all | Select-String 'identifier|标识符|device|path|testsigning|debug|hostip|port|busparams'
    Get-ChildItem -Recurse "${s}:\EFI" -Include *.efi | Select-Object FullName, Length | Format-Table -AutoSize | Out-String -Width 160
    Get-Volume -DriveLetter $v | Select-Object DriveLetter, Size, SizeRemaining | Format-Table | Out-String
} finally {
    Dismount-DiskImage -ImagePath $Out | Out-Null
}
Get-Item $Out | Select-Object FullName, Length | Format-List | Out-String
