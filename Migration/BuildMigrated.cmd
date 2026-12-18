@echo off
rem Migration\BuildMigrated.cmd [configure|build [target]]: the migrated tree (CB_MIGRATED=ON) in build\msvc-migrated.
setlocal
set "R=%~dp0.."
call "%R%\VcVars.cmd" >nul || exit /b 1
if /i "%~1"=="configure" (
  cmake -S "%R%" -B "%R%\build\msvc-migrated" -G "Ninja Multi-Config" -DCB_MIGRATED=ON -DCB_RULECHECK=OFF -DCB_WARNINGS_AS_ERRORS=OFF
  exit /b %errorlevel%
)
if "%CB_JOBS%"=="" set "CB_JOBS=16"
set "T=%~2"
if "%T%"=="" set "T=all"
cmake --build "%R%\build\msvc-migrated" --config Release --target %T% -- -j %CB_JOBS% -k 0
