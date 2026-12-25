@echo off
rem x86prof.cmd [out folder] -- builds x86prof.exe (x86prof.cpp): the SLEIGH reader and the engine files it needs, optimized as the
rem Release build is, with symbols (/Zi) for the sampler. Out folder: build\x86prof by default.
setlocal
set V=%~dp0..\..\..\..
for %%i in ("%V%") do set V=%%~fi
set OUT=%~1
if "%OUT%"=="" set OUT=%V%\build\x86prof
call "%V%\VcVars.cmd" || exit /b 1
set E=%V%\kernel\Core.Decompiler\src\decompile\engine
set C=%E%\core\cpp
set Z=%V%\thirdparty\Bundled\zlib
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
cl /nologo /c /O2 /Zi /MT /W0 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\zlib.pdb" "%Z%\adler32.c" "%Z%\inflate.c" "%Z%\inffast.c" "%Z%\inftrees.c" "%Z%\zcrc32.c" "%Z%\zutil.c" "%Z%\deflate.c" "%Z%\trees.c" || exit /b 1
cl /nologo /c /std:c++20 /O2 /Zi /MT /EHsc /W0 /MP /DNDEBUG /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /DX86PROF_LANGUAGES="\"%E:\=/%/languages/\"" /I"%V%\kernel\Core.Decompiler\src" /I"%V%\kernel\Core.Decompiler\include" /I"%Z%" /Fo"%OUT%\obj\\" /Fd"%OUT%\obj\cb.pdb" ^
 "%E%\sleigh_reader.cc" "%E%\sleigh_compiled.cc" "%C%\address.cc" "%C%\compression.cc" "%C%\context.cc" "%C%\float.cc" "%C%\globalcontext.cc" "%C%\loadimage.cc" "%C%\marshal.cc" "%C%\opcodes.cc" "%C%\pcoderaw.cc" "%C%\semantics.cc" "%C%\sleigh.cc" "%C%\sleighbase.cc" "%C%\slaformat.cc" "%C%\slghpatexpress.cc" "%C%\slghpattern.cc" "%C%\slghsymbol.cc" "%C%\space.cc" "%C%\translate.cc" "%C%\xml.cc" "%C%\crc32.cc" "%~dp0x86prof.cpp" || exit /b 1
link /nologo /DEBUG /OPT:REF /OPT:ICF /OUT:"%OUT%\x86prof.exe" "%OUT%\obj\*.obj" dbghelp.lib || exit /b 1
echo %OUT%\x86prof.exe
