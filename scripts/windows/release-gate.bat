@echo off
setlocal
set "ROOT=%~dp0..\.."
python "%ROOT%\cmake\scripts\release-gate-v131.py"
exit /b %ERRORLEVEL%
