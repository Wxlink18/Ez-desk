@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-media.ps1" %*
exit /b %ERRORLEVEL%
