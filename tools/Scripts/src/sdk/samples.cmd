@echo off
rem samples.cmd [--update] [--no-build] -- the SDK's step of the gate (gate.cmd): builds cbsdk.dll, installs the SDK (build\sdk: bin,
rem include\cb, lib, lib\cmake\CodeBreaker, share\codebreaker), builds samples\ against that installed SDK, never the source tree
rem (build\samples), runs every case below and compares what it prints with tools\tests\sdk\golden\<case>.txt.
rem
rem     samples.cmd               a case passes when it exits 0 and prints its golden
rem     samples.cmd --update      records the goldens from what the samples print now (review the diff before committing)
rem     samples.cmd --no-build    installs the cbsdk.dll that is built already
rem
rem The samples run as a program of someone else's would: the SDK's bin on PATH, none of CodeBreaker's settings in the environment, a state
rem folder of their own (build\sdk-run\state, made anew each run), TEMP under build\sdk-run.
setlocal
for %%I in ("%~dp0..\..\..\..") do set ROOT=%%~fI
set B=%ROOT%\build
set PREFIX=%B%\sdk
set SB=%B%\samples
set RUN=%B%\sdk-run
set GOLD=%ROOT%\tools\tests\sdk\golden
set FMT=%ROOT%\drivers\Formats\tests\testdata
set UPDATE=0
set BUILD=1
for %%A in (%*) do (
  if /i "%%~A"=="--update" set UPDATE=1
  if /i "%%~A"=="--no-build" set BUILD=0
)
set FAILED=0
set T0=%TIME%
if "%BUILD%"=="1" call "%ROOT%\Build.cmd" msvc Release cbsdk || exit /b 1
call "%ROOT%\VcVars.cmd" || exit /b 1
cmake --install "%B%\msvc" --config Release --component sdk --prefix "%PREFIX%" >nul || exit /b 1
if not exist "%SB%\build.ninja" cmake -S "%ROOT%\samples" -B "%SB%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="%PREFIX%" -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl >nul || exit /b 1
cmake --build "%SB%" || exit /b 1

rem the samples' surroundings: the installed SDK alone
set "PATH=%PREFIX%\bin;%PATH%"
for %%V in (CB_CHECKOUT_ROOT CB_STATE CB_KNOWLEDGE_DB CB_LANGUAGES_DIR CB_DECOMPILER_BIN CB_THIRD_PARTY_BIN CB_CONVERTED) do set %%V=
rem (made anew each run: a verdict kept from an older build was reported beside the new ones)
if exist "%RUN%\state" rmdir /s /q "%RUN%\state"
mkdir "%RUN%\state"
if exist "%RUN%\out" rmdir /s /q "%RUN%\out"
mkdir "%RUN%\out"
if not exist "%RUN%\tmp" mkdir "%RUN%\tmp"
set TEMP=%RUN%\tmp
set TMP=%RUN%\tmp
if "%UPDATE%"=="1" if not exist "%GOLD%" mkdir "%GOLD%"

echo.
echo SDK samples: built against %PREFIX%
call :case HelloBinary-pe HelloBinary\HelloBinary.exe "%FMT%\lz32.dll"
call :case HelloBinary-ne HelloBinary\HelloBinary.exe "%FMT%\lzexpand.dll"
call :case HelloBinary-analyze HelloBinary\HelloBinary.exe "%FMT%\lzexpand.dll" --analyze --memory
call :case HelloDecompile-pe HelloDecompile\HelloDecompile.exe "%FMT%\lz32.dll" LZCopy
call :case HelloDecompile-ne HelloDecompile\HelloDecompile.exe "%FMT%\lzexpand.dll" LZCOPY
call :case HelloDecompile-address HelloDecompile\HelloDecompile.exe "%FMT%\lzexpand.dll" 10:0124
call :case HelloDecompile-module HelloDecompile\HelloDecompile.exe "%FMT%\lz32.dll" --module
call :case DisasmAnyCpu-tour DisasmAnyCpu\DisasmAnyCpu.exe
call :case DisasmAnyCpu-bytes DisasmAnyCpu\DisasmAnyCpu.exe z80 3E12CD3412C9 0x100
call :case DisasmAnyCpu-binary DisasmAnyCpu\DisasmAnyCpu.exe --binary "%FMT%\lz32.dll" 12
call :case Emulate-tour Emulate\Emulate.exe
call :case Emulate-trace Emulate\Emulate.exe --trace
call :case Emulate-bytes Emulate\Emulate.exe z80 3E053D20FD76 0 0x5
call :case WalkL2-function WalkL2\WalkL2.exe "%FMT%\lz32.dll" LZCopy
call :case WalkL2-read WalkL2\WalkL2.exe --read "%ROOT%\subsystems\Language\tests\testdata\csharp_sieve.l2.json"
call :case Translate-list Translate\Translate.exe --list
call :case Translate-python Translate\Translate.exe "%ROOT%\samples\Translate\primes.py" cpp17 "%RUN%\out\primes-cpp17"
rem the win32 judge builds with OpenWatcom, which an installed SDK finds only through CB_OPENWATCOM (the checkout's toolchains folder, or the one settings.json names)
set "CB_OPENWATCOM=%ROOT%\toolchains\openwatcom\rel"
if not exist "%CB_OPENWATCOM%\binnt64" for /f "usebackq delims=" %%W in (`powershell -NoProfile -Command "$s = Join-Path '%ROOT%' 'settings.json'; if (Test-Path $s) { (Get-Content $s -Raw | ConvertFrom-Json).openwatcom }"`) do set "CB_OPENWATCOM=%%W"
rem CI's machine has no period toolchains (as @needs=toolchains in the command cases): there it is skipped; here it must be present
if exist "%CB_OPENWATCOM%\binnt64" (
  call :case JudgeTwoBuilds-module JudgeTwoBuilds\JudgeTwoBuilds.exe "%FMT%\lz32.dll"
  call :case JudgeTwoBuilds-function JudgeTwoBuilds\JudgeTwoBuilds.exe "%FMT%\lz32.dll" LZCopy
) else if /i "%CI%"=="true" (
  echo   JudgeTwoBuilds: skipped, it needs OpenWatcom, which CI's machine does not have
) else (
  echo   JudgeTwoBuilds: FAIL, OpenWatcom is not at %CB_OPENWATCOM%
  set FAILED=1
)
set CB_OPENWATCOM=
rem sample 10 is Python (ctypes) on the installed DLL: run, not built
call :pycase FromPython "%FMT%\lz32.dll"
if %FAILED% EQU 0 (echo SDK samples: PASS ^(started %T0%, ended %TIME%^)) else echo SDK samples: FAIL
if %FAILED% EQU 0 rmdir /s /q "%RUN%\out"
exit /b %FAILED%

rem :pycase NAME ARGS... -- runs samples\NAME\main.py with Python on the installed SDK, and compares its output as :case does
:pycase
set NAME=%1
shift
set ARGS=
:pycase_args
if "%~1"=="" goto pycase_run
set ARGS=%ARGS% %1
shift
goto pycase_args
:pycase_run
rem a case whose input is a file of Microsoft's that this machine does not have (tools\tests\kept_outside.txt) is skipped
for %%A in (%ARGS%) do if not exist "%%~A" if /i "%%~xA"==".dll" (echo   %NAME%: skipped, it needs %%~A, which is kept outside the repository& exit /b 0)
python -I "%ROOT%\samples\%NAME%\main.py" --sdk "%PREFIX%" --state "%RUN%\state"%ARGS% > "%RUN%\out\%NAME%.txt" 2> "%RUN%\out\%NAME%.err"
goto case_check

rem :case NAME EXE ARGS... -- runs build\samples\EXE with ARGS (state in build\sdk-run\state) and compares its stdout with the golden
:case
set NAME=%1
set EXE=%2
shift
shift
set ARGS=
:case_args
if "%~1"=="" goto case_run
set ARGS=%ARGS% %1
shift
goto case_args
:case_run
rem a case whose input is a file of Microsoft's that this machine does not have (tools\tests\kept_outside.txt) is skipped
for %%A in (%ARGS%) do if not exist "%%~A" if /i "%%~xA"==".dll" (echo   %NAME%: skipped, it needs %%~A, which is kept outside the repository& exit /b 0)
"%SB%\%EXE%" --state "%RUN%\state"%ARGS% > "%RUN%\out\%NAME%.txt" 2> "%RUN%\out\%NAME%.err"
:case_check
if errorlevel 1 (
  echo   %NAME%: FAIL, exit code %ERRORLEVEL%
  type "%RUN%\out\%NAME%.err"
  set FAILED=1
  exit /b 0
)
if "%UPDATE%"=="1" (
  copy /y "%RUN%\out\%NAME%.txt" "%GOLD%\%NAME%.txt" >nul
  echo   %NAME%: recorded
  exit /b 0
)
fc /L "%RUN%\out\%NAME%.txt" "%GOLD%\%NAME%.txt" >nul 2>&1
if errorlevel 1 (
  echo   %NAME%: FAIL, its output is not tools\tests\sdk\golden\%NAME%.txt:
  fc /L /N "%RUN%\out\%NAME%.txt" "%GOLD%\%NAME%.txt"
  set FAILED=1
  exit /b 0
)
echo   %NAME%: ok
exit /b 0
