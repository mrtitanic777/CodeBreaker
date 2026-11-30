@echo off
rem build.cmd -- rebuilds the programs here (they are checked in built; this is how, so the sources can be tested again).
rem Every program in four builds: x64 and x86, /O2 and /Od, named <program>_<arch>_<O2|Od>.exe, with the dynamic runtime (/MD).
rem     build.cmd            all four of each program
rem     build.cmd x64        (internal: one architecture, in an environment already set for it)
setlocal
set HERE=%~dp0
set VC=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build
if "%1"=="" (
  for %%A in (x64 x86) do cmd /c ""%VC%\vcvarsall.bat" %%A >nul && "%~f0" %%A" || exit /b 1
  exit /b 0
)
for %%P in (zoo errors catches strings) do for %%O in (O2 Od) do (
  cl /nologo /GR /EHsc /MD /%%O /Fe:"%HERE%%%P_%1_%%O.exe" /Fo:"%TEMP%\%%P_%1_%%O.obj" "%HERE%%%P.cpp" >nul || exit /b 1
  del "%TEMP%\%%P_%1_%%O.obj"
)
