@echo off
REM Wrapper so the installer can be run by double-clicking.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install.ps1"
