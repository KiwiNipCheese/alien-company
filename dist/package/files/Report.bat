@echo off
REM Puts one zip with the logs on the desktop, without Steam ids and names. Nothing is sent. "Report.bat --saves" adds the newest saves.
start "" /wait "%~dp0..\Alien Company.exe" --report %1
