# Stage a verified rescue disk in AuxiliaryOS RAM. No mount or EFI execution.
param(
    [Parameter(Mandatory)][string]$Serial,
    [Parameter(Mandatory)][string]$Image,
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-fA-F]{64}$')][string]$Sha256,
    [string]$CopyTool
)
$ErrorActionPreference = 'Stop'
function Invoke-TargetAdb {
    & adb -s $Serial @args
    if ($LASTEXITCODE -ne 0) { throw "ADB $($args[0]) $($args[1]) failed ($LASTEXITCODE)" }
}
$disk = Get-Item -LiteralPath $Image
if ($disk.PSIsContainer -or $disk.Length -le 0) { throw 'Expected a regular image' }
if ((Get-FileHash -LiteralPath $disk.FullName -Algorithm SHA256).Hash -ne $Sha256) {
    throw 'Unexpected rescue image SHA-256'
}
if ((Invoke-TargetAdb shell 'uname -s').Trim() -cne 'AuxiliaryOS') {
    throw 'Expected AuxiliaryOS'
}
Invoke-TargetAdb root
if ((Invoke-TargetAdb shell 'id') -notmatch '^uid=0\(') { throw 'Expected root' }
if (-not ((Invoke-TargetAdb shell 'mount') -match '^tmpfs on /run type tmpfs \(rw[,)]')) {
    throw 'Expected writable /run tmpfs'
}
$dir = '/run/p0-' + [guid]::NewGuid().ToString('N')
Invoke-TargetAdb shell "mkdir -m 700 $dir"
$copy = '/p0-copy'
if ($CopyTool) {
    $copy = "$dir/p0-copy"
    Invoke-TargetAdb push (Get-Item -LiteralPath $CopyTool).FullName $copy
    Invoke-TargetAdb shell "chmod 700 $copy"
}
Invoke-TargetAdb shell "test -x $copy"
Invoke-TargetAdb push -Z $disk.FullName "$dir/in.img"
$hash = $Sha256.ToLowerInvariant()
Invoke-TargetAdb shell "$copy $dir/in.img $dir $hash"
Invoke-TargetAdb shell "ktools losetup -r $dir/rescue.img"
Invoke-TargetAdb shell 'lsblk | grep loop'
