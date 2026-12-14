# Debug host: sign a winufs package, inject it into a copy of the WinPE boot.wim and pack a bootable RAM image.
#   host.py run pack-pe.ps1 PKGDIR NAME [OVERLAYDIR]   e.g. pkg56 ufs56  ->  F:\Warsaw45\ufs56.img
# OVERLAYDIR (optional, under pe46) is copied over the image root: Windows\System32\startnet.cmd, ssh\*, ...
# PKGDIR (under D:\winufs\remote\pe46) holds winufs.inf + winufs.sys; the .cat is regenerated. An f2fs.sys there
# (winf2fs) is signed, copied to System32\drivers and registered as a boot-time file system service (WinPE has no sc.exe).
# Base: pe46\boot.wim (storufs disabled, SSH tools), D:\winufs\kd\kd34.img (ESP layout), pe46\bcd53 (KDNET+testsigning).
param(
    [Parameter(Mandatory)][string]$Pkg,
    [Parameter(Mandatory)][string]$Name,
    [string]$Overlay = '',
    [string]$BaseWim = 'boot.wim',
    [string]$Bcd = 'bcd53',
    [string]$BaseImg = 'D:\winufs\kd\kd34.img',
    [string]$Cert = 'Warsaw WinUFS RAM Test 53'
)
$ErrorActionPreference = 'Stop'
$tool = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe'
$pkgDir = Join-Path $pwd $Pkg
& $tool sign /fd certHash /s My /n $Cert "$pkgDir\winufs.sys" | Select-Object -Last 1
if ($LASTEXITCODE) { throw 'sign sys' }
Remove-Item "$pkgDir\winufs.cat" -ErrorAction SilentlyContinue
.\p1\tools\Inf2Cat.exe "/driver:$pkgDir" /os:10_VB_ARM64 | Select-Object -Last 1
if ($LASTEXITCODE) { throw 'inf2cat' }
& $tool sign /fd certHash /s My /n $Cert "$pkgDir\winufs.cat" | Select-Object -Last 1
if ($LASTEXITCODE) { throw 'sign cat' }

$wim = "F:\Warsaw45\$Name.wim"
$img = "F:\Warsaw45\$Name.img"
$m = 'F:\Warsaw45\mount53'
if (Test-Path "$m\Windows") { dism /English /Unmount-Image "/MountDir:$m" /Discard | Select-Object -Last 1 }
Copy-Item $BaseWim $wim -Force
dism /English /Mount-Image "/ImageFile:$wim" /index:1 "/MountDir:$m" | Select-Object -Last 1
if ($LASTEXITCODE) { throw 'mount' }
try {
    dism /English "/Image:$m" /Add-Driver "/Driver:$pkgDir\winufs.inf" | Select-Object -Last 1
    if ($LASTEXITCODE) { throw 'add-driver' }
    if (Test-Path "$pkgDir\f2fs.sys") {
        & $tool sign /fd certHash /s My /n $Cert "$pkgDir\f2fs.sys" | Select-Object -Last 1
        if ($LASTEXITCODE) { throw 'sign f2fs' }
        Copy-Item "$pkgDir\f2fs.sys" "$m\Windows\System32\drivers\f2fs.sys" -Force
        reg load HKLM\WinufsPe "$m\Windows\System32\config\SYSTEM" | Out-Null
        try {
            $k = 'HKLM\WinufsPe\ControlSet001\Services\f2fs'
            reg add $k /v Type /t REG_DWORD /d 2 /f | Out-Null
            reg add $k /v Start /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v ErrorControl /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v Group /t REG_SZ /d 'File System' /f | Out-Null
            reg add $k /v ImagePath /t REG_EXPAND_SZ /d '\SystemRoot\System32\drivers\f2fs.sys' /f | Out-Null
            'f2fs service added'
        } finally {
            [gc]::Collect()
            reg unload HKLM\WinufsPe | Out-Null
        }
    }
    if (Test-Path "$pkgDir\f2fsvd.sys") {
        # the VHDX as a boot-start virtual disk (as make-vhdx.ps1); its path in f2fsvd.path, else /vhdx/pe.vhdx
        $vhdxPath = if (Test-Path "$pkgDir\f2fsvd.path") { (Get-Content "$pkgDir\f2fsvd.path" -Raw).Trim() } else { '/vhdx/pe.vhdx' }
        & $tool sign /fd certHash /s My /n $Cert "$pkgDir\f2fsvd.sys" | Select-Object -Last 1
        if ($LASTEXITCODE) { throw 'sign f2fsvd' }
        Copy-Item "$pkgDir\f2fsvd.sys" "$m\Windows\System32\drivers\f2fsvd.sys" -Force
        reg load HKLM\WinufsPe "$m\Windows\System32\config\SYSTEM" | Out-Null
        try {
            $k = 'HKLM\WinufsPe\ControlSet001\Services\f2fsvd'
            reg add $k /v Type /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v Start /t REG_DWORD /d 0 /f | Out-Null
            reg add $k /v ErrorControl /t REG_DWORD /d 1 /f | Out-Null
            reg add $k /v Group /t REG_SZ /d 'SCSI Class' /f | Out-Null
            reg add $k /v ImagePath /t REG_EXPAND_SZ /d 'System32\drivers\f2fsvd.sys' /f | Out-Null
            reg add $k /v DisplayName /t REG_SZ /d 'f2fs VHDX boot disk' /f | Out-Null
            reg add $k /v VhdxPath /t REG_SZ /d $vhdxPath /f | Out-Null
            # only the winufs userdata disk: the raw UFS LUN shows the same userdata but never takes writes
            reg add $k /v WinufsOnly /t REG_DWORD /d 1 /f | Out-Null
            "f2fsvd service added: $vhdxPath"
        } finally {
            [gc]::Collect()
            reg unload HKLM\WinufsPe | Out-Null
        }
    }
    if ($Overlay) {
        robocopy (Join-Path $pwd $Overlay) $m /E /NFL /NDL /NJH /NP | Select-Object -Last 3
        if ($LASTEXITCODE -ge 8) { throw 'overlay' }
    }
} catch {
    dism /English /Unmount-Image "/MountDir:$m" /Discard | Select-Object -Last 1
    throw
}
dism /English /Unmount-Image "/MountDir:$m" /Commit | Select-Object -Last 1
if ($LASTEXITCODE) { throw 'commit' }

$py = @"
from pyfatfs.PyFatFS import PyFatFS
import shutil, os, sys
base, wim, bcd, img = sys.argv[1:5]
shutil.copyfile(base, img)
f = PyFatFS(img, offset=1048576)
with open(wim, 'rb') as s, f.openbin('/SOURCES/BOOT.WIM', 'r+') as d:
    shutil.copyfileobj(s, d, 2**20)
with open(bcd, 'rb') as s, f.openbin('/EFI/microsoft/BOOT/BCD', 'r+') as d:
    d.write(s.read())
f.close()
f = PyFatFS(img, offset=1048576, read_only=True)
print('boot.wim', f.getsize('/SOURCES/BOOT.WIM'), os.stat(wim).st_size)
f.close()
"@
$pyFile = Join-Path $env:TEMP 'winufs-pack.py'
Set-Content $pyFile $py -Encoding ASCII
python $pyFile $BaseImg $wim (Join-Path $pwd $Bcd) $img
if ($LASTEXITCODE) { throw 'pack' }
Get-Item $img | Select-Object FullName, Length | Format-List | Out-String
