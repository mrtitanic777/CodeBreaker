@echo off
rem kernel_decompile.cmd [out folder] -- builds kernel_decompile.exe (kernel_decompile.cpp) beside the built Core.dll. Build that first
rem (Build.cmd msvc Release Core.dll).
setlocal
set V=%~dp0..\..\..\..
for %%i in ("%V%") do set V=%%~fi
set OUT=%~1
if "%OUT%"=="" set OUT=%V%\build\msvc\bin\Release
call "%V%\VcVars.cmd" || exit /b 1
if not exist "%V%\build\kernel_decompile" mkdir "%V%\build\kernel_decompile"
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /D_CRT_SECURE_NO_WARNINGS /I"%V%\kernel\Core\include" /I"%V%\kernel\Platform\include" /Fo"%V%\build\kernel_decompile\\" /Fe"%OUT%\kernel_decompile.exe" "%~dp0kernel_decompile.cpp" /link "%V%\build\msvc\lib\Release\Core.lib" || exit /b 1
echo %OUT%\kernel_decompile.exe
