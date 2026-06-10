@echo off
set ROOT=%~dp0..\..
python "%ROOT%\cmake\scripts\mysql-engine-bridge-gate.py" %*
