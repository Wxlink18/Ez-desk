@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\publish-agent.ps1" %*
exit /b %ERRORLEVEL%
