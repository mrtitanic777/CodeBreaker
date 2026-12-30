@echo off
rem xbox360_dll.cmd OUT -- the Xbox 360 runtime ready-made, for a download: OUT\<march>\Xbox360.dll, Xbox360.lib and imports.txt, for
rem haswell (what x360.cmake builds games for) and x86-64-v2 (older processors). A converted game links them instead of compiling the
rem runtime. Built in build\x360-dll\<march>; a second run compiles only what changed. Needs Visual Studio's C++ Clang tools.
setlocal
if "%~1"=="" (echo usage: xbox360_dll.cmd OUT& exit /b 2)
for %%I in ("%~dp0..\..\..") do set ROOT=%%~fI
call "%ROOT%\VcVars.cmd" || exit /b 1
set LLVM=%VCINSTALLDIR%Tools\Llvm\x64\bin
if not exist "%LLVM%\clang-cl.exe" (echo clang-cl was not found: add "C++ Clang tools for Windows" in the Visual Studio Installer& exit /b 1)
if "%CB_BUILD_JOBS%"=="" set CB_BUILD_JOBS=8
for %%M in (haswell x86-64-v2) do call :one %%M "%~1" || exit /b 1
exit /b 0

:one
set DIR=%ROOT%\build\x360-dll\%1
if not exist "%DIR%\CMakeCache.txt" cmake -S "%ROOT%\subsystems\Xbox360\src\xbox360\runtime\runtime_lib" -B "%DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DX360_MARCH=%1 "-DX360_CODEBREAKER=%ROOT:\=/%" "-DCMAKE_CXX_COMPILER=%LLVM:\=/%/clang-cl.exe" "-DCMAKE_C_COMPILER=%LLVM:\=/%/clang-cl.exe" >nul || (echo the Xbox 360 runtime's build could not be set up& exit /b 1)
cmake --build "%DIR%" --target x360_runtime -j %CB_BUILD_JOBS% || (echo the Xbox 360 runtime was not built& exit /b 1)
if not exist "%~2\%1" mkdir "%~2\%1"
for %%F in (Xbox360.dll Xbox360.lib imports.txt) do copy /y "%DIR%\%%F" "%~2\%1\" >nul || exit /b 1
exit /b 0
