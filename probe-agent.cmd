@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-agent.ps1" %*
exit /b %ERRORLEVEL%
