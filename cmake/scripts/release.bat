@echo off
setlocal
set "ROOT=%~dp0..\.."
set "BUILD=%ROOT%\build-release"
if "%PRISMDB_CONFIG%"=="" (set "CONFIG=Release") else (set "CONFIG=%PRISMDB_CONFIG%")
cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=%CONFIG%
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --config %CONFIG% --target prismdb prismdb-admin prismdb-server prismdb_tests prismdb_bench
if errorlevel 1 exit /b 1
ctest --test-dir "%BUILD%" --output-on-failure -C %CONFIG%
if errorlevel 1 exit /b 1
python "%ROOT%\cmake\scripts\package-release-v131.py"
exit /b %ERRORLEVEL%
