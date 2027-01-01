@echo off
rem decprof.cmd [out folder] -- builds decprof.exe (decprof.cpp): decompiler.exe with a sampler on its analysing thread, optimized as the
rem Release build is, with symbols (/Zi). Out folder: build\decprof by default.
setlocal enabledelayedexpansion
set V=%~dp0..\..\..\..
for %%i in ("%V%") do set V=%%~fi
set OUT=%~1
if "%OUT%"=="" set OUT=%V%\build\decprof
call "%V%\VcVars.cmd" || exit /b 1
set E=%V%\kernel\Core.Decompiler\src\decompile\engine
set Z=%V%\thirdparty\Bundled\zlib
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
set S=
for %%f in ("%E%\core\cpp\*.cc") do if /i not "%%~nf"=="slgh_compile" if /i not "%%~nf"=="slghparse" if /i not "%%~nf"=="slghscan" set S=!S! %%~nxf
cl /nologo /c /O2 /Zi /MT /W0 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\zlib.pdb" "%Z%\adler32.c" "%Z%\inflate.c" "%Z%\inffast.c" "%Z%\inftrees.c" "%Z%\zcrc32.c" "%Z%\zutil.c" "%Z%\deflate.c" "%Z%\trees.c" || exit /b 1
cd /d "%E%\core\cpp"
cl /nologo /c /std:c++17 /O2 /Ob2 /Zi /MT /EHsc /bigobj /w /MP12 /FS /DNDEBUG /DNO_GZIP /D_WINDOWS /DWINDOWS /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I"%V%\kernel\Core.Decompiler\src" /I"%V%\kernel\Core.Decompiler\include" /I"%V%\kernel\Runtime\include" /I"%Z%" /I"%~dp0." /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\cb.pdb" %S% "%E%\session.cc" "%E%\governor.cc" "%E%\governor_memory.cc" "%V%\kernel\Runtime\src\crash_trace.cpp" "%V%\kernel\Runtime\src\process_memory.cpp" "%~dp0decprof.cpp" || exit /b 1
link /nologo /DEBUG /OPT:REF /OPT:ICF /OUT:"%OUT%\decprof.exe" "%OUT%\obj\*.obj" dbghelp.lib || exit /b 1
echo %OUT%\decprof.exe
