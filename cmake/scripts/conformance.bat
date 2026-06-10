@echo off
setlocal
set ROOT=%~dp0..
set BUILD=%ROOT%\build
cmake -S "%ROOT%" -B "%BUILD%" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 exit /b 1
cmake --build "%BUILD%" --target prismdb_conformance
if errorlevel 1 exit /b 1
ctest --test-dir "%BUILD%" -R prismdb_conformance --output-on-failure
endlocal
