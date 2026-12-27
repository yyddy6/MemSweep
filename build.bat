@echo off
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul || (echo g++ not found. Install MinGW-w64 and add its bin folder to PATH. & exit /b 1)
if not exist build mkdir build
set FLAGS=-std=c++17 -O2 -Wall -Wextra -municode -static -s -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00
windres -I res res\app.rc -O coff -o build\app.res || exit /b 1
g++ %FLAGS% -mwindows src\main.cpp src\cleaner.cpp build\app.res -o build\MemSweep.exe -lcomctl32 -lgdiplus -ldwmapi -lgdi32 -ladvapi32 || exit /b 1
g++ %FLAGS% src\cli.cpp src\cleaner.cpp -o build\memsweep-cli.exe -ladvapi32 || exit /b 1
echo Build OK: build\MemSweep.exe  build\memsweep-cli.exe
