@echo off
setlocal
powershell -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-input.ps1" %*
exit /b %ERRORLEVEL%
