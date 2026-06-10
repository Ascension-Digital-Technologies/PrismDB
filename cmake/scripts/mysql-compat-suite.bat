@echo off
setlocal
set ROOT=%~dp0..
python "%ROOT%\scripts\mysql-compat-suite.py" --root "%ROOT%" %*
pause
