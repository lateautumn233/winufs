@echo off
setlocal
set "log=%SystemDrive%\winufs-p0.log"
> "%log%" echo WINUFS_P0 image=ARM64-25H2-KD index=1 phase=start
>> "%log%" echo boot=%SystemDrive% arch=%PROCESSOR_ARCHITECTURE% time=%DATE% %TIME%
echo %time% wpeinit begin>X:\ssh-time.log
wpeinit -unattend:X:\ssh\unattend.xml >> "%log%" 2>&1
set "wpe_rc=%errorlevel%"
echo %time% wpeinit end rc=%wpe_rc% >>X:\ssh-time.log
wpeutil InitializeNetwork /NoWait >> "%log%" 2>&1
echo %time% network started>>X:\ssh-time.log
type X:\ssh-time.log
call X:\ssh\boot57.cmd >X:\ssh-start.log 2>&1
type X:\ssh-start.log
ping -n 3 127.0.0.1 >nul
netstat -an -p tcp | X:\Windows\System32\find.exe ":22 "
if errorlevel 1 echo SSH listener missing
pnputil /enum-devices /connected /class SCSIAdapter /services /drivers >> "%log%" 2>&1
reg query HKLM\SYSTEM\CurrentControlSet\Services\storufs /v Start >> "%log%" 2>&1
echo phase=offline-check-only result=CHECK_REQUIRED>>"%log%"
endlocal
if exist X:\sshd.log type X:\sshd.log
