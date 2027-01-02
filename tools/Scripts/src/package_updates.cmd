@echo off
rem package_updates.cmd VERSION -- what CodeBreaker 4.0.0 to 4.0.3 for Windows update themselves with, in build\release. They look for these names and for
rem these files in them (app\update.cpp of those versions); without them they offer no update. In them is the one program, at the place of the old one:
rem from then on it updates itself as the one program does, and its settings stay in the folder they are in (core\parts.cpp).
rem
rem     CodeBreaker-VERSION-win64.zip    4.0.0 and 4.0.1, 64-bit
rem     CodeBreaker-VERSION-usb.zip      4.0.0 and 4.0.1 for a USB stick
rem     CodeBreaker-VERSION.zip          4.0.2 and 4.0.3 (the same file)
rem
rem Run package_program.cmd first, and Build.cmd gcc32 Release cb_window_starter CodeBreaker.Start.exe. (Linux: package_linux.sh makes its own.)
setlocal
if "%~1"=="" (echo usage: package_updates.cmd VERSION& exit /b 2)
set HERE=%~dp0
for %%I in ("%HERE%..\..\..") do set ROOT=%%~fI
set REL=%ROOT%\build\release
set NAME=CodeBreaker-%~1
set TOOL=%ROOT%\build\msvc\Migrated\bin\Release\codebreaker.exe
set WINDOW=%ROOT%\build\gcc32\Migrated\bin\Release\cb_window_starter.exe
set START=%ROOT%\build\gcc32\bin\Release
set TAR=%SystemRoot%\System32\tar.exe
for %%F in ("%REL%\CodeBreaker.exe" "%REL%\CodeBreaker-32-bit.exe" "%TOOL%" "%WINDOW%" "%START%\CodeBreaker.Start.exe" "%START%\Platform.dll") do if not exist %%F (echo %%~F is not made yet& exit /b 1)
for %%P in (win64 usb) do if exist "%REL%\%NAME%-%%P" rmdir /s /q "%REL%\%NAME%-%%P"
for %%P in ("-win64" "-usb" "") do if exist "%REL%\%NAME%%%~P.zip" del /q "%REL%\%NAME%%%~P.zip"

set OUT=%REL%\%NAME%-win64
mkdir "%OUT%\bin" || exit /b 1
copy /y "%WINDOW%" "%OUT%\CodeBreaker.exe" >nul || exit /b 1
copy /y "%REL%\CodeBreaker.exe" "%OUT%\bin\CodeBreaker.exe" >nul || exit /b 1
call :pack win64 || exit /b 1

set OUT=%REL%\%NAME%-usb
mkdir "%OUT%\CodeBreaker\win64" "%OUT%\CodeBreaker\win32" || exit /b 1
copy /y "%WINDOW%" "%OUT%\CodeBreaker.exe" >nul || exit /b 1
copy /y "%START%\CodeBreaker.Start.exe" "%OUT%\CodeBreaker.com" >nul || exit /b 1
copy /y "%START%\Platform.dll" "%OUT%\" >nul || exit /b 1
copy /y "%REL%\CodeBreaker.exe" "%OUT%\CodeBreaker\win64\CodeBreaker.exe" >nul || exit /b 1
copy /y "%REL%\CodeBreaker-32-bit.exe" "%OUT%\CodeBreaker\win32\CodeBreaker.exe" >nul || exit /b 1
(
  echo [autorun]
  echo label=CodeBreaker
  echo icon=CodeBreaker\win32\codebreaker.exe
  echo open=CodeBreaker.exe
  echo action=Start CodeBreaker
)>"%OUT%\autorun.inf"
call :pack usb || exit /b 1
copy /y "%REL%\%NAME%-usb.zip" "%REL%\%NAME%.zip" >nul || exit /b 1
exit /b 0

rem :pack KIND -- the list of its files, by which the one program knows the folder for its own, and the ZIP: no folder around the files
:pack
"%TOOL%" update --write-list "%OUT%" || exit /b 1
pushd "%OUT%" || exit /b 1
"%TAR%" -a -cf "%REL%\%NAME%-%1.zip" * || (popd& exit /b 1)
popd
rmdir /s /q "%OUT%"
echo packaged %REL%\%NAME%-%1.zip
exit /b 0
