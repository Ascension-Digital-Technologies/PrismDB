@echo off
setlocal
set "ROOT=%~dp0..\.."
python "%ROOT%\cmake\scripts\package-release-v131.py"
exit /b %ERRORLEVEL%
