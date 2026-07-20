@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-m8.ps1" %*
