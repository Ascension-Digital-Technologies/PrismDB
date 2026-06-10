@echo off
python "%~dp0source-size-gate.py" %*
if errorlevel 1 exit /b 1
