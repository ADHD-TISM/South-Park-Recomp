@echo off
rem Configure and build with clang-cl (MSVC ABI) and Ninja. Usage: build.bat [targets]
rem tools\bin\clang-cl.exe is a launcher built from tools\clang_cl_launcher.c:
rem   gcc -O2 -municode -o tools\bin\clang-cl.exe tools\clang_cl_launcher.c
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set CC=%~dp0tools\bin\clang-cl.exe
if not exist build\build.ninja cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_C_COMPILER=%CC%" "-DCMAKE_CXX_COMPILER=%CC%" || exit /b 1
if "%~1"=="" (cmake --build build) else (cmake --build build --target %*)
