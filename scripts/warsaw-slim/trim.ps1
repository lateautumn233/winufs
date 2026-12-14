$ErrorActionPreference='Stop'
$v="$pwd\slim\warsaw.vhdx"
$disk=(Get-VHD $v).DiskNumber
if(!$disk -or (Get-Partition -DriveLetter W).DiskNumber -ne $disk -or (Get-Partition -DriveLetter S).DiskNumber -ne $disk){throw 'disk mismatch'}

foreach($name in (Get-Content "$PSScriptRoot\capabilities.txt")){
 Remove-WindowsCapability -Path W:\ -Name $name
}
