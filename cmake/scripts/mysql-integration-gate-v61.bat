@echo off
setlocal
cd /d "%~dp0\..\.."
python cmake\scripts\mysql-integration-gate-v61.py %*
