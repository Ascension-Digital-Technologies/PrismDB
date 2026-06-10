@echo off
set ROOT=%~dp0..\..
python "%ROOT%\cmake\scripts\mysql-strict-compat-score.py" %*
