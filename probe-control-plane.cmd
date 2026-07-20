@echo off
setlocal
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-control-plane.ps1" %*
exit /b %ERRORLEVEL%
