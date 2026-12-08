@echo off
rem Steam Link Full Colour - install or update the headset part on the Steam Frame (asks for its address).
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Install-Frame.ps1" %*
pause
