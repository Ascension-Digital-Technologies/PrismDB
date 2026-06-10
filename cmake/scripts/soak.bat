@echo off
setlocal
set "ROOT=%~dp0.."
set "BUILD=%ROOT%\build"
set "DATA=%1"
if "%DATA%"=="" set "DATA=%ROOT%\data\soak"
set ITER=%2
if "%ITER%"=="" set ITER=100
set ROWS=%3
if "%ROWS%"=="" set ROWS=8
set MODE=%4
if "%MODE%"=="" set MODE=short
cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_SUPPRESS_REGENERATION=ON
if errorlevel 1 goto fail
cmake --build "%BUILD%" --target prismdb_soak
if errorlevel 1 goto fail
"%BUILD%\prismdb_soak.exe" --root "%DATA%" --iterations %ITER% --rows %ROWS% --mode %MODE%
if errorlevel 1 goto fail
pause
exit /b 0
:fail
echo Soak run failed.
pause
exit /b 1
