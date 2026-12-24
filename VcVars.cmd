@echo off
rem VcVars.cmd [arch] -- loads Visual Studio's C++ environment (vcvarsall.bat; x64 unless another arch is given) into the
rem script that calls it. With no arch, an environment already loaded (VCINSTALLDIR) is kept.
rem
rem   call "<checkout>\VcVars.cmd" || exit /b 1
rem
rem The same order as CodeBreaker's own lookup (kernel/Runtime/include/core/tools.hpp): the folder of CB_VCVARS when it is set, else the latest Visual
rem Studio with the C++ x64 tools as vswhere names it, else the first of versions 18 and 2022 (Community, Professional, Enterprise,
rem BuildTools) that is installed. No machine's own path is written here.
if defined VCINSTALLDIR if "%~1"=="" exit /b 0
set "CB_VC_ARCH=%~1"
if "%CB_VC_ARCH%"=="" set "CB_VC_ARCH=x64"
set "CB_VC_DIR="
if not defined CB_VCVARS goto :vswhere
for %%F in ("%CB_VCVARS%") do set "CB_VC_DIR=%%~dpF"
goto :found

:vswhere
set "CB_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%CB_VSWHERE%" goto :probe
for /f "usebackq delims=" %%I in (`"%CB_VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do if not defined CB_VC_DIR set "CB_VC_DIR=%%I\VC\Auxiliary\Build\"
if defined CB_VC_DIR if exist "%CB_VC_DIR%vcvarsall.bat" goto :found
set "CB_VC_DIR="

:probe
for %%V in (18 2022) do for %%E in (Community Professional Enterprise BuildTools) do if not defined CB_VC_DIR if exist "%ProgramFiles%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvarsall.bat" set "CB_VC_DIR=%ProgramFiles%\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\"
if defined CB_VC_DIR goto :found
echo VcVars.cmd: no Visual Studio with the C++ tools found (set CB_VCVARS to its vcvars64.bat) 1>&2
exit /b 1

:found
rem (Visual Studio's own scripts look for vswhere on the PATH)
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "%CB_VC_DIR%vcvarsall.bat" %CB_VC_ARCH% >nul
