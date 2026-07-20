@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\benchmark-media.ps1" %*
exit /b %ERRORLEVEL%
