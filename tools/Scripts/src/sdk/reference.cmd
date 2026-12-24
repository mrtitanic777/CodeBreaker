@echo off
rem reference.cmd -- writes docs\sdk\reference from the comments of the SDK's headers (sdk\CodeBreaker.Sdk\src\reference.cpp; the test
rem sdk.reference.is_current fails when the pages are not what this writes). Builds cb_sdk_reference first.
setlocal
for %%I in ("%~dp0..\..\..\..") do set ROOT=%%~fI
call "%ROOT%\Build.cmd" msvc Release cb_sdk_reference || exit /b 1
"%ROOT%\build\msvc\Migrated\bin\Release\cb_sdk_reference.exe" "%ROOT%"
