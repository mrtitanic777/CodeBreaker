@echo off
rem package_program.cmd VERSION -- CodeBreaker as one file, as people download it, in build\release:
rem
rem     CodeBreaker.exe          64-bit, Windows 10 and later      (Build.cmd msvc Release CodeBreaker.One.exe codebreaker)
rem     CodeBreaker-32-bit.exe   32-bit, Windows XP and later      (Build.cmd gcc32 Release CodeBreaker.One.exe; left out when it is not built)
rem
rem Everything is in them: the files they read (package\files.txt), the licenses (package\licenses.txt) and an example of settings.json, all from HEAD.
rem The names stay the same from release to release: an older CodeBreaker finds the new one by them (app\update.cpp). Build first and commit.
setlocal
if "%~1"=="" (echo usage: package_program.cmd VERSION& exit /b 2)
set HERE=%~dp0
for %%I in ("%HERE%..\..\..") do set ROOT=%%~fI
set REL=%ROOT%\build\release
set STAGE=%REL%\program-files
set TOOL=%ROOT%\build\msvc\Migrated\bin\Release\codebreaker.exe
set WIN64=%ROOT%\build\msvc\Migrated\one\Release\CodeBreaker.exe
set WIN32=%ROOT%\build\gcc32\Migrated\one\Release\CodeBreaker.exe
set TAR=%SystemRoot%\System32\tar.exe
if not exist "%TOOL%" (echo the packing program is not built: run Build.cmd msvc Release codebreaker& exit /b 1)
if not exist "%WIN64%" (echo the 64-bit program is not built: run Build.cmd msvc Release CodeBreaker.One.exe& exit /b 1)
if exist "%STAGE%" rmdir /s /q "%STAGE%"
if exist "%STAGE%-licenses" rmdir /s /q "%STAGE%-licenses"
mkdir "%STAGE%" || exit /b 1
call :take files "%STAGE%" || exit /b 1
rem the Xbox 360 runtime goes in as a DLL that converted games are linked with, not as source
call "%HERE%xbox360_dll.cmd" "%STAGE%\subsystems\Xbox360\src\xbox360\runtime\prebuilt" || exit /b 1
call :take licenses "%STAGE%-licenses" || exit /b 1
call :take loose "%STAGE%" || exit /b 1
if exist "%STAGE%\CMakeLists.txt" (echo the package holds the source& exit /b 1)
"%TOOL%" update --write-licenses "%STAGE%-licenses" "%STAGE%\LICENSES.txt" || exit /b 1
rmdir /s /q "%STAGE%-licenses"
rem no private key may be in it
dir /a-d /b /s "%STAGE%\*.key" >nul 2>&1 && (echo a .key file must not be in the package& exit /b 1)
call :make "%WIN64%" "%REL%\CodeBreaker.exe" %1 || exit /b 1
if exist "%WIN32%" (powershell -NoProfile -ExecutionPolicy Bypass -File "%HERE%package\xp_imports.ps1" "%WIN32%" || exit /b 1)
if exist "%WIN32%" (call :make "%WIN32%" "%REL%\CodeBreaker-32-bit.exe" %1 || exit /b 1) else echo the 32-bit program is not built: left out
rmdir /s /q "%STAGE%"
exit /b 0

rem :make BUILT PACKAGED VERSION -- a copy with the files in it, which starts and is this version
:make
copy /y "%~1" "%~2" >nul || exit /b 1
"%TOOL%" update --write-data "%STAGE%" "%~2" || exit /b 1
"%~2" version | %SystemRoot%\System32\find.exe "%~3" >nul || (echo %~nx2 is not version %~3& exit /b 1)
"%~2" version --licenses | %SystemRoot%\System32\find.exe "Apache License" >nul || (echo %~nx2 does not show the licenses& exit /b 1)
echo packaged %~2
exit /b 0

rem :take LIST FOLDER -- the files package\LIST.txt names, as the commit has them
:take
set FILES=
for /f "usebackq delims=" %%L in ("%HERE%package\%1.txt") do call set FILES=%%FILES%% %%L
if not exist "%~2" mkdir "%~2"
git -C "%ROOT%" archive --format=tar -o "%REL%\program.tar" HEAD -- %FILES% || exit /b 1
"%TAR%" -xf "%REL%\program.tar" -C "%~2" || exit /b 1
del /q "%REL%\program.tar"
exit /b 0
