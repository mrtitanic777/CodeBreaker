# DotNet.Client

## Purpose

`DotNet.dll`'s functions with C++ types: what the program's own code calls to decompile a .NET program, write C# or read an assembly.
The DLL is loaded by the first call.

A library linked into the program (RULES.md, "Linked components"), built by `cmake/Build.cmake` as `cb_dotnet_client`.

## Exports

Its C++ header, [dotnet_client.hpp](include/dotnet_client/dotnet_client.hpp).

## Dependencies

DotNet.dll, Language.L2.lib, Platform.dll, Runtime.lib
