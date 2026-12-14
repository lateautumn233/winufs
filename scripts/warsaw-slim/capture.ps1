$ErrorActionPreference='Stop'
$v="$pwd\zh\warsaw.vhdx"
if((Get-VHD $v).DiskNumber -ne (Get-Partition -DriveLetter R).DiskNumber -or !(Get-Disk -Number (Get-VHD $v).DiskNumber).IsReadOnly){throw 'source'}
Set-Location slim
@'
[ExclusionList]
\System Volume Information
\$Recycle.Bin
\Windows\Temp\*
\Windows\Logs\*
\Windows\SoftwareDistribution\Download\*
\Windows\Web\4K
\Windows\Web\Wallpaper\Theme*
\Windows\Media
\Windows\WinSxS\Backup\*
\Windows\System32\OneDriveSetup.exe
\Windows\SysWOW64\OneDriveSetup.exe
\Program Files (x86)\Microsoft\Edge
\Program Files (x86)\Microsoft\EdgeCore
\Program Files (x86)\Microsoft\EdgeUpdate
\Program Files\Microsoft OneDrive
\Users\Default\AppData\Local\Microsoft\OneDrive
'@ |Set-Content capture.ini -Encoding ASCII
cmd.exe /c ".\lib\wimlib-imagex.exe capture R:\ system.wim Warsaw --config=capture.ini --compress=LZX --threads=6 >capture.log 2>&1"
"exit=$LASTEXITCODE";Get-Item system.wim|ft Length
