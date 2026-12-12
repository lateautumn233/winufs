# Run on the development PC. Keep the BCD, images and debugger logs private.
param([int]$TimeoutSeconds = 600)
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$store="$PSScriptRoot\media\efi\microsoft\boot\bcd"
$settings = & bcdedit.exe /store $store /enum '{dbgsettings}'
$keyline = $settings -match '^key\s+'
if (!$keyline -or "$keyline" -notmatch '^key\s+([a-z0-9]+(?:\.[a-z0-9]+){3})\s*$') { throw 'Missing KDNET key' }
$key=$Matches[1]
$kd=Join-Path (Get-AppxPackage Microsoft.WinDbg).InstallLocation 'amd64\kd.exe'
if (Get-NetUDPEndpoint -LocalPort 50005 -ErrorAction SilentlyContinue) {throw 'UDP 50005 in use'}
$log='listen-'+(Get-Date -Format yyyyMMdd-HHmmss)+'.log'
$p=New-Object System.Diagnostics.Process
$p.StartInfo.FileName=$kd
$p.StartInfo.WorkingDirectory=$PSScriptRoot
$p.StartInfo.Arguments='-b -logo '+$log+' -c ".echo WINUFS_KD_CONNECTED;vertarget;r pc;g" -k net:port=50005,key='+$key
$p.StartInfo.UseShellExecute=$false
$p.StartInfo.RedirectStandardInput=$true
$p.StartInfo.RedirectStandardOutput=$true
$p.StartInfo.RedirectStandardError=$true
$p.StartInfo.CreateNoWindow=$true
if (!$p.Start()){throw 'Debugger did not start'}
try {
    $stdout=$p.StandardOutput.ReadToEndAsync()
    $stderr=$p.StandardError.ReadToEndAsync()
    $p.Id | Set-Content .\listener.pid
    $log | Set-Content .\listener.logname
    if ($p.WaitForExit($TimeoutSeconds*1000)) {throw "KD exited ($($p.ExitCode))"}
} finally {
    if (!$p.HasExited) {$p.Kill()}
    $p.Dispose()
}
