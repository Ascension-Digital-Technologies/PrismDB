@echo off
set ROOT=%~dp0..\..
python "%ROOT%\cmake\scripts\mysql-external-client-matrix.py" %*
