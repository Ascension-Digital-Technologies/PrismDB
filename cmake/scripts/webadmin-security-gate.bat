@echo off
set ROOT=%~dp0..\..
python "%ROOT%\cmake\scripts\webadmin-security-gate.py" %*
