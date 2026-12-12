@echo off
setlocal
set "log=%SystemDrive%\winufs-p0.log"
> "%log%" echo WINUFS_P0 image=BYDJ-4.0.3-28000 index=1 phase=start
>> "%log%" echo boot=%SystemDrive% arch=%PROCESSOR_ARCHITECTURE% time=%DATE% %TIME%
wpeinit >> "%log%" 2>&1
if errorlevel 1 goto failed
>> "%log%" echo phase=pnp
pnputil /enum-devices /connected /class SCSIAdapter /services /drivers >> "%log%" 2>&1
if errorlevel 1 goto failed
sc.exe query storufs >> "%log%" 2>&1
sc.exe query winufs >> "%log%" 2>&1
sc.exe query type= driver state= active > "%SystemDrive%\p0-loaded.txt"
if errorlevel 1 goto failed
findstr /i /c:"storufs" /c:"winufs" "%SystemDrive%\p0-loaded.txt" >> "%log%"
if errorlevel 2 goto failed
if not errorlevel 1 goto failed
if /i not "%SystemDrive%"=="X:" goto failed
>> "%log%" echo phase=complete result=NO_UFS_SERVICE_ACTIVE
goto show
:failed
>> "%log%" echo phase=failed result=CHECK_REQUIRED
:show
type "%log%"
endlocal
