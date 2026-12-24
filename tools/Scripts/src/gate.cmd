@echo off
rem gate.cmd [--full] [--no-build] [--exe PATH] [--no-unit] [--no-app] [--no-sdk] [--update] [--filter TEXT] -- THE gate: cb_tests, every
rem command case of cb_exe_gate against the real codebreaker.exe, the window's screenshot step (the window rendered in every state, the open
rem Language list and a translating run among them, in both themes, each a non-empty PNG of the size asked), and the SDK's step
rem (sdk\samples.cmd: cbsdk.dll installed, the samples built against the installed SDK and run against their goldens).
rem
rem     gate.cmd                 build (build\msvc, incremental), then in ONE parallel run (8 jobs) what the change can affect since the last
rem                              passing gate (cb_exe_gate --changed: shells\CodeBreaker.App\include\app\gate_changed.hpp): the cb_tests
rem                              areas and the command cases that depend on the changed files; then the screenshots and the samples
rem     gate.cmd --full          everything: cb_tests in shards and every command case (a milestone, or when in doubt)
rem   A run passes when its only failures are tools\tests\exe_gate\known_failures.txt; a passing run is the next one's base.
rem     gate.cmd --no-build      skip the build (the programs are current)
rem     gate.cmd --exe PATH      test this codebreaker.exe (default CB_EXE, else the one built here, build\msvc\Migrated\bin\Release)
rem     gate.cmd --no-unit       only the command cases, the screenshots and the samples
rem     gate.cmd --no-app        skip the screenshot step (--update, --filter likewise skip it)
rem     gate.cmd --no-sdk        skip the SDK's step (--update, --filter likewise skip it)
rem     gate.cmd --filter lz32   only the cases whose name contains this (no unit tests)
rem     gate.cmd --update ...    record goldens of the selected cases from the program's current output (review the diff before committing)
rem
rem Exit code 0 = pass. CB_JOBS limits the build (Build.cmd; default 16); CB_GATE_JOBS the run (default 8).
setlocal
set HERE=%~dp0
for %%I in ("%HERE%..\..\..") do set ROOT=%%~fI
set B=%ROOT%\build\msvc\Migrated\bin\Release
set BUILD=1
set UNIT=1
set APP=1
set SDK=1
set EXE=
set PASS=
set APP_RC=0
set CHANGED=--changed
:args
if "%1"=="" goto run
if "%1"=="--full" (set CHANGED=& shift& goto args)
if "%1"=="--no-build" (set BUILD=0& shift& goto args)
if "%1"=="--no-unit" (set UNIT=0& shift& goto args)
if "%1"=="--no-app" (set APP=0& shift& goto args)
if "%1"=="--no-sdk" (set SDK=0& shift& goto args)
if "%1"=="--exe" (set EXE=%2& shift& shift& goto args)
if "%1"=="--update" (set UNIT=0& set APP=0& set SDK=0& set PASS=%PASS% --update& shift& goto args)
if "%1"=="--filter" (set UNIT=0& set APP=0& set SDK=0& set PASS=%PASS% --filter %2& shift& shift& goto args)
set PASS=%PASS% %1
shift
goto args
:run
rem the program under test: --exe, else CB_EXE (the one setting every tool honors), else the one built here
if "%EXE%"=="" if defined CB_EXE set EXE=%CB_EXE%
if "%EXE%"=="" set EXE=%B%\codebreaker.exe
call "%HERE%disk_guard.cmd" || exit /b 1
rem the run's pool: 8 unless CB_GATE_JOBS or --jobs set it
set GJOBS=%CB_GATE_JOBS%
set TARGETS=codebreaker cb_exe_gate
if "%UNIT%"=="1" set TARGETS=codebreaker cb_tests cb_exe_gate
if "%BUILD%"=="1" call "%ROOT%\Build.cmd" msvc Release %TARGETS% || exit /b 1
rem the run uses its own copies: another session's build may replace the programs while it goes on (they find the checkout from build\gate)
set RUN=%ROOT%\build\gate
robocopy "%B%" "%RUN%" *.exe *.dll /XF *.old-*.exe /PURGE /NJH /NJS /NFL /NDL /NP /R:5 /W:2 >nul
if errorlevel 8 (echo gate: the programs could not be copied to %RUN%& exit /b 1)
if /i "%EXE%"=="%B%\codebreaker.exe" set EXE=%RUN%\codebreaker.exe
set B=%RUN%
set CMD="%B%\cb_exe_gate.exe" --repo "%ROOT%"
if defined GJOBS set CMD=%CMD% --jobs %GJOBS%
if not "%EXE%"=="" set CMD=%CMD% --exe "%EXE%"
if "%UNIT%"=="1" set CMD=%CMD% --unit "%B%\cb_tests.exe" %CHANGED%
%CMD% %PASS%
set GATE_RC=%ERRORLEVEL%
if "%APP%"=="1" call :app
if %APP_RC% NEQ 0 set GATE_RC=%APP_RC%
set SDKARGS=
if "%BUILD%"=="0" set SDKARGS=--no-build
if "%SDK%"=="1" call "%HERE%sdk\samples.cmd" %SDKARGS%
if "%SDK%"=="1" if errorlevel 1 set GATE_RC=1
if exist "%RUN%" rmdir /s /q "%RUN%"
exit /b %GATE_RC%

rem The window (codebreaker.exe app) rendered to a PNG in each state and theme: the file must exist, be a PNG, not be empty, and be the size asked.
:app
set APP_RC=0
set SHOTS=%ROOT%\work\gate-shots
if exist "%SHOTS%" rmdir /s /q "%SHOTS%"
mkdir "%SHOTS%"
set T0=%TIME%
echo.
echo Window screenshots: codebreaker.exe app --screenshot, 17 states x 2 themes
for %%S in (idle working done unsupported language translating tools settings advanced recent batch preview dragout functions check compare palette) do for %%T in (light dark) do call :shot %%S %%T
if %APP_RC% EQU 0 (echo Window screenshots: PASS ^(started %T0%, ended %TIME%^)) else echo Window screenshots: FAIL
if %APP_RC% EQU 0 rmdir /s /q "%SHOTS%"
exit /b %APP_RC%

:shot
"%EXE%" app --screenshot "%SHOTS%\%1-%2.png" --state %1 --theme %2 --size 1180x700 >nul || (echo   %1 %2: the program failed& set APP_RC=1& exit /b 1)
powershell -NoProfile -ExecutionPolicy Bypass -File "%HERE%check_png.ps1" "%SHOTS%\%1-%2.png" 1180 700 || set APP_RC=1
exit /b 0
