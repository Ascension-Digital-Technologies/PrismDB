@echo off
setlocal
set ROOT=%~dp0..
set BUILD=%ROOT%\build
set ROWS=%1
if "%ROWS%"=="" set ROWS=5000
set BATCH=%2
if "%BATCH%"=="" set BATCH=1000
set REPORT_DIR=%3
if "%REPORT_DIR%"=="" set REPORT_DIR=%ROOT%\reports
cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --target prismdb_bench_report
if errorlevel 1 exit /b 1
"%BUILD%\prismdb_bench_report.exe" %ROWS% %BATCH% "%REPORT_DIR%"
echo reports written to %REPORT_DIR%
endlocal
