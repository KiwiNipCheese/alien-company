@echo off
REM Co-op off: the game plays as normal single player. Together.bat takes it back. Run with the game closed.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0SetMode.ps1" -Mode Solo
