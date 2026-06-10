@echo off
setlocal
set "ROOT=%~dp0..\.."
if "%PRISMDB_BUILD_DIR%"=="" (set "BUILD=%ROOT%\build") else (set "BUILD=%PRISMDB_BUILD_DIR%")
if "%PRISMDB_CONFIG%"=="" (set "CONFIG=Release") else (set "CONFIG=%PRISMDB_CONFIG%")

cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=%CONFIG%
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --config %CONFIG% --target prismdb-server
if errorlevel 1 exit /b 1
"%ROOT%\bin\prismdb-server.exe" %*
exit /b %ERRORLEVEL%
