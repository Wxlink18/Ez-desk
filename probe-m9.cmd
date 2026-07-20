@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-m9.ps1" %*
