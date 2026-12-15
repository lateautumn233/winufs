# Debug host: KDNET listener (kd.exe, port 50000, key from D:\winufs\kd\bcd34) and commands to it.
#   host.py run kd.ps1 status          last lines of kd37.log and the listener process
#   host.py run kd.ps1 start           start the listener in the background (one at a time)
#   host.py run kd.ps1 go              send "g" when the target is stopped at the initial break (DebugService2)
#   host.py run kd.ps1 cmd "!process 0 0"   send any command lines
#   host.py run kd.ps1 tail [N]
# Do not scan SMMU MMIO from KD (round 42 bug-checked the target).
param([Parameter(Mandatory)][string]$Action, [string]$Arg = '')
$ErrorActionPreference = 'Stop'
Set-Location D:\winufs\kd
$log = 'kd37.log'
function Running { $id = Get-Content kd35.pid -ErrorAction SilentlyContinue; $id -and (Get-Process -Id $id -ErrorAction SilentlyContinue) }
switch ($Action) {
    'status' { "listener running: $([bool](Running))"; Get-Content $log -Tail 5 }
    'tail' { Get-Content $log -Tail ([int]($(if ($Arg) { $Arg } else { 20 }))) }
    'go' {
        if ((Get-Content $log -Tail 3) -match 'DebugService2') { '.echo GO;g' | Set-Content kd35.in -Encoding ASCII; Start-Sleep 2 }
        else { 'not at the initial break' }
        Get-Content $log -Tail 3
    }
    'cmd' { $Arg | Set-Content kd35.in -Encoding ASCII; Start-Sleep 3; Get-Content $log -Tail 15 }
    'start' {
        if (Running) { 'already running'; break }
        $body = @'
$ErrorActionPreference='Stop'
Set-Location D:\winufs\kd
$kd=Join-Path (Get-AppxPackage Microsoft.WinDbg).InstallLocation 'amd64\kd.exe'
$settings=bcdedit /store D:\winufs\kd\bcd34 /enum '{dbgsettings}'
if(!("$($settings -match '^key\s+')" -match '^key\s+(\S+)')){throw 'settings'}
$p=New-Object System.Diagnostics.Process
$p.StartInfo.FileName=$kd
$p.StartInfo.WorkingDirectory=$pwd.Path
$p.StartInfo.Arguments='-b -logo kd37.log -c ".echo STOP37;vertarget;k;!process 0 0" -k net:port=50000,key='+$Matches[1]
$p.StartInfo.UseShellExecute=$false
$p.StartInfo.RedirectStandardInput=$true
$p.StartInfo.RedirectStandardOutput=$true
$p.StartInfo.RedirectStandardError=$true
$p.StartInfo.CreateNoWindow=$true
[void]$p.Start()
$o=$p.StandardOutput.ReadToEndAsync();$e=$p.StandardError.ReadToEndAsync()
$p.Id|Set-Content kd35.pid
while(!$p.WaitForExit(350)){ if(Test-Path kd35.in){$c=Get-Content kd35.in;Remove-Item kd35.in;foreach($l in $c){$p.StandardInput.WriteLine($l)}} }
'@
        Set-Content kd-listener.ps1 $body -Encoding UTF8
        # as a scheduled task: a Start-Process child dies with the host.py SSH session, leaving kd.exe without its
        # input pump (kd35.in never read, round 93), and a WMI-created one exited at once in round 97
        schtasks /create /f /tn WinufsKd /sc once /st 00:00 /rl highest /tr `
            'powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File D:\winufs\kd\kd-listener.ps1' | Out-Null
        schtasks /run /tn WinufsKd | Out-Null
        Start-Sleep 3
        "listener running: $([bool](Running))"
    }
    default { throw "unknown action $Action" }
}
