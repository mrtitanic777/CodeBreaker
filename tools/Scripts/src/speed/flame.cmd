@echo off
rem flame.cmd [out folder] -- builds flame.exe (flame.cpp: what a run costs, as flame graphs) and, beside it, copies of the last Release build's programs
rem that it can name the functions of and that note who holds the memory. Nothing of the build is compiled again and build\msvc is only read.
rem     build\flame\flame.exe -out run.json -title "a build" -heap build\flame\heap build\flame\CodeBreaker.exe build FILE
setlocal
for %%i in ("%~dp0..\..\..\..") do set V=%%~fi
set OUT=%~1
if "%OUT%"=="" set OUT=%V%\build\flame
call "%V%\VcVars.cmd" || exit /b 1
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++20 /O2 /MT /EHsc /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo"%OUT%\flame.obj" /Fe"%OUT%\flame.exe" "%~dp0flame.cpp" dbghelp.lib pdh.lib psapi.lib winmm.lib advapi32.lib || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0flame_link.ps1" "%V%" "%OUT%" > "%OUT%\programs.txt" || exit /b 1
cl /nologo /c /std:c++20 /O2 /Ob2 /MT /EHsc /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo"%OUT%\allocator_note.obj" "%OUT%\allocator_note.cpp" || exit /b 1
cl /nologo /c /std:c++20 /O2 /Ob2 /MT /EHsc /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /Fo"%OUT%\judge_note.obj" "%OUT%\judge_note.cpp" || exit /b 1
cl /nologo /c /std:c++17 /O2 /Ob2 /MT /EHsc /bigobj /w /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /I"%V%\kernel\Core.Decompiler\src" /I"%V%\kernel\Core.Decompiler\include" /I"%V%\kernel\Runtime\include" /Fo"%OUT%\governor_memory_note.obj" "%OUT%\governor_memory_note.cc" || exit /b 1
cd /d "%V%\build\msvc"
for /f "usebackq delims=" %%p in ("%OUT%\programs.txt") do (
  link /nologo @"%OUT%\%%p.rsp" > "%OUT%\%%p.link.log" 2>&1 || (type "%OUT%\%%p.link.log" & exit /b 1)
)
for %%f in ("Migrated\bin\Release\*.dll") do if not exist "%OUT%\%%~nxf" copy /y "%%f" "%OUT%" >nul
echo %OUT%
