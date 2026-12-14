$ErrorActionPreference='Stop'
Set-Location slim
$v="$pwd\warsaw.vhdx"
if(Test-Path $v){throw 'existing disk'}
New-VHD -Path $v -Dynamic -SizeBytes 24GB -BlockSizeBytes 1MB -LogicalSectorSizeBytes 512|Out-Null
$disk=Mount-VHD -Path $v -NoDriveLetter -Passthru|Get-Disk
if($disk.PartitionStyle -ne 'RAW' -or $disk.BusType -ne 'File Backed Virtual'){throw "unexpected $($disk.BusType)"}
$disk|Initialize-Disk -PartitionStyle GPT
$esp=New-Partition -DiskNumber $disk.Number -Size 300MB -GptType '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}' -DriveLetter S
$esp|Format-Volume -FileSystem FAT32 -NewFileSystemLabel WARSAWESP -Confirm:$false|Out-Null

$os=New-Partition -DiskNumber $disk.Number -UseMaximumSize -DriveLetter W
$os|Format-Volume -FileSystem NTFS -NewFileSystemLabel WARSAW -Confirm:$false|Out-Null

cmd.exe /c ".\lib\wimlib-imagex.exe apply system.wim 1 W:\ --compact=LZX >apply.log 2>&1"
"exit=$LASTEXITCODE"
Get-Content apply.log -Tail 3
Get-VHD $v|Format-Table FileSize
Get-Volume W|Format-Table Size,SizeRemaining
