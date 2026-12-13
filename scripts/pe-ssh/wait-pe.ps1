param([int]$TimeoutSeconds=240)
$ErrorActionPreference='Stop'
$local = '169.254.3.4'
$nic = Get-NetIPAddress -AddressFamily IPv4 -IPAddress $local
$rule = New-NetFirewallRule -DisplayName 'Warsaw PE temporary address receiver' -Direction Inbound -Action Allow -InterfaceAlias $nic.InterfaceAlias -LocalAddress $local -RemoteAddress 169.254.0.0/16 -Protocol UDP -LocalPort 50052 -PolicyStore ActiveStore
try {
    $socket = [Net.Sockets.UdpClient]::new([Net.IPEndPoint]::new([ipaddress]$local,50052))
    $end = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while([DateTime]::UtcNow -lt $end){
        $socket.Client.ReceiveTimeout = [Math]::Max(1,[int]($end-[DateTime]::UtcNow).TotalMilliseconds)
        $peer = [Net.IPEndPoint]::new([ipaddress]::Any,0)
        try {
            $data = $socket.Receive([ref]$peer)
        } catch {
            if ($_.Exception.GetBaseException().NativeErrorCode -eq 10060) { break }
            throw
        }
        if([Text.Encoding]::ASCII.GetString($data) -cne 'warsaw-pe-ssh-v1'){continue}
        $ip = $peer.Address.IPAddressToString
        if($ip -notlike '169.254.*' -or $ip -eq $local){continue}
        $entry=Get-NetNeighbor -InterfaceIndex $nic.InterfaceIndex -IPAddress $ip -ErrorAction SilentlyContinue
        if($entry.LinkLayerAddress -ne '00-11-7E-32-CF-F2'){continue}
        if (!(Get-NetRoute -DestinationPrefix "$ip/32" -InterfaceIndex $nic.InterfaceIndex -ErrorAction SilentlyContinue)) {
            New-NetRoute -DestinationPrefix "$ip/32" -InterfaceIndex $nic.InterfaceIndex -NextHop 0.0.0.0 -PolicyStore ActiveStore | Out-Null
        }
        Write-Output $ip
        return
    }
    throw 'WinPE address timeout'
} finally {
    if($socket){$socket.Close()}
    $rule | Remove-NetFirewallRule
}
