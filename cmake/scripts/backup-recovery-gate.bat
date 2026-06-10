@echo off
set ROOT=%~dp0..\..
python "%ROOT%\cmake\scripts\backup-recovery-gate.py" %*
