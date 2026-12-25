@echo off
rem make_usb.cmd [FOLDER] -- CodeBreaker for a USB stick, in FOLDER (default build\usb): copy what is in it to the top of the stick.
rem
rem     CodeBreaker.exe     what a person double-clicks: opens the window (app\Windows\window_starter_main.cpp)
rem     CodeBreaker.com     the starter (shells\CodeBreaker.Start): finds out what computer it is on and runs the build for it; commands go through it
rem     Discovery.exe       for a computer nobody has tried: what it has, what CodeBreaker lacks there (kernel\Discovery)
rem     autorun.inf         the stick's name and icon; Windows XP also offers to start CodeBreaker from it (later ones never do)
rem     CodeBreaker\        the committed source without its tests, whose data the program reads, and the two programs:
rem       win64\              64-bit, Windows 10 and later      (Build.cmd msvc Release codebreaker)
rem       win32\              32-bit, Windows XP and later      (Build.cmd gcc32 Release codebreaker)
rem
rem Build both first and commit: the source is HEAD's.
setlocal
for %%I in ("%~dp0..\..\..") do set ROOT=%%~fI
set OUT=%~f1
if "%~1"=="" set OUT=%ROOT%\build\usb
set WIN64=%ROOT%\build\msvc\Migrated\bin\Release
set WIN32=%ROOT%\build\gcc32\Migrated\bin\Release
set START=%ROOT%\build\gcc32\bin\Release
set TAR=%SystemRoot%\System32\tar.exe
if not exist "%WIN64%\codebreaker.exe" (echo the 64-bit program is not built: run Build.cmd msvc Release codebreaker& exit /b 1)
if not exist "%WIN32%\codebreaker.exe" (echo the 32-bit program is not built: run Build.cmd gcc32 Release codebreaker& exit /b 1)
if not exist "%WIN32%\cb_window_starter.exe" (echo the window starter is not built: run Build.cmd gcc32 Release cb_window_starter& exit /b 1)
if not exist "%START%\CodeBreaker.Start.exe" (echo the starter is not built: run Build.cmd gcc32 Release CodeBreaker.Start.exe& exit /b 1)
if not exist "%START%\Discovery.exe" (echo the probe is not built: run Build.cmd gcc32 Release Discovery.exe& exit /b 1)
if exist "%OUT%" (echo %OUT% is there already: delete it, or name another folder& exit /b 1)
mkdir "%OUT%\CodeBreaker\win64" "%OUT%\CodeBreaker\win32" || exit /b 1

git -C "%ROOT%" archive --format=tar -o "%OUT%\source.tar" HEAD || exit /b 1
"%TAR%" -xf "%OUT%\source.tar" -C "%OUT%\CodeBreaker" || exit /b 1
del /q "%OUT%\source.tar"
for /f "delims=" %%D in ('dir /ad /b /s "%OUT%\CodeBreaker" ^| %SystemRoot%\System32\sort.exe /r') do rd "%%D" 2>nul
if not exist "%OUT%\CodeBreaker\win64" mkdir "%OUT%\CodeBreaker\win64" "%OUT%\CodeBreaker\win32"

set PROGRAM=codebreaker.exe Judge.exe Worker.exe decompiler.exe pcodecheck.exe CodeBreaker.dll Core.dll Platform.dll Formats.Archives.dll Formats.Consoles.dll Formats.Media.dll Formats.Windows.dll Formats.Xbox.dll DotNet.dll
for %%F in (%PROGRAM% unicorn.dll) do copy /y "%WIN64%\%%F" "%OUT%\CodeBreaker\win64\" >nul || exit /b 1
for %%F in (%PROGRAM%) do copy /y "%WIN32%\%%F" "%OUT%\CodeBreaker\win32\" >nul || exit /b 1
copy /y "%ROOT%\thirdparty\Bundled\bin\*.txt" "%OUT%\CodeBreaker\win64\" >nul || exit /b 1
copy /y "%START%\CodeBreaker.Start.exe" "%OUT%\CodeBreaker.com" >nul || exit /b 1
copy /y "%START%\Discovery.exe" "%OUT%\" >nul || exit /b 1
copy /y "%WIN32%\cb_window_starter.exe" "%OUT%\CodeBreaker.exe" >nul || exit /b 1
copy /y "%START%\Platform.dll" "%OUT%\" >nul || exit /b 1
(
  echo [autorun]
  echo label=CodeBreaker
  echo icon=CodeBreaker\win32\codebreaker.exe
  echo open=CodeBreaker.exe
  echo action=Start CodeBreaker
)>"%OUT%\autorun.inf"
"%OUT%\CodeBreaker.com" --this-computer || (echo the starter does not run& exit /b 1)
rem what an update needs to know of this version: its files and their SHA-256
"%WIN64%\codebreaker.exe" update --write-list "%OUT%" || exit /b 1
echo made %OUT%: copy what is in it to the top of the stick
