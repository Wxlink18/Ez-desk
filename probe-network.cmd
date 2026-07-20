@echo off
setlocal
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-network.ps1" %*
exit /b %ERRORLEVEL%
