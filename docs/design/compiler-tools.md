[Documentation](../README.md) / Design

# Compiler tools

CodeBreaker assembles, compiles and links x86 programs with engines inside `codebreaker.exe`: x86asm, x86cc and x86link. This
page says what each one is, where its source came from, how it is proved, the rules that still apply to it, and its limits. It
also covers compiling a function held as L2 (the shared program tree, [L2](l2.md)) through x86cc.

## At a glance

| Engine | Job | Proof | Biggest limit |
|---|---|---|---|
| x86asm | Assemble x86 (NASM 3.02 with a MASM mode) | 6,470 captured NASM runs give the same bytes | Its proof corpora are local files outside the repository |
| x86link | Link MZ, NE, PE and LE (OpenWatcom's `wlink`) | 47 captured links and 1,930 directive cases match `wlink.exe` | Windows only for now |
| x86cc | Compile C, 16- and 32-bit (OpenWatcom's `wcc`, `wcc386`) | 176 captured compiles match the real compilers | Still OpenWatcom's code, not CodeBreaker modules; Windows only for now |
| Compile from L2 | Give x86cc a function held as L2 | Same objects as the C text path, 0 different | Nothing uses it by default, and it is not faster yet |

**Jump to:** [The three engines](#the-three-engines) · [x86asm](#x86asm-the-assembler) · [x86link](#x86link-the-linker) · [x86cc](#x86cc-the-c-compilers) · [Compiling from L2](#compiling-from-l2) · [Limits](#limits)

## The three engines

All three copy a tool whose behaviour was already the standard for CodeBreaker's output. The builds are compared byte for byte
with the original programs they rebuild, so "a valid program" is not enough: the engine has to make every choice the old tool made.

| Engine | What it is | Where its source came from | Licence of that source | Proof |
|---|---|---|---|---|
| x86asm | An x86 assembler: NASM 3.02 with a MASM-compatible mode | A C++ port of NASM's files, one module per NASM file | NASM's, BSD-2-Clause | 6,470 captured NASM runs give the same bytes |
| x86link | OpenWatcom's `wlink`, MZ, NE, PE and LE output | OpenWatcom's own `wlink` source, then made typed C++ | Sybase Open Watcom Public License 1.0 | 47 captured links and 1,930 directive cases the same as `wlink.exe` |
| x86cc | OpenWatcom's `wcc` (16-bit) and `wcc386` (32-bit) | OpenWatcom's own source, built as libraries | Sybase Open Watcom Public License 1.0 | 176 captured compiles the same as the real compilers |

All three run inside the program, with no process of their own. A run's state is one object.

- **x86asm** runs wholly in memory, and several runs can go at once.
- **x86cc and x86link** work in a folder and take one shared lock on the process's working folder, so their runs go one at a time.

The OpenWatcom source is CodeBreaker's fork of OpenWatcom v2, checked out at `toolchains/openwatcom` (branch `codebreaker`). That
folder is not part of the repository or the download. The licence texts are `subsystems/Toolchain/src/x86asm/LICENSE.txt` (NASM's),
`subsystems/Build/src/build/x86cc/LICENSE.txt` and `subsystems/Build/src/build/x86link/LICENSE.txt`.

Three commands reach them from the command line:

```powershell
codebreaker nasm <NASM's arguments>
codebreaker compile SOURCE.c [--target i86|i386]
codebreaker link <wlink's arguments>
```

Any other caller that names `wlink`, `wcc` or `wcc386` is answered in-process. `CB_WLINK=exe` and `CB_WCC=exe` start the real
programs instead.

## x86asm: the assembler

x86asm is `subsystems/Toolchain/src/x86asm`. It replaced the separate `nasm.exe` (the `native/nasm` fork and the `nasm` setting), which
CodeBreaker used to start as a child process. Both are deleted, and no code starts a separate NASM.

### What "done" meant

For every input, the same bytes out as NASM 3.02 with CodeBreaker's MASM mode: the same object or image, the same errors refused.

The writers spell an instruction as a mnemonic only where NASM's encoding is the original's bytes. So the engine makes every choice
NASM makes: shortest form, operand-size and ModRM choices, the multi-pass sizing of jumps, the order of records in an OMF or COFF
object.

### How it is built

NASM's seams are kept, as C++ modules, each a port of NASM's file of the same job, with NASM's behaviour and message texts. It is
not a re-imagining.

| Module | NASM source it ports | Job |
|---|---|---|
| `types`, `assembly` | `nasm.h`, `insns.h`, `labels.h`; the globals of `nasm.c` and `error.c` | Tokens, operands, the instruction; `Assembly`, all state of one run |
| `scan`, `eval`, `labels`, `floats`, `strfunc`, `quote` | `stdscan.c`, `eval.c`, `labels.c`, `floats.c` and others | Tokens and expressions |
| `insns` (with a generated table), `encode` | `insns.dat`, `regs.dat`, `assemble.c` | The instruction and register tables; the size and bytes of an instruction |
| `parse`, `preproc`, `directives` | `parser.c`, `preproc.c`, `directiv.c` | One line into an instruction; the preprocessor and MASM mode; directives |
| `format_bin`, `format_obj`, `format_coff` | `outbin.c`, `outobj.c`, `outcoff.c` | The three output formats CodeBreaker uses |
| `listing`, `driver` | `listing.c`, `nasm.c` | `-l` listings; the pass loop and command line |

### Rules

1. No global or static mutable state. Two assemblies run at once in one process without touching each other.
2. No `exit()` or `abort()`. A fatal error is an exception (`AsmError`); errors and warnings are collected with NASM's exact text
   and line.
3. No files unless asked. The API is in memory: a `Request` (arguments, the files the run may read) returns a `Result` (the files
   it wrote, the diagnostics, the exit code). `%include` reads through a callback.
4. The command line works too: `codebreaker nasm` behaves as `nasm.exe` did, for people and tests.
5. Each module has a `*_test.cpp` in test area `x86asm`. The differential test is the acceptance.

### Proof

A case that differs is a bug in x86asm; nothing is ever "close enough". Three sets of cases are used.

- **The capture corpus.** Every NASM run CodeBreaker made while the real `nasm.exe` still existed, saved with its source, options
  and the reference's output, exit code and messages. It has 6,470 cases (the PE, NE, LE, x64 and WonderSwan writers' flat images,
  the boot floppy, the Win16 idioms, the VxD sources).
- **The instruction cases.** About 15,000 encodings (`encode_cases.inc`, `encode_masm_cases.inc`).
- **NASM's own MASM-mode tests.** 85 fixtures and their golden bytes in `subsystems/Build/tests/testdata/masm`.

x86asm reproduces all 6,470 captured cases byte for byte; the COFF header's time stamp is set aside. They can no longer be
captured, because `nasm.exe` is gone, so they are the record x86asm is held to.

The corpus lives in `test-inputs/x86asm/` (not in the repository):

- `gate/` (234 cases) is replayed by test `build.x86asm.corpus_replays_like_nasm` wherever it exists.
- `masm/` (6,236 cases) is replayed when the environment variable `CB_X86ASM_CORPUS` names it.

### Phases

All done. The types, scanner, expressions and labels; the tables and the encoder for 16, 32 and 64 bits; the parser,
directives, driver and `bin` format (the flat-image writers and the floppy); the preprocessor, MASM mode and the `obj` and `coff`
formats (the Win16 idioms and VxD builds); and the removal of `native/nasm`, the setting and every child-process path.

The Python scripts that made the generated tables once (`gen_insns_table.py` and others) cannot run again (their NASM
inputs are gone); they are kept at tag v3.0.0 in `docs/history/x86asm-generators`.

## x86link: the linker

x86link is `subsystems/Build/src/build/x86link`. It replaced `wlink`, which CodeBreaker started as a child process from about fifteen places
(the build driver, the module builds, flat thunks, the lane kit, the VxD and DOS writers). Those callers now link in memory.

### What it links

| Output | `system` or `format` | Inputs |
|---|---|---|
| DOS MZ `.exe`, `.com` | `format dos`, `format dos com` | OMF from `wcc` and `wasm`, OpenWatcom's 16-bit C library |
| Win16 NE `.exe`, `.dll` | `system windows`, `system windows dll` | OMF, import libraries, `export` and `import` directives, resources from `wrc` |
| Win32 PE `.exe`, `.dll` | `system nt`, `system nt_dll`, `format windows nt` | OMF from `wcc386`, import libraries |
| VxD LE | `format windows vxd [virtdevice]` | OMF from `wasm` |

The engine also covers the other `system` blocks of `wlink.lnk` (26 formats); the directive corpus below exercises all of them.

### The route, decided 2026-11-20

1. OpenWatcom's own `wlink` source (the fork's `bld/wl` and the support libraries it needs) was compiled into the program and
   called in-process through the entry point OpenWatcom already has for its IDE DLL.
2. That made x86link identical to `wlink` by construction, and the corpus replay proved it.
3. Then it was refactored module by module, each step proved identical on the corpus before it landed.

Nothing was rewritten from scratch first. The same route was taken for x86cc.

### The modules

They live in `subsystems/Build/src/build/x86link/`; each ports `wlink`'s files of the same job.

| Module | Job |
|---|---|
| `link` | `Link`: all state of one link, and the types of objects, symbols, segments and formats |
| `base` | Memory, carvers, virtual memory, hash and string tables, rings, the file layer |
| `messages` | The messages, compiled in (`msgtable.cpp`) |
| `directives` | The directive language and `system` blocks |
| `objects` | Reading OMF and ORL (COFF, ELF) objects and libraries |
| `symbols` | The symbol table, the two passes, library search, communal data, imports and exports |
| `layout` | Segment and group placement, classes and their order, overlays, addresses |
| `fixups` | Applying fixups, the relocations each format keeps |
| `debuginfo` | Watcom, CodeView, HLL and DWARF debugging information |
| `formats` | The output file and each executable format (DOS, OS/2 NE and LX, flat LE, PE, Novell, Phar Lap, QNX, ELF, raw, RDOS) |
| `map` | `option map` |
| `driver` | The passes, and the IDE entry the program calls (`x86link.cpp`) |
| `support` | OpenWatcom's `orl`, `wres`, `dwarf`, `rc`, `watcom` libraries and the demangler |

### Rules

1. No global or static mutable state. All of `wlink`'s globals are members of the `Link` of one run, made new at each run's
   start, and nothing holds the `Link` globally (phase 5d). The entry point still takes a lock, because a link works in the
   process's current folder: links run one at a time, each in its own folder.
2. No `exit()`: a failed link gives the caller `wlink`'s messages and exit code.
3. Idiomatic typed C++: `std::string` and `std::string_view` for text, containers, `enum class` flags, files and memory under
   RAII, errors returned instead of `longjmp`.
4. The corpus replay is the acceptance, and each module has `*_test.cpp` in area `x86link`.

The entry is `x86link::link(args, folder, environment)`, which returns the exit code and what `wlink` would print to standard
output and error. The original design also asked for links from memory (inputs through a callback) and a typed error; neither was
built.

### Proof

With `CB_WLINK_CAPTURE=<folder>` set (`subsystems/Build/src/capture.cpp`), every `wlink` run saves what it needs to be replayed:

- its arguments and its link scripts;
- every object and library it reads (found as `wlink` finds them), and the environment it reads;
- its messages, its exit code and what it wrote.

Inputs are kept once, by content. There are two corpora, and the in-process linker is the same as `wlink.exe` on both:

- **The gate corpus** (`test-inputs/x86link/gate`): 47 replayable captured links from a gate run (2026-11-20). It is not on every
  computer, and the test is skipped where it is absent.
- **The directive corpus** (`test-inputs/x86link/directives`): 1,930 links that exercise every `system` of `wlink.lnk`, all 26
  formats, and every option and directive of `wlink`'s grammar, each linked once by OpenWatcom's own `wlink.exe`.

Test `x86link.replay.the_directive_corpus_is_the_same_but_the_known_cases` fails on any case that differs and is not listed in
`testdata/directives_known.txt`. Since 2026-11-20 every case links the same; the list holds only the two cases whose
recorded output was lost on 2026-12-03.

### Phases

All done by 2026-11-21.

1. The capture hook and the replay harness.
2. `wlink`'s C source as a library in the one build, run through its IDE entry: 47 of 47 replayable links identical.
3. Every caller on the in-process linker. `process::run` asks an in-process hook first, so no caller changed.
4. The refactoring. 4a: every file compiled as C++20. 4b: real typed C++, in seven waves, each proved on both corpora: the
   directive language first (13 files, 9,616 lines, now about 6,500), then all 64 files of `wl` and the support libraries, then the
   82 globals of a link's state into one `Link` (wave 7).
5. The modules into their folders (5a), `Link&` passed to every function that uses it (5b, 1,177 functions), callbacks taking
   callables (5c), and the last global gone (5d).

### Bugs found and fixed on the way

Each is a place where the in-process linker differed from `wlink.exe` or could fail:

- The map's "Stub file" was read through the wrong member of a union.
- The import library's temporary file was left behind when a link failed.
- State was kept from an earlier link (CodeView's directory position, ELF's program-header count, RDOS's sizes).
- The TOC's hash key read stack bytes.
- Each link printed its banner only once per process.

Two bugs of `wlink.exe` itself were found: `debug watcom` (every format) and `option incremental` (11 formats) crash it. The typed
linker is meant to report them as errors; whether it does is not recorded.

Two behaviours changed on purpose: every command source is read whole (the line-by-line reading of command files over 64 KB is
gone), and a link given no command reads an empty one (`wlink` read the host process's command line).

## x86cc: the C compilers

x86cc is `subsystems/Build/src/build/x86cc`: OpenWatcom's `wcc386` (32-bit flat code) and `wcc` (16-bit segmented code), built from their own
source as the libraries `cb_wcc_386` and `cb_wcc_i86` and run in-process. The compiler's every global is renamed per target
(`cbnames.h`, written at configure time from `generated/common/cbnames.txt`), so both compilers and the linker live in one program.

A compile behaves as the program does for the same arguments in the same working folder: the same object file and messages, and
exit code 0 or 1. Windows only for now. `x86cc::compile(target, args, folder)` is the entry; `x86cc::install()` makes
`process::run` answer `wcc` and `wcc386` in-process.

### What a compile does

A compile has four parts, each with its own run state: the front end (scanner, preprocessor, declarations, expressions,
statements, pragmas), the code generator, the inline assembler and the runtime support. Between the scanner and the object are
three representations:

#### 1. The front end's tree

The parser does not build a syntax tree and then type it. It calls semantic actions as it reads (`AddOp`, `BinOp`, `CnvOp`, ...),
and each statement becomes a typed expression tree appended to the function's list.

Usual arithmetic conversions, implicit casts and constant folding are done here. So are the symbol weights the register
allocator later reads (a use inside a loop counts 16 times more).

#### 2. The cg interface

`front/output/cgen.cpp` walks those lists and calls the code generator through OpenWatcom's real middle. Its C, C++ and FORTRAN
front ends all drive the same code generator through these calls (`CGProcDecl`, `CGBinary`, `CGCall`, ...).

The generator asks the front end back through callbacks (`FEName`, `FEAuxInfo` for calling conventions and pragmas, ...).

#### 3. The code generator's instructions

It lowers each routine into blocks of instructions and runs its passes: common subexpressions, propagation, loop optimizations
under `-ol`, register allocation, scheduling under `-or`, the peephole optimizer. The x86 encoder then writes OMF.

### Proof

The proof is the capture corpus, `test-inputs/x86cc/gate`: 176 captured compiles, each replayed in-process and compared with the
recorded object, messages and exit code (test `x86cc.replay.every_captured_compile_is_the_same_in_process`; 176 of 176 on
2026-11-28).

An options corpus (`test-inputs/x86cc/options`, 2,967 compiles) was 2,741 the same on that date; the other 226 differ only by
their scratch path. x86cc has not been refactored into CodeBreaker modules the way x86link was.

### `__near32`: 32-bit pointers in 16-bit code

CodeBreaker's own addition to the 16-bit compiler. `T __near32 *p` is a 4-byte pointer: a 32-bit offset in DS. Windows 95's USER
was compiled with such pointers (its window structures sit past 64 KB of its data segment), and OpenWatcom had no word for them.

- A read or write of 1, 2 or 4 bytes is a burst of inline code (`front/pragma/pdefni86.h`: `.read32_2`, `.write32_4`, ...); the
  generator holds the address as a 32-bit number in register pairs. Only the high half of EDX is used beyond the 16-bit registers.
- Indexes and differences are 32-bit. To another kind of pointer goes the offset's low half (in DS), from one its offset.
- A structure, bit field, floating number or 8-byte value through one is error E1081: no burst carries it.
- Tests: `build.near32`. Code without the keyword compiles as before.

## Compiling from L2

This is item 6 of [One engine per job](engines.md): one optimizer and code generator under every language, from L2 down, with
x86cc the first back end. OpenWatcom's generator would then serve the 16- and 32-bit targets.

x64 stays with MSVC and `ml64`, reached through C text (the 2026-11-26 exception: OpenWatcom has no Win64 code generator).
Nothing uses the L2 path by default.

### What runs on L2

Nothing yet. After the cg interface everything is machine work and stays in the generator. The front end's passes are language
rules (C's conversions, C's folding), so they stay where C's meaning is applied.

A pass moves up to L2 only when a second back end needs it, and only when moving it is proved: the front end's copy switched off
and L2's switched on give the same objects on the corpus. Likely candidates, in order: constant folding with L2's stated rules,
pruning unreferenced functions, tail-call marking, inlining decisions.

### Two seams

A seam is a place where L2 enters the compiler.

**Seam 1, the front end's semantic actions (built).** L2 is lowered into the front end's tree by calling the same actions the
parser calls, in the same order, from the typed tree instead of from tokens.

- **The interface** is `x86cc::BodyBuilder` (`build/x86cc/l2body.hpp`), which knows neither OpenWatcom's types nor
  `translate::ir`. The front end implements it (`front/stmt/cstmt.cpp`, `L2Statement`) and the L2 side drives it (`build/l2cc`).
- **How a compile runs.** It is a normal compile of a C unit whose function bodies are empty (`int add(int a, int b) {}`).
  Declarations go through the declaration parser as text. Where the parser reaches a body L2 gives, the builder's walk of the tree
  replaces `Statement`.
- **Why the objects match.** From the front end's tree down nothing changes, so an L2 function whose tree matches the C text gives
  the same object by construction.
- **Why it is the strongest proof.** Identical objects are reachable only if every detail the C parser applies (conversions,
  folding, symbol weights, label numbering) is applied by the same code.

**Seam 2, the cg interface (later).** L2 is lowered straight into the cg calls, with the front-end callbacks answered from L2's
symbols and types. This is for L2 that did not come from C: a Java, C# or Python program compiled natively, where L2's own rules
(Java's wrapping `int`, C#'s checked arithmetic) are in the tree. Its proof is behaviour, by the equivalence judges.

The readable source CodeBreaker hands over stays C text. The text path keeps proving the deliverable compiles. The L2 path is proved
to give the same object, so either proves the other.

### Targets

1. First `wcc386`, 32-bit flat (Win32, Win95 PE, DOS extenders).
2. Then `wcc`, 16-bit (Win16 NE, DOS), the same front end source: near, far and huge pointers come from L2's `PtrType::space` and
   `SegmentRef`.
3. Then x64 through C text, as today.

### The proof, in order

1. **Identical objects (seam 1):** every function of a corpus compiled both ways in the same folder, from a file of the same name
   and time, with the same switches. The report counts functions the same, declined (a construct not lowered yet: the text path is
   used) and different (a bug, never accepted).
2. **Identical behaviour where objects differ on purpose:** the per-function equivalence judge on the Unicorn oracle, and at
   milestones the MINI.CAB boot to Setup.
3. **Nothing else moves:** `x86cc.replay` stays 176 of 176.
4. **Never slower:** compile time both ways, reported at each step.

### Steps and state

As of 2026-11-29; the tests are `build.l2cc.*`.

| Step | What | State |
|---|---|---|
| 1 | The plan | Done |
| 2 | The first slice: names, integer literals, the binary operators, `return` | Done: the same object on `wcc386` and `wcc` |
| 3 | Statements: locals, assignments, `if`, loops, `switch`, `goto` | Done |
| 4 | Expressions: calls, casts, unary operators, pointers, fields, `&&`, logical or, the comma | Done |
| 5 | The corpus harness on lz32 and lzexpand | Done |
| 6 | `wcc` 16-bit: far and near pointers, segments | Partly: one 16-bit function is tested; the 16-bit corpus is counted in step 5 |
| 7 | Declarations from the tree, so no text is scanned | Not started |
| 8 | Seam 2 | Not started |
| 9 | The build lanes compile through L2 by default | Not started |

Later work also handed the C back end's marks to the lowering, so a function the module's 16-bit passes rewrote can be built from
the tree plus the text those passes gave its nodes. Casts' types are made from the tree where the front end can, and a helper macro
the decompiler writes (`CONCAT22` and the like) is lowered as the expression it stands for.

### Latest results

- **The decompiler's L2 documents** (test `build.l2cc.corpus_lz32_and_lzexpand`, 2026-11-28): lz32.dll, 87 of 93 functions give
  the same object, 0 different (6 do not compile through the text path either). lzexpand.dll, 22 of 46 the same, 0 different (24 do
  not compile through the text path).
- **The real build path** (`CB_L2CC_MEASURE=1`, 2026-11-29), where a module build compiles each function a second time through L2:
  lzexpand 43 of 46 the same, 0 different, 3 rewritten by the module's passes. lz32 37 of 39 the same, 0 different, 2 rewritten by
  the build's text passes.
- **The images** are the same measured or not (lzexpand byte for byte; lz32 but for the time stamps two builds always differ in).
- **Speed:** the L2 way is not faster yet. It writes and scans the definition and builds the body: 10 to 40% slower on the real
  path (lzexpand's 43 functions in 411 ms against 363 ms; a shared machine, so noisy).

## Limits

- x86link and x86cc are Windows only for now (x86link's file layer is Win32), and `available()` is false elsewhere. x86asm has no
  such stated limit; whether it has been built on another system is not recorded.
- x86asm's proof corpora are local files outside the repository. Without `test-inputs/x86asm/` the replay prints that it was not
  run. `nasm.exe` is gone, so the cases cannot be captured again.
- `wasm`, OpenWatcom's assembler, is still started by the DOS, VxD and Win16 builds. Its MASM dialect largely overlaps x86asm's MASM
  mode, so it could be replaced after the proof for those sources, but this is not started.
- x86cc is still OpenWatcom's code, renamed per target, not CodeBreaker modules. A different C compiler of CodeBreaker's own, over L2
  with its own back end, was an option and was not taken: it would change the bytes of every build, and the proof would become
  "behaves the same" instead of "same bytes".
- The L2 compile declines a construct it cannot lower (a macro it does not read: `?:`, `sizeof`, `#`, strings) and uses the text
  path. Line numbers (`-d1` and up) are not lowered.
- Open in the L2 compile: `sub_7_01E0` and `sub_11_00D8` of lzexpand (the module's passes), the build's own text passes on the tree
  (calls by address named, function-pointer stores, the unspecified AX result, 32-bit relocations), and making the commonest
  handed texts real tree nodes.

The full record, as of 3.0.0: [X86ASM_DESIGN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/X86ASM_DESIGN.md),
[X86LINK_DESIGN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/X86LINK_DESIGN.md) and
[L2_COMPILER.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/L2_COMPILER.md).
