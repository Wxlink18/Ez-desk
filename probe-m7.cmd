@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\probe-m7.ps1" %*
