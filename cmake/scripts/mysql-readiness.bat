@echo off
setlocal
cd /d "%~dp0\.."
python scripts\mysql-readiness.py
pause
