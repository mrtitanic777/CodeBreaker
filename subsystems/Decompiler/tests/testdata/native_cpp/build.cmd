@echo off
rem build.cmd -- rebuilds the programs here (they are checked in built; this is how, so the sources can be tested again).
rem Every program in four builds: x64 and x86, /O2 and /Od, named <program>_<arch>_<O2|Od>.exe, with the dynamic runtime (/MD).
rem (frames_vc4_O2.exe, handlers_vc4_O2.exe, lists_vc4_O2.exe, locals_vc4_O2.exe, methods_vc4_O2.exe, slots_vc4_O2.exe, texts_vc4_O2.exe, values_vc4_O2.exe and, with /Od (handlers, leaving, lists, results, values: /Od /Ob1; leaving with user32.lib), handlers_vc4_Od.exe, holders_vc4_Od.exe, leaving_vc4_Od.exe, values_vc4_Od.exe, lists_vc4_Od.exe and results_vc4_Od.exe are not made here: Visual C++ 4.0 built them, cl /nologo /O2 /GX /GR /MD.)
rem     build.cmd            all four of each program
rem     build.cmd x64        (internal: one architecture, in an environment already set for it)
setlocal
set HERE=%~dp0
if "%1"=="" (
  for %%A in (x64 x86) do cmd /c ""%~dp0..\..\..\..\..\VcVars.cmd" %%A && "%~f0" %%A" || exit /b 1
  exit /b 0
)
for %%P in (zoo errors catches strings) do for %%O in (O2 Od) do (
  cl /nologo /GR /EHsc /MD /%%O /Fe:"%HERE%%%P_%1_%%O.exe" /Fo:"%TEMP%\%%P_%1_%%O.obj" "%HERE%%%P.cpp" >nul || exit /b 1
  del "%TEMP%\%%P_%1_%%O.obj"
)
