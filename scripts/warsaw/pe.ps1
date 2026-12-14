# Debug host: WinPE address and commands over the KDNET link (pe-sshd, key-only, SYSTEM shell).
#   host.py run pe.ps1 wait [SECONDS]        receive the announce on UDP 50052, add the /32 route, print the IP
#   host.py run pe.ps1 IP "command"          run one cmd.exe command (keep it non-interactive)
#   host.py run pe.ps1 IP reboot             wpeutil reboot: back to Android
# Images from round 57 on take the fixed address 169.254.3.5 (scripts/pe-ssh/netup.go); the /32 route through the
# KDNET adapter is added on demand.
# Known-hosts per address: pe-<ip>_hosts (host keys change on every RAM boot).
param([Parameter(Mandatory)][string]$Target, [string]$Command = 'ver')
$ErrorActionPreference = 'Continue'   # adb writes progress to stderr; failures are checked through $LASTEXITCODE
if ($Target -eq 'wait') {
    $t = if ($Command -match '^\d+$') { [int]$Command } else { 180 }
    & ([scriptblock]::Create((Get-Content wait-pe.ps1 -Raw))) -TimeoutSeconds $t
    return
}
if ($Command -eq 'reboot') { $Command = 'wpeutil reboot' }
$nic = Get-NetIPAddress -AddressFamily IPv4 -IPAddress 169.254.3.4
if (!(Get-NetRoute -DestinationPrefix "$Target/32" -InterfaceIndex $nic.InterfaceIndex -ErrorAction SilentlyContinue)) {
    New-NetRoute -DestinationPrefix "$Target/32" -InterfaceIndex $nic.InterfaceIndex -NextHop 0.0.0.0 -PolicyStore ActiveStore | Out-Null
}
$hosts = "pe-$($Target.Replace('.', '-'))_hosts"
# WinPE makes a new host key on every RAM boot and the address is now fixed: a changed key means a new boot,
# so forget the old one and retry once (still pinned within one boot).
function Pe { ssh -n -b 169.254.3.4 -o ConnectTimeout=6 -o BatchMode=yes -o "UserKnownHostsFile=$hosts" -o StrictHostKeyChecking=accept-new "LocalUser@$Target" $Command }
# (capturing ssh output with 2>&1 hangs under host.py's stdin bootstrap: let it print directly)
Pe
if ($LASTEXITCODE -eq 255 -and (Test-Path $hosts)) {
    Remove-Item $hosts
    Pe
}
