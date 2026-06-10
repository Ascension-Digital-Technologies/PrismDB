@echo off
setlocal
set "ROOT=%~dp0..\.."
if "%PRISMDB_BUILD_DIR%"=="" (set "BUILD=%ROOT%\build") else (set "BUILD=%PRISMDB_BUILD_DIR%")
if "%PRISMDB_CONFIG%"=="" (set "CONFIG=Release") else (set "CONFIG=%PRISMDB_CONFIG%")
if "%~1"=="" (set "CONFIG_FILE=%ROOT%\data\config\mysql.toml") else (set "CONFIG_FILE=%~1")

cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=%CONFIG% -DPRISMDB_BUILD_MYSQL=ON
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --config %CONFIG% --target prismdb-mysql
if errorlevel 1 exit /b 1
"%ROOT%\bin\prismdb-mysql.exe" "%CONFIG_FILE%"
exit /b %ERRORLEVEL%
