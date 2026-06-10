@echo off
setlocal
set ROOT=%~dp0..\..
if "%PRISMDB_WEBADMIN_BIN%"=="" (set BIN=%ROOT%\build\prismdb-webadmin.exe) else (set BIN=%PRISMDB_WEBADMIN_BIN%)
set DB_PATH=%~1
if "%DB_PATH%"=="" set DB_PATH=%ROOT%\data\default
set PORT=%~2
if "%PORT%"=="" set PORT=8787
set WEB_ROOT=%~3
if "%WEB_ROOT%"=="" set WEB_ROOT=%ROOT%\data\webadmin
if not exist "%BIN%" (
  echo Missing %BIN%. Run cmake\scripts\build.bat first. Set PRISMDB_WEBADMIN_TOKEN or PRISMDB_WEBADMIN_ALLOW_NO_AUTH=1 before starting.
  exit /b 1
)
"%BIN%" "%DB_PATH%" "%PORT%" "%WEB_ROOT%"
