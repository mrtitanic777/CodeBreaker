@echo off
rem profiled_decompiler.cmd [out folder] -- decompiler.exe optimized by a profile of itself at work (link-time code generation, PGO), for
rem a release: about 15%% less CPU time than Build.cmd's (docs/development/speed.md), about two minutes to make. Out folder:
rem build\profiled by default. It learns from Windows' winmm.dll, 64- and 32-bit; then its output for mpr.dll, which it has not seen,
rem must be the built decompiler.exe's byte for byte. Build first (Build.cmd msvc Release decompiler).
setlocal enabledelayedexpansion
set V=%~dp0..\..\..\..
for %%i in ("%V%") do set V=%%~fi
set OUT=%~1
if "%OUT%"=="" set OUT=%V%\build\profiled
set BUILT=%V%\build\msvc\Migrated\bin\Release\decompiler.exe
rem what the engine calls of the kernel (the files built into Core.dll, core/data_file.hpp) comes from the built library, as it is
set CORE="%V%\build\msvc\Migrated\lib\Release\cb_core.lib" "%V%\build\msvc\Migrated\lib\Release\cb_zlib.lib" bcrypt.lib ws2_32.lib winhttp.lib advapi32.lib shell32.lib ole32.lib user32.lib
if not exist "%BUILT%" (echo decompiler.exe is not built: run Build.cmd msvc Release decompiler& exit /b 1)
call "%V%\VcVars.cmd" || exit /b 1
set E=%V%\kernel\Core.Decompiler\src\decompile\engine
set Z=%V%\thirdparty\Bundled\zlib
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
del /q "%OUT%\*.exe" "%OUT%\*.pgd" "%OUT%\*.pgc" 2>nul
set S=
for %%f in ("%E%\core\cpp\*.cc") do if /i not "%%~nf"=="slgh_compile" if /i not "%%~nf"=="slghparse" if /i not "%%~nf"=="slghscan" set S=!S! %%~nxf
cl /nologo /c /d1trimfile:"%V%\\" /O2 /GL /MT /W0 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fo"%OUT%\obj\\" "%Z%\adler32.c" "%Z%\inflate.c" "%Z%\inffast.c" "%Z%\inftrees.c" "%Z%\zcrc32.c" "%Z%\zutil.c" "%Z%\deflate.c" "%Z%\trees.c" >"%OUT%\build.log" || goto :failed
pushd "%E%\core\cpp"
cl /nologo /c /d1trimfile:"%V%\\" /std:c++17 /O2 /Ob2 /GL /MT /EHsc /bigobj /w /MP12 /DNDEBUG /DNO_GZIP /D_WINDOWS /DWINDOWS /D_CRT_SECURE_NO_WARNINGS /I"%V%\kernel\Core.Decompiler\src" /I"%V%\kernel\Core.Decompiler\include" /I"%V%\kernel\Runtime\include" /I"%Z%" /Fo"%OUT%\obj\\" %S% "%E%\session.cc" "%E%\governor.cc" "%E%\decompiler.cc" "%E%\governor_memory.cc" "%E%\decompiler_main.cc" "%V%\kernel\Runtime\src\crash_trace.cpp" "%V%\kernel\Runtime\src\process_memory.cpp" >>"%OUT%\build.log" || (popd & goto :failed)
popd
link /nologo /LTCG /GENPROFILE:PGD="%OUT%\decompiler.pgd" /OUT:"%OUT%\learn.exe" "%OUT%\obj\*.obj" %CORE% >>"%OUT%\build.log" || goto :failed

set CB_LANGUAGES=%E%\languages
for %%w in (System32 SysWOW64) do for %%d in (winmm mpr) do powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0describe_dll.ps1" -Dll "%SystemRoot%\%%w\%%d.dll" -Out "%OUT%\%%d-%%w.txt" || goto :failed
set CB_THREADS=1
for %%w in (System32 SysWOW64) do "%OUT%\learn.exe" "%OUT%\winmm-%%w.txt" >nul 2>nul || (echo the learning run failed& exit /b 1)
link /nologo /LTCG /USEPROFILE:PGD="%OUT%\decompiler.pgd" /OUT:"%OUT%\decompiler.exe" "%OUT%\obj\*.obj" %CORE% >>"%OUT%\build.log" || goto :failed

for %%w in (System32 SysWOW64) do (
  "%BUILT%" "%OUT%\mpr-%%w.txt" >"%OUT%\built.out" 2>nul || (echo the built decompiler.exe failed& exit /b 1)
  "%OUT%\decompiler.exe" "%OUT%\mpr-%%w.txt" >"%OUT%\profiled.out" 2>nul || (del "%OUT%\decompiler.exe"& echo the profiled decompiler.exe failed& exit /b 1)
  fc /b "%OUT%\built.out" "%OUT%\profiled.out" >nul || (del "%OUT%\decompiler.exe"& echo the profiled decompiler.exe answers otherwise than the built one: is that one current?& exit /b 1)
)
rmdir /s /q "%OUT%\obj"
del /q "%OUT%\learn.*" "%OUT%\*.pgd" "%OUT%\*.pgc" "%OUT%\*.txt" "%OUT%\*.out" "%OUT%\build.log" "%OUT%\*.lib" "%OUT%\*.exp" 2>nul
echo %OUT%\decompiler.exe
exit /b 0
:failed
type "%OUT%\build.log"
exit /b 1
