# DotNet

## Purpose

CodeBreaker's .NET, in a DLL of its own: the metadata reader, the decompiler ported from ILSpy and the C# writer. A program that never
meets .NET never loads it.

`cmake/Build.cmake` builds the code as the library `cb_dotnet`; `src/driver/` is the DLL over it (RULES.md, "Linked components").

## Exports

Five C functions, in [CbDotNet.h](include/CbDotNet.h). CodeBreaker's own code calls them through [DotNet.Client](../DotNet.Client/README.md).

## Dependencies

Formats.Windows.dll, Formats.lib, Language.L2.lib, Platform.dll, Runtime.lib
