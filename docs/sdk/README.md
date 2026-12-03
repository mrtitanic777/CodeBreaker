[Documentation](../README.md) / SDK

# The CodeBreaker SDK

The SDK is CodeBreaker as a library: a small, stable, documented C interface over its engines, with samples and a generated
reference. A program of your own can open a binary, disassemble, decompile, judge, emulate or translate through
`#include <cb/...>` and one DLL, without knowing how the source tree is laid out.

## At a glance

| Question | Answer |
|---|---|
| The version | **0.3.0**. Before 1.0 a minor release may still change what an earlier 0.x had |
| What it is | A C interface (`include/cb`) over one DLL, `cbsdk.dll`, with C++ wrappers in `cb.hpp` |
| What it offers | 80 functions, all named `cb_<noun>_<verb>`: open, disassemble, decompile, judge, emulate, translate |
| How you get it | Build it once from the download: it holds headers, samples and source, not a built `cbsdk.dll` |
| The second job | Its [rules](#the-rules) apply to the whole code base, and tests enforce them |
| The biggest limit | Decompiling writes C only, and L2 lifting and analysis cover limited file kinds (see [Status](#status)) |

**Jump to:** [What it is](#what-it-is) · [Getting started](#getting-started) · [A tour of the API](#a-tour-of-the-api) ·
[The rules](#the-rules) · [Versioning and proof](#versioning-and-proof) · [Status](#status) · [What's next](#whats-next)

A public API can only be small if the engines behind it are single, so the SDK also keeps the code base clean. The
[rules](#the-rules) below apply to the whole code base, and tests enforce them.

## What it is

This is how the pieces stack:

```mermaid
flowchart TB
  P["Your program<br/>(include/cb, cbsdk.lib)"] --> D["cbsdk.dll<br/>exports only the cb_* functions"]
  D --> S["src/sdk: a thin layer"]
  S --> E["the engines under src/<br/>formats, decompile, emulate, translate, verify ..."]
```

- **A C interface underneath, C++ on top.** The headers in `include/cb` are plain C: opaque handles (`cb_binary*`,
  `cb_function*`, `cb_l2_doc*`), `cb_status` results, records that point into the library's own structures, and `cb_string` values
  that the caller frees with one function.
  - Any language that calls C can use it; `samples/FromPython` does, with `ctypes`.
  - `cb.hpp` adds RAII handles, `std::string_view`, `std::span` and exceptions to C++ callers, and nothing else.
- **One DLL, one version.** `cbsdk.dll` exports only the `cb_*` functions the headers declare. The list is read from the headers
  at configure time, so a header and the DLL cannot disagree.
- **Everything else is internal.** The areas under `src/` keep their own headers; `src/sdk` is a thin layer over them, and the test
  `sdk.includes.only_public_faces` keeps it from reaching into anything but an engine's public face.
- **Plain conventions.**
  - Text is UTF-8, paths included.
  - A call that can fail returns a `cb_status`, and `cb_last_error()` says in plain words what failed, on which input, and what to
    do.
  - Records and strings point into the handle that gave them and live until it is closed.
  - An options struct starts with its own `struct_size`, so a later library can tell what an older program passed.
  - A call that may take long takes a `cb_work`: a progress callback and a `cb_cancel` token, both optional.

## Getting started

You need what building CodeBreaker needs (see the [README](../../README.md)): 64-bit Windows, CMake 3.20 or newer, Ninja and
Visual Studio. The download holds the SDK's headers, samples and source, but not a built `cbsdk.dll`, so you build it once.

1. Build CodeBreaker, then the SDK's library, and install it:

   ```powershell
   cmake --build build --target cbsdk
   cmake --install build --component sdk --prefix build\sdk
   ```

   The prefix gets:
   - `bin\` (`cbsdk.dll`, `decompiler.exe`, the engine DLLs);
   - `include\cb`;
   - `lib\` (the import library);
   - `lib\cmake\CodeBreaker` (for `find_package`);
   - `share\codebreaker` (the data root: `config\` and the processors' descriptions);
   - `share\doc\codebreaker\reference`.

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
- `cb_module_judge` builds with the module's lane toolchain. For Win32 that is OpenWatcom, which an installed SDK finds only
  through `CB_OPENWATCOM`.
- Translating needs the tools of its path (`cb_translate_path_list` names them: Python and a C++17 compiler for Python to C++17).
- A missing tool gives `CB_ERROR_NOT_FOUND`, and the message names it.

### The samples

`samples/` has one small program per feature, each built against the installed SDK and sharing a small
[framework](../../samples/framework/) (arguments, starting the SDK, errors, `--time`). `tools\sdk\samples.cmd` installs the SDK,
builds all of them and compares each output with `tests/sdk/golden`. The download leaves out the tests and their data, so
there you run the samples by hand.

| Sample | Language | Shows |
|---|---|---|
| [HelloBinary](../../samples/HelloBinary/) | C | Open a file: format, processor, sections, imports, exports, resources, symbols, functions |
| [HelloDecompile](../../samples/HelloDecompile/) | C++ | One function, or a whole module, as C |
| [DisasmAnyCpu](../../samples/DisasmAnyCpu/) | C | One disassembler for every described processor |
| [Emulate](../../samples/Emulate/) | C | Load, step and run a program on any described processor; registers, memory, trace, watched writes |
| [WalkL2](../../samples/WalkL2/) | C++ | A decompiled function, or any L2 document, walked as a tree and written back as JSON |
| [Translate](../../samples/Translate/) | C | Python to C++17 through L2, proved by running both |
| [JudgeTwoBuilds](../../samples/JudgeTwoBuilds/) | C | The original beside the rebuilt functions in the emulator: the module's tally and each verdict |
| [FromPython](../../samples/FromPython/) | Python | The C interface from `ctypes` (not built; the gate runs it) |

## A tour of the API

The [reference](reference/README.md) has a page for every header and every function, made from the headers' comments: the
prototype, parameters, errors, ownership, thread safety, the version it appeared in, and the samples and tests that call it.
There are 80 functions, all named `cb_<noun>_<verb>`.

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
| [`cb.hpp`](reference/cb_hpp.md) | C++20 wrappers for all of the above |

<details>
<summary>The main calls of each header (9 headers)</summary>

| Header | Main calls |
|---|---|
| `cb.h` | `cb_init`, `cb_shutdown`, `cb_last_error`, `cb_version`, `cb_string_free`, `cb_cancel_*`, `cb_work` |
| `binary.h` | `cb_binary_open`, `cb_binary_open_memory`, `_format`, `_arch`, `_sections`, `_imports`, `_exports`, `_resources`, `_symbols`, `_analyze`, `_function_find`, `_function_at` |
| `disasm.h` | `cb_arch_list`, `cb_arch_find`, `cb_disasm` |
| `decompile.h` | `cb_function_decompile`, `cb_module_decompile`, `cb_decompiler_check` |
| `judge.h` | `cb_module_judge`, `cb_function_verdict` |
| `l2.h` | `cb_l2_open_function`, `cb_l2_read`, `cb_l2_write`, `cb_l2_root`, `cb_l2_node_*` |
| `translate.h` | `cb_language_list`, `cb_translate_path_list`, `cb_file_translate`, `cb_translation_*` |
| `emulate.h` | `cb_cpu_create`, `_load`, `_run`, `_step`, `_reg_get`, `_reg_set`, `_trace`, `_watch_writes` |
| `cb.hpp` | `cb::sdk::Session`, `Binary`, `Cpu`, `L2Doc` |

</details>

One processor description (a SLEIGH `.sla`) serves the disassembler, the decompiler and the emulator, so a new processor is added
once and works in all three. `cb_binary_arch` names the processor a file's code is for, and `cb_disasm` takes the same name.

## The rules

These rules are for the SDK and for the code base. Code and tests cite them by number, so the numbers stay.

1. **One concept, one owner.** Each idea (a binary, a function, an L2 node, a CPU, a verdict) has exactly one type and one area. A
   second copy is a bug.
2. **Areas have a public face.** An area's headers are its public face unless it marks them private: a header under a `detail/` or
   `internal/` folder, or named `*_internal`, `*_impl`, `*_private` or `*_detail`, is included only from its own area.
   - What another area needs is made public (a small header of its own, such as `engine/argument_sizes.hpp`), never reached
     through the private one. The `app.layers` test enforces it with no list of exceptions.
   - The headers that other areas include are, nearly all, one per component (a format's reader, a CPU, a machine), which is a
     public face already, so there is no `api/` folder: moving them would rewrite thousands of includes and gain nothing.
3. **Layers point one way.** An include that points up is a build error. The test `app.layers` reads every `#include` under `src/`,
   and `tools/sdk/layer_baseline.txt` lists the upward includes still allowed; it is empty. The layers, lowest first:

   | Layer | Areas |
   |---:|---|
   | 0 | `core`, `base` |
   | 1 | `formats`, `platforms`, `l2` (the typed tree and documents inside `translate/`), `toolchain`, `symbols`, `store`, `knowledge`, `jobs` |
   | 2 | `decompile`, `emulate`, `analyze`, `invert`, `exact`, `coverage`, `compare` |
   | 3 | `translate`, `source`, `build`, `naming`, `dotnet`, `java`, `xna`, `recompile`, `port`, `verify` |
   | 4 | `engine` |
   | 5 | `app`, `ui`, `sdk` |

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

- **The gate builds every sample against the installed SDK** (not the source tree) and runs it against 20 recorded outputs in
  `tests/sdk/golden`. A sample that rots is a failing test. It runs in `tools\gate.cmd` (skip it with `--no-sdk`).
- **The reference cannot go stale.** `sdk.reference.is_current` fails when `docs/sdk/reference` is not what the headers say.
  Regenerate it with `tools\sdk\reference.cmd`, or run the test with `CB_SDK_REFERENCE_UPDATE=1`.
- **An ABI check.** `sdk.abi.no_name_of_a_release_is_gone` fails when a name in `tools/sdk/abi_baseline.txt` has left the headers.
  - The baseline has the 43 names of 0.1 and 0.2. The 37 names added in 0.3 are not in it yet.
  - The check works only for names that are in it, not for changed signatures.
- **The layering tests** (`app.layers.*`, rules 2 and 3) run with every gate.
- **Speed.** The SDK may not add measurable cost. `cb_sdk_bench` (built on request, `cb_sdk_bench <checkout> <state>`) times each
  call against the internal call it wraps. The rows added for 0.2 were within the machine's noise (2026-11-29); the whole
  table was not measured again for this page.

## Status

2026-11-30. SDK 0.3.0, the work of 2026-11-27 to 2026-11-29. Done:

- the inventory of `src/` (phase 0);
- public faces and the layering check in the gate (phase 1);
- `include/cb` with `cbsdk.dll`, the installed layout, the reference and the first samples (phase 2, 0.1 and 0.2);
- the judge, L2, translate and emulate headers with samples 4-7 and the Python sample (phase 3, 0.3).

### What phase 0 found, which phase 1 fixed

Of 4,965 includes that crossed an area boundary, only 116 pointed upward, but they tied 22 of 27 areas into one cycle, so no area
could be built, tested or understood alone. There were four causes:

- command verbs living in low areas (they moved into `app`);
- the L2 hub sitting above the decompiler that emits it (it became layer 1);
- `platforms` being data and not a top layer;
- test helpers in product folders.

The function store and verdict vocabulary moved down into `store`, the naming pipeline split from `symbols` into `naming`, and the
toolchain drivers became `toolchain`. Upward includes went from 116 to 0 on 2026-11-27.

To measure again, run this, then `python tools/sdk/report.py`; it writes `inventory.md` and `inventory_raw.tsv` under
`work/sdk-inventory/`:

```powershell
python tools/sdk/inventory.py src work/sdk-inventory/facts.json
```

### Known limits of 0.3

- `cb_function_decompile` writes C only (`language` is NULL or `"c"`), through the native decompiler, which runs as a program of its
  own: a stop request is seen when its current run ends.
- `cb_l2_open_function` lifts functions of 32-bit x86 PE files only.
- `cb_binary_analyze` finds functions in 32-bit x86 PE files and NE files; LE, DOS and x64 PE files are not analyzed. An LE's
  resources are not read.
- The judge needs the lane's toolchain (OpenWatcom for Win32, found through `CB_OPENWATCOM`), and judge and decompile calls run one
  at a time in a process.
- A Debug `cbsdk` and a Linux build of `cbsdk` (a version script, written) were left for later on 2026-11-28: only the Release
  DLL is built and tested.

## What's next

- **`format.h` and `lane.h`, with samples 8 and 9** (`NewFileFormat`, `NewCpu`): register a `.fmt` file-format description or a
  platform description at run time, then see `HelloBinary` read the new format, or a toy CPU written as a `.sinc` disassemble,
  emulate and decompile.
  - `build.h` (compile and link authored source with a lane's toolchain) was in the first design and has not been started.
- **MCP tools for the SDK**, like those that look things up in the Xbox 360 documentation: `cb_lookup` (a function's prototype,
  doc, header and version), `cb_examples` (which samples call it) and `cb_verify` (compile a snippet against the headers and
  report misuse).
  - Beside them, a viewer for the behaviour engine's flight recorder as a timeline.
- **A runtime SDK** for converted programs (Java games and others): the object model, `JArray`, `GL11`/`Gpu` and the per-API graphics
  layers in `config/java/platform`, documented and versioned on their own, so that someone else can port converted programs to a new
  platform. It follows the same rules.
- **SDK 1.0**, and the `codebreaker` program itself rebuilt as a client of the SDK where that is no slower: the first and biggest
  sample.
- **Smaller:** stopping a native decompile at once when a `cb_cancel` token asks; analysis of LE, DOS and x64 PE files; the 0.3
  names in the ABI baseline.
