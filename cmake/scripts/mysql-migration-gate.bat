@echo off
set ROOT=%~dp0..\..
python "%ROOT%\cmake\scripts\mysql-migration-gate.py" %*
