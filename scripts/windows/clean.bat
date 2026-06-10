@echo off
setlocal
set "ROOT=%~dp0..\.."
if exist "%ROOT%\build" rmdir /s /q "%ROOT%\build"
for /d %%D in ("%ROOT%\build-*") do rmdir /s /q "%%~fD"
del /q "%ROOT%\bin\*" 2>nul
if exist "%ROOT%\dist" rmdir /s /q "%ROOT%\dist"
if exist "%ROOT%\releases" rmdir /s /q "%ROOT%\releases"
if not exist "%ROOT%\bin" mkdir "%ROOT%\bin"
if not exist "%ROOT%\reports" mkdir "%ROOT%\reports"
if not exist "%ROOT%\data\reports" mkdir "%ROOT%\data\reports"
type nul > "%ROOT%\bin\.gitkeep"
type nul > "%ROOT%\reports\.gitkeep"
type nul > "%ROOT%\data\reports\.gitkeep"
echo PrismDB build artifacts cleaned.
exit /b 0
