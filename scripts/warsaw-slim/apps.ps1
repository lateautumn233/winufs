$v="$pwd\zh\warsaw.vhdx"
$disk=(Get-VHD $v).DiskNumber
if(!$disk -or (Get-Partition -DriveLetter W).DiskNumber -ne $disk -or (Get-Partition -DriveLetter S).DiskNumber -ne $disk){throw 'disk mismatch'}

if(!(Select-String -Path zh\apply.log -SimpleMatch 'operation completed successfully')){throw 'apply incomplete'}
$targets='Clipchamp.Clipchamp','Microsoft.BingNews','Microsoft.BingWeather','Microsoft.MicrosoftOfficeHub','Microsoft.MicrosoftSolitaireCollection','Microsoft.OutlookForWindows','Microsoft.Todos','Microsoft.WindowsFeedbackHub','Microsoft.Xbox.TCUI','Microsoft.XboxGamingOverlay','Microsoft.XboxIdentityProvider','Microsoft.XboxSpeechToTextOverlay','Microsoft.YourPhone','MSTeams'
$before=(Get-Volume W).SizeRemaining
$apps=Get-AppxProvisionedPackage -Path W:\
$apps.DisplayName|Set-Content zh\before.txt
foreach($app in $apps){
 if ($app.DisplayName -in $targets){
    Remove-AppxProvisionedPackage -Path W:\ -PackageName $app.PackageName|Out-Null
    $app.DisplayName|Add-Content zh\removed.txt
 }
}
$left=Get-AppxProvisionedPackage -Path W:\
$left.DisplayName|Set-Content zh\after.txt
$left|Where-Object DisplayName -in $targets|select DisplayName
"Removed $($apps.Count-$left.Count); saved $(((Get-Volume W).SizeRemaining-$before)/1MB) MiB" |Tee-Object zh\slim.log
