@echo off
rem One line: the uninstaller deletes this file, and cmd reads the next line from it. The cd frees the folder for deletion.
cd /d "%TEMP%" & powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Uninstall.ps1" %* & pause & exit /b
