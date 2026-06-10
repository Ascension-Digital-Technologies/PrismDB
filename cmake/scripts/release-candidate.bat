@echo off
setlocal
cd /d "%~dp0\.."
python scripts\release-candidate.py
if errorlevel 1 exit /b 1
