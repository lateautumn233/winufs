@echo off
setlocal
X:\ssh\ip.exe
if errorlevel 1 exit /b 1
set /p PEIP=<X:\pe-ip.txt
echo %time% pe-sshd start>>X:\ssh-time.log
start "PE SSH" /b X:\ssh\pe-sshd.exe -addr %PEIP%:22
start "PE address" /b X:\ssh\announce.exe %PEIP%
endlocal
