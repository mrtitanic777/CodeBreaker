[Documentation](../README.md) / SDK

# The CodeBreaker SDK

The SDK is CodeBreaker as a library: a small C interface over its engines, with C++ wrappers, samples and a generated
[reference](reference/README.md). A program of your own can open a binary, disassemble, decompile, judge, emulate or translate
through `#include <cb/...>` and one DLL, `cbsdk.dll`.

- **Version 0.3.0.** Before 1.0 a minor release may still change what an earlier 0.x had.
- **You build it once** from the source: the release download holds headers, samples and source, not a built `cbsdk.dll`.
- **Biggest limits:** decompiling writes C only, and lifting to L2 and function finding cover few file kinds ([Status](#status)).

**Jump to:** [Getting started](#getting-started) · [What it is](#what-it-is) · [A tour of the API](#a-tour-of-the-api) ·
[The rules](#the-rules) · [Versioning and proof](#versioning-and-proof) · [Status](#status)

## Getting started

You need what building CodeBreaker needs (see the [README](../../README.md)): 64-bit Windows, CMake, Ninja and Visual Studio.

1. Build the SDK's library and install it, from the repository's folder in a Developer Command Prompt:

   ```bat
   Build.cmd msvc Release cbsdk
   cmake --install build\msvc --config Release --component sdk --prefix build\sdk
   ```

   The prefix gets `bin\` (`cbsdk.dll`, `decompiler.exe`, the kernel, the format drivers, the engine DLLs), `include\cb`, `lib\` (the
   import library), `lib\cmake\CodeBreaker` (for `find_package`), `share\codebreaker` (the data root: `config\` and the processors'
   descriptions) and `share\doc\codebreaker\reference`.

2. Write a program. This one prints what a file is:

   ```c
   #include <stdio.h>
   #include "cb/binary.h"
   #include "cb/cb.h"

   int main(int argc, char** argv) {
       cb_binary* binary = NULL;
       if (argc < 2) return 2;
       if (cb_init(NULL) != CB_OK || cb_binary_open(argv[1], &binary) != CB_OK) {
           fprintf(stderr, "%s\n", cb_last_error());
           return 1;
       }
       printf("%s on %s\n", cb_binary_format(binary), cb_binary_arch(binary));
       cb_binary_close(binary);
       cb_shutdown();
       return 0;
   }
   ```

3. Build it against the installed SDK, never against the source tree:

   ```cmake
   cmake_minimum_required(VERSION 3.20)
   project(MyTool LANGUAGES C)
   find_package(CodeBreaker 0.3 REQUIRED)
   add_executable(mytool main.c)
   target_link_libraries(mytool PRIVATE CodeBreaker::cbsdk)
   codebreaker_runtime(mytool)   # optional: the debugger finds the DLL
   ```

   ```powershell
   cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="C:\path\to\CodeBreaker\build\sdk"
   cmake --build build
   $env:PATH = "C:\path\to\CodeBreaker\build\sdk\bin;$env:PATH"      # outside the debugger the DLL must be found
   .\build\mytool.exe C:\path\to\lz32.dll
   ```

### The data root and the state folder

`cb_init(NULL)` finds the data root (`config\`, `languages\`) in `CB_CHECKOUT_ROOT` when that is set, else in `share\codebreaker`
beside the folder `cbsdk.dll` is in, else in the checkout the library was built in. It keeps its caches and knowledge base in
`CB_STATE`, else `%LOCALAPPDATA%\CodeBreaker\sdk`. Pass a `cb_init_options` to name either.

### What a call needs on the computer

- Decompiling runs `decompiler.exe`, which is installed beside the DLL.
- `cb_module_judge` builds with the module's lane toolchain. For Win32 that is in `Core.dll`; with `CB_OWN_FRONT=0` it is
  OpenWatcom, which an installed SDK finds only through `CB_OPENWATCOM`.
- Translating needs the tools of its path (`cb_translate_path_list` names them: Python and a C++17 compiler for Python to C++17).
- A missing tool gives `CB_ERROR_NOT_FOUND`, and the message names it.

### The samples

`samples/` has one small program per feature, each built against the installed SDK and sharing a small
[framework](../../samples/framework/) (arguments, starting the SDK, errors, `--time`). In a checkout,
`tools\Scripts\src\sdk\samples.cmd` installs the SDK, builds all of them and compares each output with `tools/tests/sdk/golden`.
The release download has no tests, so there you build and run them yourself
(`cmake -S samples -B build\samples -G Ninja -DCMAKE_PREFIX_PATH=<prefix>`).

| Sample | Language | Shows |
|---|---|---|
| [HelloBinary](../../samples/HelloBinary/) | C | Open a file: format, processor, sections, imports, exports, resources, symbols, functions |
| [HelloDecompile](../../samples/HelloDecompile/) | C++ | One function, or a whole module, as C |
| [DisasmAnyCpu](../../samples/DisasmAnyCpu/) | C | One disassembler for every described processor |
| [Emulate](../../samples/Emulate/) | C | Load, step and run a program; registers, memory, trace, watched writes |
| [WalkL2](../../samples/WalkL2/) | C++ | A decompiled function, or any L2 document, walked as a tree and written back as JSON |
| [Translate](../../samples/Translate/) | C | Python to C++17 through L2, proved by running both |
| [JudgeTwoBuilds](../../samples/JudgeTwoBuilds/) | C | The original beside the rebuilt functions in the emulator |
| [FromPython](../../samples/FromPython/) | Python | The C interface from `ctypes` (not built) |

## What it is

```mermaid
flowchart TB
  P["Your program<br/>(include/cb, cbsdk.lib)"] --> D["cbsdk.dll<br/>exports only the cb_* functions"]
  D --> S["sdk/CodeBreaker.Sdk: a thin layer"]
  S --> E["the engines<br/>formats, decompile, emulate, translate, verify ..."]
```

- **A C interface underneath, C++ on top.** The headers in `include/cb` are plain C: opaque handles (`cb_binary*`, `cb_function*`,
  `cb_l2_doc*`), `cb_status` results, records, and `cb_string` values the caller frees with one function. Any language that calls C
  can use it. `cb.hpp` adds RAII handles, `std::string_view`, `std::span` and exceptions, and nothing else.
- **One DLL, one version.** The export list is read from the headers at configure time, so a header and the DLL cannot disagree.
- **Everything else is internal.** `sdk/CodeBreaker.Sdk` is a thin layer, and the test `sdk.includes.only_public_faces` keeps it from
  reaching into anything but an engine's public face.
- **Conventions.** Text is UTF-8, paths included. A call that can fail returns a `cb_status`, and `cb_last_error()` says what failed,
  on which input, and what to do. Records and strings point into the handle that gave them and live until it is closed. An options
  struct starts with its own `struct_size`. A long call takes a `cb_work`: an optional progress callback and `cb_cancel` token.

## A tour of the API

The [reference](reference/README.md) is made from the headers' comments: a page for every header and function with its prototype,
parameters, errors, ownership, thread safety, first version, and the samples and tests that call it. Every function is named
`cb_<noun>_<verb>`.

| Header | What it does |
|---|---|
| [`cb.h`](reference/cb_h.md) | Version, start and stop, errors, strings, cancelling |
| [`binary.h`](reference/binary_h.md) | Open any file CodeBreaker reads |
| [`disasm.h`](reference/disasm_h.md) | The instructions of any processor that has a description |
| [`decompile.h`](reference/decompile_h.md) | A function or a module as C |
| [`judge.h`](reference/judge_h.md) | Whether the rebuilt functions behave as the original's |
| [`l2.h`](reference/l2_h.md) | L2, the one intermediate form, as a tree to walk |
| [`translate.h`](reference/translate_h.md) | One language to another through L2, proved by running both |
| [`emulate.h`](reference/emulate_h.md) | A CPU from its description |
| [`version.h`](reference/version_h.md) | The SDK's version, as macros only |
| [`cb.hpp`](reference/cb_hpp.md) | C++20 wrappers for all of the above |

One processor description (a SLEIGH `.sla`) serves the disassembler, the decompiler and the emulator, so a new processor is added
once and works in all three. `cb_binary_arch` names the processor a file's code is for, and `cb_disasm` takes the same name.

## The rules

A small public API needs single engines behind it, so these rules cover the whole code base, not only the SDK. Code and tests cite
them by number, so the numbers stay.

1. **One concept, one owner.** Each idea (a binary, a function, an L2 node, a CPU, a verdict) has exactly one type and one area. A
   second copy is a bug.
2. **Areas have a public face.** An area's headers are public unless marked private: under a `detail/` or `internal/` folder, or named
   `*_internal`, `*_impl`, `*_private` or `*_detail`. A private header is included only from its own area; what another area needs is
   made public. `app.layers` enforces this with no exceptions.
3. **Layers point one way.** An include that points up is a build error. The test `app.layers` reads every `#include`,
   and `tools/Scripts/src/sdk/layer_baseline.txt` lists the upward includes still allowed; it is empty. The layers, lowest first:

   | Layer | Areas |
   |---:|---|
   | 0 | `core`, `base` |
   | 1 | `formats`, `platforms`, `l2` (the typed tree and documents inside `translate/`), `toolchain`, `symbols`, `store`, `knowledge`, `jobs` |
   | 2 | `decompile`, `emulate`, `analyze`, `invert`, `exact`, `coverage`, `compare` |
   | 3 | `translate`, `source`, `build`, `naming`, `dotnet`, `java`, `xna`, `recompile`, `port`, `verify` |
   | 4 | `engine`, `files` |
   | 5 | `app`, `ui`, `sdk` |

   An area not in the table (such as `xbox360` or `third_party`) is not checked.

   Test harnesses (`*_main.cpp`) and test-image helpers (`*_test_image.hpp`) count as tests and sit above every layer.
4. **Data, not code, where it's data.** Tables (NIDs, opcodes, formats, compiler versions, platform descriptions) live in `config/`
   as text and are embedded at build time.
5. **Every public function has** a reference entry (what it does, parameters, ownership, errors, thread safety, since-version), a
   sample or a test that calls it, and a stable name in one style, `cb_<noun>_<verb>`. The `sdk.reference` tests fail when a
   function has no comment or no caller.
6. **Fast by default.** No API forces a copy, a JSON hop or a re-parse. Handles point into the engine's own structures. Long work
   reports progress and can be cancelled.
7. **Errors say what to do.** Each `cb_status` comes with a message naming the input and the next step.

The whole system is described in [the architecture](../design/architecture.md).

## Versioning and proof

The version is `CB_SDK_VERSION` in `include/cb/version.h` (0.3.0), and `cb_version()` gives the loaded library's. It follows semantic
versioning: a minor release only adds, and a major release may remove, with the reference saying what moved.

- Before 1.0 a minor release may still change what an earlier 0.x had, so the CMake package accepts only the same minor version
  (`find_package(CodeBreaker 0.3)`).
- A program should compare `CB_SDK_VERSION` with `cb_version()`: the same major version and a minor at least the headers' is
  compatible.

What keeps these promises:

- **The gate builds every sample against the installed SDK** and compares it with the recorded output in `tools/tests/sdk/golden`
  (`tools\Scripts\src\gate.cmd`; `--no-sdk` skips it).
- **The reference cannot go stale.** `sdk.reference.is_current` fails when `docs/sdk/reference` differs from what the headers say.
  Never edit those pages by hand: regenerate them with `tools\Scripts\src\sdk\reference.cmd`, or run the test with
  `CB_SDK_REFERENCE_UPDATE=1`.
- **A name check.** `sdk.abi.no_name_of_a_release_is_gone` fails when a name in `tools/Scripts/src/sdk/abi_baseline.txt` has left the
  headers, or an exported function is missing from it. It has a section per SDK version (see
  [releasing](../development/releasing.md)). It checks names, not signatures.
- **The layering tests** (`app.layers.*`, rules 2 and 3).
- **Speed.** The SDK may not add measurable cost. `cb_sdk_bench <checkout> <state>` (built on request) times each call against the
  internal call it wraps. The rows added for 0.2 were within the machine's noise (2026-11-29).

## Status

SDK 0.3.0.

- `cb_function_decompile` writes C only (`language` is NULL or `"c"`), through the native decompiler, which runs as a program of its
  own: a stop request is seen when its current run ends.
- `cb_l2_open_function` lifts functions of 32-bit x86 PE files only.
- `cb_binary_analyze` finds functions in 32-bit x86 PE and NE files, not in LE, DOS or x64 PE files. An LE's resources are not read.
- The judge needs the lane's toolchain (for Win32 nothing more, but with `CB_OWN_FRONT=0` OpenWatcom, found through `CB_OPENWATCOM`). Judge and decompile calls run one at a
  time in a process.
- Only the Release DLL on Windows is built and tested. A Linux version script exists but is not tested.

To see which areas of the code include which (it writes under `work/sdk-inventory/`):

```powershell
python tools/Scripts/src/sdk/inventory.py
python tools/Scripts/src/sdk/report.py
```

### What is planned

Not started:

- `format.h` and `lane.h`, with samples `NewFileFormat` and `NewCpu`: register a `.fmt` file-format description or a platform
  description at run time.
- `build.h`: compile and link authored source with a lane's toolchain.
- MCP tools for the SDK (`cb_lookup`, `cb_examples`, `cb_verify`).
- A runtime SDK for converted programs (object model, `JArray`, `GL11`/`Gpu`, the graphics layers in `config/java/platform`).
- SDK 1.0, with the `codebreaker` program itself a client of the SDK where that is no slower.
