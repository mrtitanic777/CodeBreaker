# CodeBreaker SDK samples

One small program per feature, each on the installed SDK (`find_package(CodeBreaker)`) and the shared [framework](framework/)
(command line, starting the SDK, errors in the library's own words, `--time`). The reference is [docs/sdk/reference](../docs/sdk/reference/README.md).

| Sample | Language | Shows |
|---|---|---|
| [HelloBinary](HelloBinary/) | C | open a file: format, processor, sections, imports, exports, functions (`binary.h`) |
| [HelloDecompile](HelloDecompile/) | C++ | one function, or a whole module, as C (`decompile.h` through `cb.hpp`) |
| [DisasmAnyCpu](DisasmAnyCpu/) | C | one disassembler for every described processor (`disasm.h`) |
| [Emulate](Emulate/) | C | one emulator for every described processor: load, step, run, registers, memory, trace, watched writes (`emulate.h`) |
| [WalkL2](WalkL2/) | C++ | a decompiled function, or any L2 document, walked as a tree and written back as JSON (`l2.h` through `cb.hpp`) |
| [Translate](Translate/) | C | Python to C++17 through L2, proved by running both (`translate.h`) |
| [JudgeTwoBuilds](JudgeTwoBuilds/) | C | the original beside the functions rebuilt from its source, in the emulator (this is `codebreaker check`, not `compare`): the module's tally and each verdict (`judge.h`) |
| [FromPython](FromPython/) | Python | the C interface from `ctypes`: the ABI is language-neutral (not built; the gate runs it) |

Build them against an installed SDK:

```
cmake --install build --component sdk --prefix build\sdk        (after building the target cbsdk)
cmake -S samples -B build\samples -G Ninja -DCMAKE_PREFIX_PATH=%CD%\build\sdk
cmake --build build\samples
set PATH=%CD%\build\sdk\bin;%PATH%
build\samples\HelloBinary\HelloBinary.exe <a program or DLL>
```

`Tools\Scripts\src\sdk\samples.cmd` (not ported to this layout yet) does all of it and compares each sample's output with `tests/sdk/golden` (the gate runs it).
