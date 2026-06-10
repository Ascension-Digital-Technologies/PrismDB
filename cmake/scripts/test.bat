@echo off
setlocal
set "ROOT=%~dp0..\.."
if "%PRISMDB_BUILD_DIR%"=="" (set "BUILD=%ROOT%\build") else (set "BUILD=%PRISMDB_BUILD_DIR%")
if "%PRISMDB_CONFIG%"=="" (set "CONFIG=Release") else (set "CONFIG=%PRISMDB_CONFIG%")

cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=%CONFIG% -DPRISMDB_BUILD_TESTS=ON -DPRISMDB_BUILD_BENCHMARKS=ON
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --config %CONFIG% --target prismdb_test_suite prismdb_perf_foundation
if errorlevel 1 exit /b 1
ctest --test-dir "%BUILD%" --output-on-failure -C %CONFIG%
exit /b %ERRORLEVEL%
