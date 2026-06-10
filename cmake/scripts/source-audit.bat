@echo off
setlocal
cd /d "%~dp0\.."
py -3 scripts\source-audit.py %*
if errorlevel 1 exit /b %errorlevel%
