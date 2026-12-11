@echo off
rem Configure and build with clang-cl (MSVC ABI) and Ninja. Usage: build.bat [br] [targets]
rem The first word "br" builds the Brazilian program, in build-br.
rem tools\bin\clang-cl.exe is a launcher built from tools\clang_cl_launcher.c:
rem   gcc -O2 -municode -o tools\bin\clang-cl.exe tools\clang_cl_launcher.c
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set CC=%~dp0tools\bin\clang-cl.exe
set BUILD_DIR=build
set REGION=us
if /i not "%~1"=="br" goto configure
set BUILD_DIR=build-br
set REGION=br
shift
:configure
if not exist %BUILD_DIR%\build.ninja cmake -S . -B %BUILD_DIR% -G Ninja -DSP_REGION=%REGION% -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_C_COMPILER=%CC%" "-DCMAKE_CXX_COMPILER=%CC%" || exit /b 1
if "%~1"=="" (cmake --build %BUILD_DIR%) else (cmake --build %BUILD_DIR% --target %1 %2 %3 %4 %5 %6 %7 %8 %9)
