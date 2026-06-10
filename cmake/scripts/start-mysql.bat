@echo off
set ROOT=%~dp0..\..
set BIN=%ROOT%\build\prismdb-mysql.exe
if not exist "%BIN%" (
  echo prismdb-mysql not built. Run: cmake --build build --target prismdb-mysql
  exit /b 1
)
if "%PRISMDB_MYSQL_HOST%"=="" set PRISMDB_MYSQL_HOST=127.0.0.1
if "%PRISMDB_MYSQL_PORT%"=="" set PRISMDB_MYSQL_PORT=3307
if "%PRISMDB_DATA%"=="" set PRISMDB_DATA=data/default
"%BIN%" --host "%PRISMDB_MYSQL_HOST%" --port "%PRISMDB_MYSQL_PORT%" --data "%PRISMDB_DATA%"
