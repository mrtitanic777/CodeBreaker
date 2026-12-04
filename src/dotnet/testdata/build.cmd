@echo off
rem build.cmd -- remake the .NET lane's test inputs and goldens (needs the .NET 9 SDK and ilspycmd 11.0; the tests themselves need neither).
rem
rem     src\dotnet\testdata\build.cmd
rem
rem Builds inputs\Sample twice (Sample.dll: AnyCPU, PE32; Sample64.dll: x64, PE32+); the oracle oracle\MetadataDump (.NET's own
rem System.Reflection.Metadata) writes golden\<input>.metadata.txt; the installed ilspycmd 11.0 writes golden\<input>.il.txt
rem (`ilspycmd -il`); the oracle oracle\TypeSystemDump (ILSpy 11.0's own type system, from NuGet) writes
rem golden\<input>.typesystem.txt; the oracle oracle\DecompilerDump (ILSpy 11.0's ILReader and later stages) writes
rem golden\<input>.ilast.txt; the oracle oracle\NetText writes decompiler\util\char_categories.inc, char_case.inc and golden\numbers.txt. The builds happen in
rem work\ilspy-port\testdata-build.
setlocal
set HERE=%~dp0
set W=%HERE%..\..\..\work\ilspy-port\testdata-build
if exist "%W%" rmdir /s /q "%W%"
mkdir "%W%\in32" "%W%\in64" "%W%\oracle" "%W%\nettext" "%W%\tsdump" "%W%\dcdump" || exit /b 1
copy /y "%HERE%inputs\Sample\*" "%W%\in32\" >nul && copy /y "%HERE%inputs\Sample\*" "%W%\in64\" >nul || exit /b 1
copy /y "%HERE%oracle\MetadataDump\*" "%W%\oracle\" >nul || exit /b 1
copy /y "%HERE%oracle\NetText\*" "%W%\nettext\" >nul || exit /b 1
copy /y "%HERE%oracle\TypeSystemDump\*" "%W%\tsdump\" >nul || exit /b 1
copy /y "%HERE%oracle\DecompilerDump\*" "%W%\dcdump\" >nul || exit /b 1
dotnet build "%W%\in32\Sample.csproj" -c Release -nologo -v q -o "%W%\in32\out" || exit /b 1
dotnet build "%W%\in64\Sample.csproj" -c Release -nologo -v q -p:Platform=x64 -p:PlatformTarget=x64 -o "%W%\in64\out" || exit /b 1
dotnet build "%W%\oracle\MetadataDump.csproj" -c Release -nologo -v q -o "%W%\oracle\out" || exit /b 1
dotnet build "%W%\nettext\NetText.csproj" -c Release -nologo -v q -o "%W%\nettext\out" || exit /b 1
dotnet build "%W%\tsdump\TypeSystemDump.csproj" -c Release -nologo -v q -o "%W%\tsdump\out" || exit /b 1
dotnet build "%W%\dcdump\DecompilerDump.csproj" -c Release -nologo -v q -o "%W%\dcdump\out" || exit /b 1
copy /y "%W%\in32\out\Sample.dll" "%HERE%inputs\Sample.dll" >nul || exit /b 1
copy /y "%W%\in64\out\Sample.dll" "%HERE%inputs\Sample64.dll" >nul || exit /b 1
if not exist "%HERE%golden" mkdir "%HERE%golden"
for %%f in (Sample Sample64) do "%W%\oracle\out\MetadataDump.exe" "%HERE%inputs\%%f.dll" > "%HERE%golden\%%f.metadata.txt" || exit /b 1
for %%f in (Sample Sample64) do "%W%\tsdump\out\TypeSystemDump.exe" "%HERE%inputs\%%f.dll" > "%HERE%golden\%%f.typesystem.txt" || exit /b 1
for %%f in (Sample Sample64) do "%W%\dcdump\out\DecompilerDump.exe" ilast "%HERE%inputs\%%f.dll" > "%HERE%golden\%%f.ilast.txt" || exit /b 1
for %%f in (Sample Sample64) do ilspycmd -il "%HERE%inputs\%%f.dll" > "%HERE%golden\%%f.il.txt" 2>nul || exit /b 1
rem (the categories of the runtime ilspycmd 11.0 runs on, .NET 10: which characters it escapes follows them)
set DOTNET_ROLL_FORWARD=LatestMajor
"%W%\nettext\out\NetText.exe" categories "%HERE%..\decompiler\util\char_categories.inc" || exit /b 1
"%W%\nettext\out\NetText.exe" case "%HERE%..\decompiler\util\char_case.inc" || exit /b 1
set DOTNET_ROLL_FORWARD=
"%W%\nettext\out\NetText.exe" numbers "%HERE%golden\numbers.txt" || exit /b 1
rmdir /s /q "%W%"
echo testdata rebuilt
