@echo off
rem package_release.cmd VERSION -- the release package, build\release\CodeBreaker-VERSION-win64.zip:
rem
rem     the committed source without its tests (git archive honours .gitattributes' export-ignore: every tests\
rem     folder), plus what runs it:
rem       CodeBreaker.exe    opens the window (app\Windows\window_starter_main.cpp)
rem       bin\               codebreaker.exe, the DLLs it loads and the programs it starts (Judge.exe, decompiler.exe, pcodecheck.exe)
rem
rem Build first (Build.cmd msvc Release codebreaker cb_lane_worker cb_observe_worker) and commit: the package is made from HEAD and the built program.
setlocal
if "%~1"=="" (echo usage: package_release.cmd VERSION& exit /b 2)
set V=%~1
set HERE=%~dp0
for %%I in ("%HERE%..\..\..") do set ROOT=%%~fI
set NAME=CodeBreaker-%V%-win64
set REL=%ROOT%\build\release
set OUT=%REL%\%NAME%
set EXE=%ROOT%\build\msvc\Migrated\bin\Release
rem Windows' own tar and sort: others on PATH (Git's) take the C: of a path for a remote host, and /r for a file
set TAR=%SystemRoot%\System32\tar.exe
if not exist "%EXE%\codebreaker.exe" (echo the program is not built: run Build.cmd msvc Release codebreaker cb_lane_worker cb_observe_worker& exit /b 1)
if exist "%OUT%" rmdir /s /q "%OUT%"
if exist "%REL%\%NAME%.zip" del /q "%REL%\%NAME%.zip"
mkdir "%REL%" 2>nul

git -C "%ROOT%" archive --format=tar --prefix=%NAME%/ -o "%REL%\%NAME%.tar" HEAD || exit /b 1
"%TAR%" -xf "%REL%\%NAME%.tar" -C "%REL%" || exit /b 1
del /q "%REL%\%NAME%.tar"

mkdir "%OUT%\bin"
for %%F in (codebreaker.exe Judge.exe Worker.exe cb_lane_worker.exe cb_observe_worker.exe decompiler.exe pcodecheck.exe unicorn.dll CodeBreaker.dll Core.dll Platform.dll Formats.Archives.dll Formats.Consoles.dll Formats.Media.dll Formats.Windows.dll Formats.Xbox.dll DotNet.dll) do copy /y "%EXE%\%%F" "%OUT%\bin\" >nul || exit /b 1
rem decompiler.exe is made again, optimized by a profile of itself at work (about two minutes; its output is checked against the built one's)
call "%HERE%speed\profiled_decompiler.cmd" || exit /b 1
copy /y "%ROOT%\build\profiled\decompiler.exe" "%OUT%\bin\" >nul || exit /b 1
rem what a person double-clicks: it opens the window and no console
copy /y "%EXE%\cb_window_starter.exe" "%OUT%\CodeBreaker.exe" >nul || exit /b 1
rem the DLLs' licence texts go beside them (Unicorn's GPL-2.0, Capstone's BSD and LLVM texts), and NOTICE
copy /y "%ROOT%\thirdparty\Bundled\bin\*.txt" "%OUT%\bin\" >nul || exit /b 1
copy /y "%ROOT%\NOTICE" "%OUT%\bin\NOTICE.txt" >nul || exit /b 1
if not exist "%OUT%\CMakeLists.txt" (echo the package has no source& exit /b 1)
rem the archived source must configure without the tests it leaves out: configure only, in build\package-check, removed afterwards
set CHK=%ROOT%\build\package-check
if exist "%CHK%" rmdir /s /q "%CHK%"
call "%ROOT%\VcVars.cmd" || exit /b 1
cmake -S "%OUT%" -B "%CHK%" -G "Ninja Multi-Config" -DCB_MIGRATED=ON >"%REL%\configure-check.log" 2>&1
if errorlevel 1 (type "%REL%\configure-check.log"& rmdir /s /q "%CHK%" 2>nul& echo the package's source does not configure& exit /b 1)
rmdir /s /q "%CHK%"
del /q "%REL%\configure-check.log"

rem the folders the archive left empty (testdata\ and tests\ whose files were all left out)
for /f "delims=" %%D in ('dir /ad /b /s "%OUT%" ^| %SystemRoot%\System32\sort.exe /r') do rd "%%D" 2>nul
if not exist "%OUT%\keys\README.txt" (echo the package has no keys folder& exit /b 1)
"%OUT%\bin\codebreaker.exe" help >nul 2>&1 || (echo the packaged program does not start& exit /b 1)
rem the start-up check made the program's work folder and its knowledge base; neither is part of the package
if exist "%OUT%\work" rmdir /s /q "%OUT%\work"
if exist "%OUT%\build" rmdir /s /q "%OUT%\build"
rem no private key may be in the package, and the keys folder holds only its README
dir /a-d /b /s "%OUT%\*.key" >nul 2>&1 && (echo a .key file must not be in the package& exit /b 1)
for /f "delims=" %%F in ('dir /a /b "%OUT%\keys"') do if /i not "%%F"=="README.txt" (echo keys\%%F must not be in the package& exit /b 1)
rem what an update needs to know of this version: its files and their SHA-256 (the built program writes it, so that the packaged one leaves nothing behind)
"%EXE%\codebreaker.exe" update --write-list "%OUT%" || exit /b 1
"%TAR%" -a -cf "%REL%\%NAME%.zip" -C "%REL%" %NAME% || exit /b 1
echo packaged %REL%\%NAME%.zip
