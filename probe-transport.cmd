@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-transport.ps1" %*
exit /b %ERRORLEVEL%

