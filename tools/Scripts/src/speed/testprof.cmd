@echo off
rem testprof.cmd [program] [out folder] -- builds testprof.exe (testprof.cpp) and, beside it, a copy of a program of the last Release build
rem (cb_tests by default) linked from the same objects with a .pdb of its functions' names. Nothing is compiled again and build\msvc is only read.
rem     build\testprof\testprof.exe build\testprof\cb_tests.exe --filter NAME
setlocal
for %%i in ("%~dp0..\..\..\..") do set V=%%~fi
set P=%~1
if "%P%"=="" set P=cb_tests
set OUT=%~2
if "%OUT%"=="" set OUT=%V%\build\testprof
call "%V%\VcVars.cmd" || exit /b 1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo"%OUT%\testprof.obj" /Fe"%OUT%\testprof.exe" "%~dp0testprof.cpp" dbghelp.lib || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0testprof_link.ps1" "%V%\build\msvc" %P% "%OUT%\link.rsp" || exit /b 1
copy /y "%V%\build\msvc\Migrated\bin\Release\*.dll" "%OUT%" >nul
cd /d "%V%\build\msvc"
link /nologo @"%OUT%\link.rsp" /OUT:"%OUT%\%P%.exe" /PDB:"%OUT%\%P%.pdb" /IMPLIB:"%OUT%\%P%.lib" /machine:x64 /INCREMENTAL:NO /subsystem:console /DEBUG /OPT:REF /OPT:ICF || exit /b 1
echo %OUT%\%P%.exe
