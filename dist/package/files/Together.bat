@echo off
REM Co-op on (it is after installing; this takes back Solo.bat). Run with the game closed.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0SetMode.ps1" -Mode Together
