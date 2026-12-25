@echo off
cd /d "%~dp0"
cmake -B build -A Win32 || exit /b 1
cmake --build build --config Release || exit /b 1
echo Built comfyatmos.dll
