# Real assemblies

Four assemblies from the .NET runtime's NuGet packages, used by `dotnet.decompiler.csharp.real_assemblies_match_ilspycmd`. That test
decompiles each one and compares the output with what ilspycmd 11.0 writes for it.

| File | Package | Folder |
|---|---|---|
| `System.Formats.Nrbf.dll` | System.Formats.Nrbf 9.0.0 | `lib/net9.0` |
| `System.Resources.Extensions.dll` | System.Resources.Extensions 9.0.0 | `lib/net9.0` |
| `System.Collections.Immutable.dll` | System.Collections.Immutable 9.0.0 | `lib/net9.0` |
| `System.Reflection.Metadata.dll` | System.Reflection.Metadata 9.0.0 | `lib/netstandard2.0` |

All four are © .NET Foundation and Contributors and are used under the MIT licence in `LICENSE.TXT`, which every one of these packages
includes.

`..\..\real_assemblies.ps1` records the expected output: the SHA-256 and line count of what the installed ilspycmd writes for each file
(`golden\real_assemblies.txt`).
