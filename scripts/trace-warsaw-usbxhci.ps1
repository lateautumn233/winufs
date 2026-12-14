param([ValidateRange(10,180)][int]$Seconds = 120)
$ErrorActionPreference = 'Stop'
$provider = 'Microsoft-Windows-USB-USBXHCI'
$session = 'WarsawUsbXhci'
$root = Join-Path $PSScriptRoot 'usb-xhci'
New-Item -ItemType Directory -Force -Path $root | Out-Null
$etl = Join-Path $root ('xhci-' + (Get-Date -Format yyyyMMdd-HHmmss) + '.etl')
$xmlPath = [IO.Path]::ChangeExtension($etl, '.xml')
$summaryPath = [IO.Path]::ChangeExtension($etl, '.summary.txt')
$reportPath = [IO.Path]::ChangeExtension($etl, '.report.txt')
$log = [IO.Path]::ChangeExtension($etl, '.txt')
if (Get-Process logman -ErrorAction SilentlyContinue) { throw 'Another logman process is running' }
& logman.exe stop $session -ets 2>$null | Out-Null
$keywords = '0x400000099021' # Default, HWVerifyHost, Device/Rundown, ControllerCommand, Measures and transfer-performance events.
$started = $false
try {
    & logman.exe start $session -p $provider $keywords 5 -o $etl -f bincirc -max 64 -ets
    if ($LASTEXITCODE) { throw "Could not start USBXHCI ETW session ($LASTEXITCODE)" }
    $started = $true
    Write-Output "Tracing USBXHCI controller/transaction errors for $Seconds seconds"
    Start-Sleep -Seconds $Seconds
} finally {
    if ($started) {
        & logman.exe stop $session -ets
        if ($LASTEXITCODE) { Write-Warning "Could not stop USBXHCI ETW session ($LASTEXITCODE)" }
    }
}
$convert = @(& tracerpt.exe $etl -o $xmlPath -of XML -y -summary $summaryPath -report $reportPath 2>&1)
if ($LASTEXITCODE) { throw "tracerpt failed ($LASTEXITCODE): $($convert -join ' ')" }
$doc = [xml](Get-Content -LiteralPath $xmlPath -Raw)
$ns = New-Object System.Xml.XmlNamespaceManager($doc.NameTable)
$ns.AddNamespace('e', 'http://schemas.microsoft.com/win/2004/08/events/event')
$events = $doc.SelectNodes('/Events/e:Event', $ns)
$slotIds = New-Object 'System.Collections.Generic.HashSet[uint32]'
$devicePointers = New-Object 'System.Collections.Generic.HashSet[string]'
$lines = [Collections.Generic.List[string]]::new()
$transferCounts = @{}
foreach ($event in $events) {
    $system = $event.SelectSingleNode('./e:System', $ns)
    if (!$system -or $system.SelectSingleNode('./e:Provider', $ns).GetAttribute('Guid').Trim('{}') -ne '30e1d284-5d88-459c-83fd-6345b39b19ec') { continue }
    $eventId = [int]$system.SelectSingleNode('./e:EventID', $ns).InnerText
    if ($eventId -notin 8,10,11,13,30,41,49,50) { continue }
    $data = @{}
    foreach ($item in $event.SelectNodes('./e:EventData/e:Data', $ns)) {
        $data[[string]$item.GetAttribute('Name')] = [string]$item.InnerText.Trim()
    }
    if ($eventId -eq 8) {
        $vid = $data['fid_idVendor'] -replace '^0x',''
        $productId = $data['fid_idProduct'] -replace '^0x',''
        if ($vid -ieq '045e' -and $productId -ieq '064d' -and $data.ContainsKey('fid_SlotId')) {
            [void]$slotIds.Add([uint32]$data['fid_SlotId'])
            [void]$devicePointers.Add($data['fid_UsbDevice'])
            $lines.Add(("id=8 target-slot={0} speed={1} portpath={2}" -f $data['fid_SlotId'],$data['DeviceSpeed'],$data['PortPath']))
        }
        continue
    }
    if ($eventId -eq 10 -and $devicePointers.Contains($data['fid_UsbDevice'])) {
        $lines.Add('id=10 target-device-removed')
        continue
    }
    if ($eventId -in 11,13 -and $devicePointers.Contains($data['fid_UsbDevice'])) {
        $lines.Add(("id={0} target-endpoint={1}" -f $eventId,$data['fid_bEndpointAddress']))
        continue
    }
    if ($eventId -eq 41) {
        if (!$data.ContainsKey('fid_SlotId') -or !$slotIds.Contains([uint32]$data['fid_SlotId'])) { continue }
        $key = '{0}/{1}/{2}' -f $data['fid_SlotId'],$data['fid_EndpointContextIndex'],$data['fid_BytesTotal']
        if (!$transferCounts.ContainsKey($key)) { $transferCounts[$key]=0 }
        $transferCounts[$key]++
        continue
    }
    if ($eventId -in 30,49,50) {
        $values = foreach ($name in 'fid_Description','fid_CommandTRB','fid_EventTRB','ErrorPortNumber','PortStatusAndControl','IsPortErrorRecovered','WasPortErrorReported','WasPortRecoveryAssisted','ReasonCode','RecoveryAction','Parameter3','Parameter4','fid_UcxController') {
            if ($data.ContainsKey($name)) { "$name=$($data[$name])" }
        }
        $time = $system.SelectSingleNode('./e:TimeCreated', $ns).GetAttribute('SystemTime')
        $lines.Add(('{0} id={1} {2}' -f $time,$eventId,($values -join ' ')))
    }
}
foreach ($key in ($transferCounts.Keys | Sort-Object)) { $lines.Add("transfer slot/endpoint/bytes=$key count=$($transferCounts[$key])") }
$lines | Set-Content -LiteralPath $log -Encoding utf8
"ETL=$etl"
"SUMMARY=$log"
"EVENTS=$($lines.Count)"
$lost = Select-String -LiteralPath $summaryPath -Pattern 'Events\s+Lost|EventsLost' | Select-Object -First 1
if ($null -eq $lost) { 'TRACE_SUMMARY=not found' } else { "TRACE_SUMMARY=$($lost.Line.Trim())" }
$lines | Select-Object -First 100
Remove-Item -LiteralPath $xmlPath,$reportPath -Force -ErrorAction SilentlyContinue
