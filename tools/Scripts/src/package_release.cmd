@echo off
rem package_release.cmd VERSION -- the Windows download, build\release\CodeBreaker-VERSION.zip. One package for every computer from
rem Windows XP on, no source code. Copied to a USB stick it runs from there too:
rem
rem     CodeBreaker.exe     what a person double-clicks: opens the window (app\Windows\window_starter_main.cpp)
rem     CodeBreaker.com     the starter (shells\CodeBreaker.Start): finds out what computer it is on and runs the build for it; commands go through it
rem     Discovery.exe       for a computer nobody has tried: what it has, what CodeBreaker lacks there (kernel\Discovery)
rem     autorun.inf         a stick's name and icon; Windows XP also offers to start CodeBreaker from it (later ones never do)
rem     CodeBreaker\        the licenses, a settings example and the folder for a console's own keys (package\licenses.txt, loose.txt, from HEAD),
rem                         and the two programs. The files they read (package\files.txt, from HEAD) are built into the Core.dll of each:
rem       win64\              64-bit, Windows 10 and later      (Build.cmd msvc Release codebreaker cb_lane_worker cb_observe_worker)
rem       win32\              32-bit, Windows XP and later      (Build.cmd gcc32 Release codebreaker CodeBreaker.Start.exe cb_window_starter Discovery.exe)
rem
rem Build both first and commit.
setlocal
if "%~1"=="" (echo usage: package_release.cmd VERSION& exit /b 2)
set HERE=%~dp0
for %%I in ("%HERE%..\..\..") do set ROOT=%%~fI
set NAME=CodeBreaker-%~1
set REL=%ROOT%\build\release
set OUT=%REL%\%NAME%
set IN=%OUT%\CodeBreaker
set WIN64=%ROOT%\build\msvc\Migrated\bin\Release
set WIN32=%ROOT%\build\gcc32\Migrated\bin\Release
set START=%ROOT%\build\gcc32\bin\Release
rem Windows' own tar and sort: others on PATH (Git's) take the C: of a path for a remote host, and /r for a file
set TAR=%SystemRoot%\System32\tar.exe
if not exist "%WIN64%\codebreaker.exe" (echo the 64-bit program is not built: run Build.cmd msvc Release codebreaker cb_lane_worker cb_observe_worker& exit /b 1)
if not exist "%WIN32%\codebreaker.exe" (echo the 32-bit program is not built: run Build.cmd gcc32 Release codebreaker& exit /b 1)
if not exist "%WIN32%\cb_window_starter.exe" (echo the window starter is not built: run Build.cmd gcc32 Release cb_window_starter& exit /b 1)
if not exist "%START%\CodeBreaker.Start.exe" (echo the starter is not built: run Build.cmd gcc32 Release CodeBreaker.Start.exe& exit /b 1)
if not exist "%START%\Discovery.exe" (echo the probe is not built: run Build.cmd gcc32 Release Discovery.exe& exit /b 1)
if exist "%OUT%" rmdir /s /q "%OUT%"
if exist "%OUT%.zip" del /q "%OUT%.zip"
mkdir "%IN%" || exit /b 1

set STAGE=%REL%\%NAME%-files
if exist "%STAGE%" rmdir /s /q "%STAGE%"
call :take files "%STAGE%\files" || exit /b 1
rem the Xbox 360 runtime goes in as a DLL that converted games are linked with, not as source
call "%HERE%xbox360_dll.cmd" "%STAGE%\files\subsystems\Xbox360\src\xbox360\runtime\prebuilt" || exit /b 1
call :take licenses "%STAGE%\licenses" || exit /b 1
call :take loose "%IN%" || exit /b 1
if exist "%STAGE%\files\CMakeLists.txt" (echo the package holds the source& exit /b 1)
"%WIN64%\codebreaker.exe" update --write-licenses "%STAGE%\licenses" "%IN%\LICENSES.txt" || exit /b 1
rem no private key may be in it either
dir /a-d /b /s "%STAGE%\*.key" >nul 2>&1 && (echo a .key file must not be in the package& exit /b 1)

mkdir "%IN%\win64" "%IN%\win32" || exit /b 1
set PROGRAM=codebreaker.exe Judge.exe Worker.exe decompiler.exe pcodecheck.exe CodeBreaker.dll Core.dll Platform.dll Formats.Archives.dll Formats.Consoles.dll Formats.Media.dll Formats.Windows.dll Formats.Xbox.dll DotNet.dll
for %%F in (%PROGRAM% cb_lane_worker.exe cb_observe_worker.exe unicorn.dll) do copy /y "%WIN64%\%%F" "%IN%\win64\" >nul || exit /b 1
for %%F in (%PROGRAM%) do copy /y "%WIN32%\%%F" "%IN%\win32\" >nul || exit /b 1
for %%W in (win64 win32) do "%WIN64%\codebreaker.exe" update --write-data "%STAGE%\files" "%IN%\%%W\Core.dll" || exit /b 1
rmdir /s /q "%STAGE%"
rem the 64-bit decompiler.exe is made again, optimized by a profile of itself at work (about two minutes; its output is checked against the built one's)
call "%HERE%speed\profiled_decompiler.cmd" || exit /b 1
copy /y "%ROOT%\build\profiled\decompiler.exe" "%IN%\win64\" >nul || exit /b 1
rem the DLLs' licence texts go beside them (Unicorn's GPL-2.0, Capstone's BSD and LLVM texts)
copy /y "%ROOT%\thirdparty\Bundled\bin\*.txt" "%IN%\win64\" >nul || exit /b 1
copy /y "%START%\CodeBreaker.Start.exe" "%OUT%\CodeBreaker.com" >nul || exit /b 1
copy /y "%START%\Discovery.exe" "%OUT%\" >nul || exit /b 1
copy /y "%WIN32%\cb_window_starter.exe" "%OUT%\CodeBreaker.exe" >nul || exit /b 1
copy /y "%START%\Platform.dll" "%OUT%\" >nul || exit /b 1
copy /y "%HERE%package\README.txt" "%OUT%\" >nul || exit /b 1
(
  echo [autorun]
  echo label=CodeBreaker
  echo icon=CodeBreaker\win32\codebreaker.exe
  echo open=CodeBreaker.exe
  echo action=Start CodeBreaker
)>"%OUT%\autorun.inf"

rem both programs start and are this version; what that makes (work, build) is no part of the package
"%OUT%\CodeBreaker.com" version | %SystemRoot%\System32\find.exe "%~1" >nul || (echo the starter does not run version %~1& exit /b 1)
"%IN%\win64\codebreaker.exe" version | %SystemRoot%\System32\find.exe "%~1" >nul || (echo the 64-bit program is not version %~1& exit /b 1)
"%IN%\win32\codebreaker.exe" version | %SystemRoot%\System32\find.exe "%~1" >nul || (echo the 32-bit program is not version %~1& exit /b 1)
if exist "%IN%\work" rmdir /s /q "%IN%\work"
if exist "%IN%\build" rmdir /s /q "%IN%\build"
rem no private key may be in the package, and the keys folder holds only its README
dir /a-d /b /s "%OUT%\*.key" >nul 2>&1 && (echo a .key file must not be in the package& exit /b 1)
for /f "delims=" %%F in ('dir /a /b "%IN%\keys"') do if /i not "%%F"=="README.txt" (echo keys\%%F must not be in the package& exit /b 1)
rem what an update needs to know of this version: its files and their SHA-256 (the built program writes it, so that the packaged one leaves nothing behind)
"%WIN64%\codebreaker.exe" update --write-list "%OUT%" || exit /b 1
rem the files at the top of the ZIP, no folder around them: the updater looks for them there
pushd "%OUT%" || exit /b 1
"%TAR%" -a -cf "%OUT%.zip" * || exit /b 1
popd
echo packaged %OUT%.zip
exit /b 0

rem :take LIST FOLDER -- the files package\LIST.txt names, as the commit has them
:take
set FILES=
for /f "usebackq delims=" %%L in ("%HERE%package\%1.txt") do call set FILES=%%FILES%% %%L
if not exist "%~2" mkdir "%~2"
git -C "%ROOT%" archive --format=tar -o "%REL%\%NAME%.tar" HEAD -- %FILES% || exit /b 1
"%TAR%" -xf "%REL%\%NAME%.tar" -C "%~2" || exit /b 1
del /q "%REL%\%NAME%.tar"
exit /b 0
