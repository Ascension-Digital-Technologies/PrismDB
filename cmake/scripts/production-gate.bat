@echo off
setlocal
cd /d "%~dp0\..\.."
python cmake\scripts\production-gate.py %*
