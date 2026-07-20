@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-webrtc.ps1" %*
exit /b %ERRORLEVEL%

