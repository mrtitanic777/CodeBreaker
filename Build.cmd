@echo off
rem Build.cmd [msvc|clang|gcc|gcc32|all] [Release|Checked] [target ...]
rem Builds CodeBreaker -- all of it, the migrated components too -- into build\<compiler> and runs its tests (with
rem targets, up to seven: builds only those, and runs no tests). CB_JOBS sets how many compile at once (default 16). cb_tests, the
rem migrated components' tests, is run apart: python tools\Scripts\src\Measure.py test --shards 16. Visual Studio's environment (VcVars.cmd)
rem gives CMake, Ninja, MSVC and clang; gcc is the MinGW-w64 g++ on the PATH;
rem gcc32 the 32-bit one of MSYS2 (CB_MINGW32, default C:\msys64\mingw32), whose program runs on Windows XP and later. RuleCheck runs first in every build.
setlocal
set "CB_COMPILER=%~1"
if "%CB_COMPILER%"=="" set "CB_COMPILER=msvc"
set "CB_CONFIG=%~2"
if "%CB_CONFIG%"=="" set "CB_CONFIG=Release"
set "CB_TARGET=%~3 %~4 %~5 %~6 %~7 %~8 %~9"
if "%~3"=="" set "CB_TARGET="
if "%CB_JOBS%"=="" set "CB_JOBS=16"
if /i "%CB_COMPILER%"=="all" (
  call "%~f0" msvc %CB_CONFIG% || goto failed
  call "%~f0" clang %CB_CONFIG% || goto failed
  call "%~f0" gcc %CB_CONFIG% || goto failed
  exit /b 0
)
set "CB_SYSTEM=%~dp0"
set "CB_SYSTEM=%CB_SYSTEM:~0,-1%"
set "CB_BUILD=%CB_SYSTEM%\build\%CB_COMPILER%"
call "%CB_SYSTEM%\VcVars.cmd" || goto failed

set "CB_TOOLS="
if /i "%CB_COMPILER%"=="clang" set "CB_TOOLS=-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++"
if "%CB_MINGW32%"=="" set "CB_MINGW32=C:\msys64\mingw32"
if /i "%CB_COMPILER%"=="gcc32" set "PATH=%CB_MINGW32%\bin;%PATH%"
if /i "%CB_COMPILER%"=="gcc32" set "CB_TOOLS=-DCMAKE_C_COMPILER=%CB_MINGW32:\=/%/bin/gcc.exe -DCMAKE_CXX_COMPILER=%CB_MINGW32:\=/%/bin/g++.exe"
if /i "%CB_COMPILER%"=="gcc" set "CB_TOOLS=-DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++"
rem (once made, the build configures itself again when it must, behind the folder's lock: cmake\build_lock.cmake)
if not exist "%CB_BUILD%\build.ninja" cmake -S "%CB_SYSTEM%" -B "%CB_BUILD%" -G "Ninja Multi-Config" -DCB_MIGRATED=ON %CB_TOOLS% || goto failed
if not "%CB_TARGET%"=="" (
  cmake --build "%CB_BUILD%" --config %CB_CONFIG% --target %CB_TARGET% -- -j %CB_JOBS% -k 0 || goto failed
  exit /b 0
)
cmake --build "%CB_BUILD%" --config %CB_CONFIG% -- -j %CB_JOBS% -k 0 || goto failed
rem (cb_tests runs apart, in shards: tools\Scripts\src\Measure.py; pyfront_grammar is built on request)
ctest --test-dir "%CB_BUILD%" -C %CB_CONFIG% --output-on-failure -E "^(cb_tests|pyfront_grammar)$" || goto failed
exit /b 0

:failed
rem (reached by goto: an "exit /b 1" behind || inside a ( ) block comes back to whoever ran this as 0, a build that worked)
exit /b 1
