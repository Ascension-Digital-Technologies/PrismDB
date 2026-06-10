@echo off
setlocal
set "ROOT=%~dp0..\.."
if "%PRISMDB_BUILD_DIR%"=="" (set "BUILD=%ROOT%\build") else (set "BUILD=%PRISMDB_BUILD_DIR%")
if "%PRISMDB_CONFIG%"=="" (set "CONFIG=Release") else (set "CONFIG=%PRISMDB_CONFIG%")
if "%~1"=="" (set "ROWS=10000") else (set "ROWS=%~1")

cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=%CONFIG% -DPRISMDB_BUILD_BENCHMARKS=ON
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --config %CONFIG% --target prismdb_benchmark_suite
if errorlevel 1 exit /b 1
"%ROOT%\bin\prismdb_bench.exe" %ROWS%
if errorlevel 1 exit /b 1
"%ROOT%\bin\prismdb_perf_foundation.exe"
exit /b %ERRORLEVEL%
