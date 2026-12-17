@echo off
rem system\Build.cmd [msvc|clang|gcc|all] [Release|Checked]
rem Builds system/ into system\build\<compiler> and runs its tests. Visual Studio's environment (tools\vcvars.cmd)
rem gives CMake, Ninja, MSVC and clang; gcc is the MinGW-w64 g++ on the PATH. RuleCheck runs first in every build.
setlocal
set "CB_COMPILER=%~1"
if "%CB_COMPILER%"=="" set "CB_COMPILER=msvc"
set "CB_CONFIG=%~2"
if "%CB_CONFIG%"=="" set "CB_CONFIG=Release"
if /i "%CB_COMPILER%"=="all" (
  call "%~f0" msvc %CB_CONFIG% || exit /b 1
  call "%~f0" clang %CB_CONFIG% || exit /b 1
  call "%~f0" gcc %CB_CONFIG% || exit /b 1
  exit /b 0
)
set "CB_SYSTEM=%~dp0"
set "CB_SYSTEM=%CB_SYSTEM:~0,-1%"
set "CB_BUILD=%CB_SYSTEM%\build\%CB_COMPILER%"
call "%CB_SYSTEM%\..\tools\vcvars.cmd" || exit /b 1

set "CB_TOOLS="
if /i "%CB_COMPILER%"=="clang" set "CB_TOOLS=-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++"
if /i "%CB_COMPILER%"=="gcc" set "CB_TOOLS=-DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++"
cmake -S "%CB_SYSTEM%" -B "%CB_BUILD%" -G "Ninja Multi-Config" %CB_TOOLS% || exit /b 1
cmake --build "%CB_BUILD%" --config %CB_CONFIG% || exit /b 1
ctest --test-dir "%CB_BUILD%" -C %CB_CONFIG% --output-on-failure || exit /b 1
