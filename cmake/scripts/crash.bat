@echo off
setlocal
set ROOT=%~dp0..
cmake -S "%ROOT%" -B "%ROOT%\build" -DCMAKE_BUILD_TYPE=Release || exit /b 1
cmake --build "%ROOT%\build" --target prismdb_crash || exit /b 1
"%ROOT%\build\prismdb_crash.exe" || exit /b 1
pause
