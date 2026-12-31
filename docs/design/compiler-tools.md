[Documentation](../README.md) / Design

# Compiler tools

CodeBreaker makes programs without any other compiler installed: two assemblers, two C compilers and a linker are inside its kernel, `Core.dll`.
This page says what each one is, where its source came from, how it is checked, and what it cannot do.

## At a glance

| Engine | Job | Proof | Biggest limit |
|---|---|---|---|
| x86asm | Assemble x86 (NASM 3.02 with a MASM mode) | 6,470 captured NASM runs give the same bytes | The captures are local files outside the repository |
| CodeBreaker's linker | Link MZ, COM, NE, PE and LE | 20 of 20 module builds for Windows 95 are x86link's byte for byte, time stamps and the stub's text apart; with Microsoft's switches the files are those of LINK 5.60 and 2.50 | No program it linked was run in Windows 95 yet |
| x86link | Link in place of CodeBreaker's linker, with `CB_WLINK=x86link` (OpenWatcom's `wlink`) | 47 captured links and 1,930 directive cases match `wlink.exe` | Its Linux build is compared with Windows by hand ([Linux](../guides/linux.md)) |
| masm | Assemble files in the language of Microsoft's MASM 6 (`codebreaker ml`) | The same objects as `wasm.exe` for 5,535 files that builds wrote; the same code as ML 6.13 for the driver sources it takes | It does not link |
| x86cc | Compile C, 16- and 32-bit (OpenWatcom's `wcc`, `wcc386`) | 176 captured compiles match the real compilers | Still OpenWatcom's code, not CodeBreaker modules |
| WinCompiler | Compile C and C++ of the 1990s as Visual C++ 1.52c and 2.0 do; `cl`, `link`, `lib`, `implib` and `rc` command lines | Compared with what those compilers made ([its page](../development/own-compiler.md)) | Used by module builds unless `CB_OWN_FRONT=0` is set |
| Compile from L2 | Give x86cc a function held as L2 | Same objects as the C text path, 0 different | Not used by default, and not faster |

**Jump to:** [The engines](#the-engines) · [x86asm](#x86asm-the-assembler) · [CodeBreaker's linker](#codebreakers-linker) · [x86link](#x86link-openwatcoms-linker) ·
[masm](#masm-the-assembler-for-files) · [x86cc](#x86cc-the-c-compilers) · [WinCompiler](#wincompiler) · [Compiling from L2](#compiling-from-l2) · [Limits](#limits)

## The engines

x86asm, x86link and x86cc each copy a tool whose behaviour was the standard for CodeBreaker's output. Builds are compared byte for byte with the original
programs they rebuild, so "a valid program" is not enough: the engine has to make every choice the old tool made.

| Engine | Where its source came from | Licence of that source |
|---|---|---|
| x86asm | A C++ port of NASM 3.02's files, one module per NASM file, plus CodeBreaker's MASM-compatible mode | NASM's, BSD-2-Clause (`kernel/Core.Assembler/src/x86asm/LICENSE.txt`) |
| x86link | OpenWatcom's own `wlink` source and the support libraries it uses, then made typed C++ | Sybase Open Watcom Public License 1.0 (`kernel/Core.BuildTools/src/build/x86link/LICENSE.txt`) |
| masm | CodeBreaker's own; the bytes of the instructions come from x86asm's encoder | CodeBreaker's |
| x86cc | OpenWatcom's own `wcc` and `wcc386` source, built as libraries | Sybase Open Watcom Public License 1.0 (`kernel/Core.BuildTools/src/build/x86cc/LICENSE.txt`) |

The complete source of the two OpenWatcom engines, with CodeBreaker's changes, is in their folders above; each has an
`OPEN_WATCOM.md` notice. They came from CodeBreaker's fork of OpenWatcom v2
(<https://github.com/mrtitanic777/open-watcom-v2>, branch `codebreaker`, itself from
<https://github.com/open-watcom/open-watcom-v2>). Every change is in the Git history of those folders and of the fork.

All run inside the program, with no process of their own, and a run's state is one object. x86asm runs wholly in memory and
several runs can go at once. x86cc and x86link work in a folder given to each run, and several of their runs can go at once too,
each on its own thread. Both also take files in memory: a 32-bit build, and the build each check makes, gives them its sources and
objects that way, because a virus scanner spent more time on those thousands of small files than the compiler did. `CB_BUILD_FILES=1` writes them
to the build's folder, to look at.

What a build or a check writes goes to a folder of the program's own, `<temp>/codebreaker/bodyverify` (`-2`, `-3` ... beside other running ones). It is
deleted when the program ends; what a killed program left goes when the next one starts, beside its work. With `CB_BUILD_FILES=1` the folder stays, and no
program uses it again until you delete it.

```powershell
codebreaker nasm <NASM's arguments>
codebreaker compile SOURCE.c [--target i86|i386] [wcc's arguments]
codebreaker link <wlink's arguments>
```

`codebreaker compile` makes an OMF object from C with CodeBreaker's own compiler, WinCompiler, and takes the arguments of `wcc`: `-ml`, `-zq`, `-fo=a.obj`.
Our C library's headers and those of Windows come with it, so nothing else has to be installed. An argument it does not know is an error. Calls are C's
(`-ecc`) unless `-ecd` is given; there is no register convention of Open Watcom's. With `CB_OWN_FRONT=0` it is x86cc.

`codebreaker link` takes a library from the folders of `libpath` and `LIB` first. For the C library that an object asks for, and for those of Windows, CodeBreaker's own stand in where none is there.

`codebreaker cl`, `link`, `lib`, `implib`, `ml`, `rc` and `nmake` with Microsoft's arguments are [WinCompiler's](../development/own-compiler.md#calling-it).

Any other caller that names `wlink`, `wcc` or `wcc386` is answered in-process. `CB_WLINK=exe` and `CB_WCC=exe` start the real
programs instead, and `CB_WLINK=x86link` links everything with x86link.

## x86asm: the assembler

`kernel/Core.Assembler/src/x86asm`. It replaced `nasm.exe`; no code starts a separate NASM. "Done" means: for every input the same
bytes out as NASM 3.02 with CodeBreaker's MASM mode, the same errors refused. The writers spell an instruction as a mnemonic only
where NASM's encoding is the original's bytes, so the engine makes every choice NASM makes (shortest form, operand-size and ModRM
choices, multi-pass jump sizing, record order in OMF and COFF objects).

| Module | NASM source it ports | Job |
|---|---|---|
| `types`, `assembly` | `nasm.h`, `insns.h`, `labels.h`; the globals of `nasm.c`, `error.c` | Tokens, operands, the instruction; `Assembly`, all state of a run |
| `scan`, `eval`, `labels`, `floats`, `strfunc`, `quote` | `stdscan.c`, `eval.c`, `labels.c`, `floats.c` and others | Tokens and expressions |
| `insns` (generated table), `encode` | `insns.dat`, `regs.dat`, `assemble.c` | Instruction and register tables; size and bytes |
| `parse`, `preproc`, `directives` | `parser.c`, `preproc.c`, `directiv.c` | Lines to instructions; preprocessor and MASM mode; directives |
| `format_bin`, `format_obj`, `format_coff` | `outbin.c`, `outobj.c`, `outcoff.c` | The three output formats used |
| `listing`, `driver` | `listing.c`, `nasm.c` | `-l` listings; pass loop and command line |

**Rules:**

1. No global or static mutable state.
2. No `exit()` or `abort()`: a fatal error is `AsmError`; errors and warnings are collected with NASM's exact text and line.
3. No files unless asked: a `Request` (arguments, the files the run may read) returns a `Result` (files written, diagnostics, exit
   code); `%include` reads through a callback.
4. `codebreaker nasm` behaves as `nasm.exe` did.
5. Each module has a `*_test.cpp` in test area `x86asm`; the differential test is the acceptance.

**Proof.** A case that differs is a bug. Three sets:

- **The capture corpus:** every NASM run CodeBreaker made while `nasm.exe` still existed, with its source, options, output, exit code
  and messages: 6,470 cases (the PE, NE, LE, x64 and WonderSwan writers' flat images, the boot floppy, the Win16 idioms, the VxD
  sources). x86asm reproduced all of them byte for byte, the COFF time stamp set aside. They cannot be captured again. What is left is
  `test-inputs/x86asm/gate/` (234 cases, not in the repository), replayed by `build.x86asm.corpus_replays_like_nasm` where it exists or
  where `CB_X86ASM_CORPUS` names it; the other 6,236 were deleted by mistake on 2026-12-25.
- **Instruction cases:** about 15,000 encodings (`encode_cases.inc`, `encode_masm_cases.inc`).
- **NASM's own MASM-mode tests:** 85 fixtures and golden bytes in `subsystems/Build/tests/testdata/masm`.

**For 16-bit pieces** (`subsystems/Toolchain/src/asm/own_assembler.cpp`, `codebreaker assemble FILE --target i86`): the module builds write
their pieces in MASM's words with segments, `assume`, `extrn` and `dup`. It turns those lines into what x86asm reads, asks for the encoding
that MASM and `wasm` take where two exist, and joins the two halves of a far address into one relocation. All 1,874 pieces of eight Windows
modules came out with `wasm`'s bytes and relocations. The records of the objects are not always the same: `wasm` also lists outside names
that nothing uses.

The Python scripts that once made the generated tables cannot run again (their NASM inputs are gone); they are kept at tag v3.0.0
in `docs/history/x86asm-generators`.

## CodeBreaker's linker

`kernel/Core.BuildTools/src/build/link`. It links for every caller: WinCompiler's `cl` and `link`, the build driver, module builds, flat thunks, the lane
kit, the VxD and DOS writers, `codebreaker link`. It reads `wlink`'s directives, OMF and COFF objects and libraries, and makes DOS `.exe`, `.com` and raw
files, programs and DLLs for 16-bit Windows and for Windows NT and 95, and VxD drivers. With Microsoft's switches it does as LINK 5.60 (16 bits) and LINK 2.50 (32 bits) do.

What a rebuilt module has that it had not with x86link:

| Place | Difference |
|---|---|
| The DOS stub | Other words: `This is a library for Windows NT or 95.` in place of `This is a Windows NT dynamic link library` |
| Imports, 32 bits | Sorted by name. x86link leaves two names as they came when one begins the other (`Sleep`, `SleepEx`) |
| `.com` files | `DGROUP` stands where the addresses say, also when the group is a segment of its own |
| VxD drivers from COFF objects | The headers are those of LINK 2.50; x86link's differ in 65 to 91 bytes |
| VxD drivers from OMF objects | The header is that of the 224 drivers of Windows 95: the name without blanks behind it, the export marked as shared (3), an object named after its class (`LCOD`), the number of pages to load at once, no table of resources, the pages on a multiple of 512 bytes. x86link pads the name to 8 letters, marks the export with 1 and leaves the others out |
| Resources | A `.res` file in Microsoft's layout, made by CodeBreaker's resource compiler. The layout of `wrc` without `-zm` is refused with a message that says so |
| Empty segments, 16 bits | No record and no number in the file, as with LINK 5.60; what stands in one has the number of the next |
| Moveable segments, 16 bits | Far pointers to one always go through an entry, as with LINK 4.00 and 5.20. x86link names the segment itself when nothing was said of it and it begins with an empty piece |
| Libraries | Looked for in the folder of the link, in those of `libpath` and in those of the variable `LIB`. A named one that is not there is a warning (W1008) when a name is looked for, and nothing with `optlib`, as with `wlink`. `system nt`, `nt_win`, `nt_dll`, `win32`, `win95` and `windows` bring the system's import libraries if they are there, but no folders: `wlink.lnk` is not read, so a script for Open Watcom's libraries needs `libpath` or `LIB` |
| Information for debuggers, 16 bits | One copy of each function that several objects have, and a `.DBG` file beside a `.com` |

It does not make programs for OS/2, NetWare, ELF, Phar Lap's extender, QNX, DOS/16M or RDOS, Intel HEX files, overlays, or Watcom's, DWARF's and HLL's
information for debuggers. Nothing in CodeBreaker asks for them, and a link that does ends with an error that says so. `CB_WLINK=x86link` still links them, and
everything else, with x86link (`link` then refuses `/NOE` and `/CP` for 16 bits).

A `system` name means the format and the system's import libraries, not the folders `wlink.lnk` adds; a block changed there counts only with x86link.

## x86link: OpenWatcom's linker

`kernel/Core.BuildTools/src/build/x86link`. It linked everything before CodeBreaker had its own.

| Output | `system` or `format` | Inputs |
|---|---|---|
| DOS `.exe`, `.com` | `format dos`, `format dos com` | OMF from `wcc` and `wasm`, OpenWatcom's 16-bit C library |
| Win16 NE | `system windows`, `system windows dll` | OMF, import libraries, `export`/`import`, resources from `wrc` or our own compiler |
| Win32 PE | `system nt`, `system nt_dll`, `format windows nt` | OMF from `wcc386`, import libraries |
| VxD LE | `format windows vxd [virtdevice]` | OMF from `wasm` |

It also covers the other `system` blocks of `wlink.lnk` (26 formats in all).

Its source is OpenWatcom's, made typed C++ step by step, each step checked to link the same files as before.

| Module | Job |
|---|---|
| `link` | `Link`: all state of one link; objects, symbols, segments, formats |
| `base` | Memory, carvers, virtual memory, tables, rings, files |
| `messages` | Messages, compiled in (`msgtable.cpp`) |
| `directives` | The directive language and `system` blocks |
| `objects` | OMF and ORL (COFF, ELF) objects and libraries |
| `symbols` | Symbol table, two passes, library search, communal data, imports and exports |
| `layout` | Segments, groups, classes, overlays, addresses |
| `fixups` | Fixups and relocations per format |
| `debuginfo` | Watcom, CodeView, HLL, DWARF |
| `formats` | Output file and each executable format (DOS, NE, LX, LE, PE, Novell, Phar Lap, QNX, ELF, raw, RDOS) |
| `map` | `option map` |
| `driver` | The passes and the IDE entry (`x86link.cpp`) |
| `support` | OpenWatcom's `orl`, `wres`, `dwarf`, `rc`, `watcom` libraries and the demangler |

**Rules:** no global or static mutable state (all of a link's state is the `Link` made for that run); no `exit()` (a failed link gives
`wlink`'s messages and exit code); typed C++ (`std::string`, containers, `enum class` flags, RAII, errors returned instead of
`longjmp`); each module has tests in area `x86link`. The entry is `period_link::link(args, folder, environment)` with `CB_WLINK=x86link`, returning the exit code
and `wlink`'s output. Linking from memory (inputs through a callback) and a typed error were designed and not built.

**More than `wlink`.** These work in every link, and change nothing for objects of Open Watcom's compilers:

- What Microsoft's 32-bit compilers write into their objects: `-export:` with all it can say (`name=internal,@ordinal,DATA`), `-include:`, and objects for any processor.
- An export of a definition file may name a function as the source does; the linker finds the decorated name.
- Relocations in repeated data of 16-bit objects, and imported functions whose object names another segment as their frame.
- Static functions of 16-bit objects that stand in a record of their own (`/Gy`).
- A file that ends too early, or an archive whose index is wrong, is refused with a message (E3146).

The following options make a link look like Microsoft's LINK had made it. WinCompiler's `cl` and `link` give them, and nothing else does, so other links stay byte for byte what `wlink` makes.

| Option | Bits | What it does |
|---|---|---|
| `likelink32` | 32 | Names, order and header of the sections as LINK 2.50's; data without a value in `.bss`; a jump only for imported functions that are called by their own name; exports numbered in the order of their names; C++ exports found by their plain names; a function that the program and a DLL both define keeps both, the DLL's reached through its address; a library that is not there is always an error; the list of `impfile` has a line of its own form for each export; with `format windows vxd`, the header and the objects as LINK's `/VXD` |
| `unusedcomdats` | both | Leaves out functions and data that nothing refers to, where the compiler put each apart (LINK's `/OPT:REF`). With `likelink` (16 bits) it is LINK 5.60's rule: what no object names as an external one goes. With `likelink32` a variable without a value goes too |
| `onedefinition` | 32 | Says which module had a name first when it is defined twice |
| `leaveoutlib='NAME'` | 32 | Does not take this library though an object asks for it |
| `sectionflags='NAME:HEX'` | 32 | Keeps a section of the objects apart and gives it these flags |
| `mergesection='A:B'` | 32 | Puts one section into another (LINK's `/MERGE`) |
| `firstcomdat='SYMBOL'` | 32 | This function stands before the others; given once for each, in their order (`/ORDER`) |
| `headercomment='TEXT'` | 32 | A text behind the table of sections (`/COMMENT`) |
| `noobjectexports` | 32 | The exports that objects ask for are ignored (a `.exp` file says them all) |
| `rdata` | 32 | Data that is only read gets a section of its own |
| `likelink` | 16 | Libraries' modules in the library's order, COMMON segments whole, true lengths of segments, offsets within the module written in |
| `upperexports` | 16 | Exported names in upper case, numbered as LINK numbers them |
| `entryoffsets` | 16 | An offset the object marks as the loader's (OMF location 5), or that of an entry the module asks for, goes through the entry table, as LINK 4.00 and 5.00 have it; LINK 5.60 writes it in |
| `selectorfixups`, `nofarcalls`, `nocaseexact` | 16 | Only selectors are left to the loader; far calls stay far; upper and lower case are the same |

WinCompiler gives the linker's messages in LINK's words (`build/front/link_words.cpp`).

**Proof.** With `CB_WLINK_CAPTURE=<folder>` (`subsystems/Build/src/capture.cpp`) every `wlink` run saves its arguments, scripts, every
object and library it reads, the environment it reads, and its messages, exit code and output, inputs kept once by content.

- **Gate corpus** (`test-inputs/x86link/gate`): 47 replayable links from a gate run (2026-11-20); skipped where absent.
- **Directive corpus** (`test-inputs/x86link/directives`): 1,930 links exercising every `system` and every option and directive, each
  linked once by OpenWatcom's `wlink.exe`. `x86link.replay.the_directive_corpus_is_the_same_but_the_known_cases` fails on any
  difference not listed in `testdata/directives_known.txt`, which holds only two cases whose recorded output was lost.

**Where the in-process linker had differed from `wlink.exe`** (fixed; the same traps apply to any further change): the map's "Stub
file" read through the wrong union member; the import library's temporary left behind on failure; state kept from an earlier link
(CodeView's directory position, ELF's program-header count, RDOS's sizes); the TOC's hash key reading stack bytes; the banner printed
once per process.

Two bugs of `wlink.exe` itself: `debug watcom` (every format) and `option incremental` (11 formats) crash it. The typed linker is
meant to report them as errors; whether it does is not recorded. Two deliberate differences: every command source is read whole, and
a link given no command reads an empty one (`wlink` read the host's command line).

## masm: the assembler for files

`kernel/Core.BuildTools/src/build/masm` assembles sources in the language of Microsoft's MASM 6: segments and models, macros and loops, structures, unions
and records, `PROC` with `USES`, arguments and locals, `PROTO` and `INVOKE`, `.IF` and `.WHILE`, and the instructions of 16 and 32 bits up to the Pentium with
MMX. The object is OMF. A source is read again until no name moves any more, so jumps and numbers are as short as MASM makes them.

It is called in one of two ways:

- **As ML:** `codebreaker ml /c /Cx /Fo a.obj a.asm`, with ML's arguments, messages (`a.asm(3) : error A2006: undefined symbol : x`) and the variables `ML` and
  `INCLUDE`. `cl` calls it for `.asm` files. The objects follow ML 6.13: the same segments, code and relocations,
  in OMF or, with `/coff`, in COFF.
  With `/FPi` or `OPTION EMULATOR` each 16-bit floating point instruction carries a relocation to one of the emulator library's names (`FIDRQQ` and so on), which
  the linker makes an interrupt of.
- **As the module builds do** (`-zq -fo=a.obj a.asm`): DOS programs, drivers (VxD) and 32-bit modules write some pieces for OpenWatcom's `wasm`. Any
  caller that names `wasm` is answered inside the program; with `CB_WASM=exe` or `CB_OWN_FRONT=0` the real `wasm.exe` is started. Here the objects follow `wasm`, byte for byte, and the exit code is the number of errors.

**Listings.** `/Fl` writes each line of the source with its place and the bytes made of it, then a table of the names; errors stand under their lines. `R`
behind a number marks what the linker fills in, `E` a name of another file, `[ ]` a repetition; `C` marks a line of an included file, a digit how deep in
macros a line is, `*` a line the assembler wrote itself (`.IF`, a procedure's first and last instructions). `/Sa`, `/Sg` and `/Sx` show more, `/Sn` leaves the
table out, `/Sl` and `/Sp` set the width and the length of a page, `/St` and `/Ss` its titles; `.LIST`, `.LISTALL`, `PAGE`, `TITLE`, `.NOCREF` and the others work
in the source. The columns are those of ML's listings.

**Segments of 16 bits** hold 64 KB. What goes beyond is A2103, also where `ORG` leads there: ML goes on at 0 then, without a word, and writes over the first instructions. For the builds a segment may
be longer, as with wasm: the records behind the first 64 KB have places of 32 bits. Where `ORG` goes back over code, what was written last stands.

**What it does not do.** It refuses, with A1013: instruction times and a listing of the first pass (`/Sc` and `/Sf` with `/Fl`), and
linking (leave `/c` out, and ML would link). `/Zd` gives line numbers, and `/Zi` CodeView 4 records as well: variables, labels, procedures with their parameters and `LOCAL` variables, and the types these have. With `/coff`, code in 16-bit segments gets line numbers but no such records. Where ML makes a wrong instruction (`mov eax, [esi+b-a]` with two labels takes another register), it makes the right one.

C++ code calls `build::tools::assemble`, other programs `BdRunOwnTool` with `CB_ASSEMBLER_X86` (`CbBuild.h`); sources and objects may be in memory. The compilers
have assemblers of their own for `_asm`.

## x86cc: the C compilers

`kernel/Core.BuildTools/src/build/x86cc`: `wcc386` (32-bit flat) and `wcc` (16-bit segmented), built as the libraries `cb_wcc_386` and
`cb_wcc_i86`. Every global is renamed per target (`cbnames.h`, written at configure time from `generated/common/cbnames.txt`), so both
compilers and the linker live in one program. A compile behaves as the program does for the same arguments in the same folder: same
object and messages, exit 0 or 1. `x86cc::compile(target, args, folder)` is the entry; `x86cc::install()` makes `process::run` answer
`wcc` and `wcc386` in-process.

A compile has four parts with their own run state (front end, code generator, inline assembler, runtime support) and three
representations between scanner and object:

1. **The front end's tree.** The parser builds no syntax tree: it calls semantic actions as it reads (`AddOp`, `BinOp`, `CnvOp`, ...),
   and each statement becomes a typed expression tree on the function's list. Arithmetic conversions, implicit casts and constant
   folding happen here, as do the symbol weights the register allocator reads (a use in a loop counts 16 times more).
2. **The cg interface.** `front/output/cgen.cpp` walks those lists and calls the generator through OpenWatcom's middle (`CGProcDecl`,
   `CGBinary`, `CGCall`, ...), which C, C++ and FORTRAN front ends share. The generator asks back through callbacks (`FEName`,
   `FEAuxInfo` for conventions and pragmas).
3. **The generator's instructions:** blocks, common subexpressions, propagation, loop optimizations (`-ol`), register allocation,
   scheduling (`-or`), peephole, then the x86 encoder writes OMF.

**Proof.** `test-inputs/x86cc/gate`: 176 captured compiles replayed and compared on object, messages and exit code
(`x86cc.replay.every_captured_compile_is_the_same_in_process`; 176 of 176 on 2026-11-28). An options corpus
(`test-inputs/x86cc/options`, 2,967 compiles) was 2,741 the same that date; the other 226 differ only by their scratch path.

### `__near32`: 32-bit pointers in 16-bit code

CodeBreaker's own addition to the 16-bit compiler. `T __near32 *p` is a 4-byte pointer: a 32-bit offset in DS. Windows 95's USER was
compiled with such pointers (its window structures sit past 64 KB of its data segment), and OpenWatcom had no word for them.

- A read or write of 1, 2 or 4 bytes is a burst of inline code (`front/pragma/pdefni86.h`: `.read32_2`, `.write32_4`, ...); the
  address is a 32-bit number in register pairs, and only the high half of EDX is used beyond the 16-bit registers.
- Indexes and differences are 32-bit. Converting to another pointer kind gives the offset's low half (in DS), from one its offset.
- A structure, bit field, floating number or 8-byte value through one is error E1081: no burst carries it.
- Tests: `build.near32`. Code without the keyword compiles as before.

## WinCompiler

CodeBreaker's own compiler for C and C++. It takes the switches of Microsoft's `cl` and `link`, reads the source with a front end of its own, makes
16-bit code as Visual C++ 1.52c does and 32-bit code as Visual C++ 2.0 does, and links with CodeBreaker's linker. Its source is new; nothing in it comes from OpenWatcom's compiler or
Microsoft's. [Its page](../development/own-compiler.md) lists the switches and what is missing.

| Part | Where (`kernel/Core.BuildTools/src/build`) |
|---|---|
| Command lines, C and C++, object files | `front`, `front/cplusplus` |
| 16-bit code | `codegen16` |
| 32-bit code | `codegen32` |

Its generators can also stand behind x86cc's front end: `CB_OWN_FRONT=0` with `CB_WINCOMPILER=1` does that in module builds, which else use all of WinCompiler.

## Compiling from L2

The aim ([Architecture](architecture.md)) is one optimizer and code generator under every language, from L2 down, with x86cc the
first back end, serving the 16- and 32-bit targets. x64 stays with MSVC and `ml64` through C text (OpenWatcom has no Win64 code
generator). Nothing uses the L2 path by default.

After the cg interface everything is machine work and stays in the generator. The front end's passes are language rules (C's
conversions and folding), so they stay where C's meaning is applied. A pass moves up to L2 only when a second back end needs it and
the move is proved: the front end's copy off and L2's on give the same objects. Likely candidates: constant folding with L2's rules,
pruning unreferenced functions, tail-call marking, inlining.

### Two seams

**Seam 1, the front end's semantic actions (built).** L2 is lowered into the front end's tree by calling the actions the parser calls,
in the same order, from the typed tree instead of from tokens. The interface is `x86cc::BodyBuilder` (`build/x86cc/l2body.hpp`),
which knows neither OpenWatcom's types nor `translate::ir`; the front end implements it (`front/stmt/cstmt.cpp`, `L2Statement`) and
`build/l2cc` drives it. It is a normal compile of a C unit whose function bodies are empty; declarations go through the parser as
text, and where the parser reaches a body L2 gives, the builder's walk replaces `Statement`. From the front end's tree down nothing
changes, so an L2 function whose tree matches the C gives the same object. That is also why it is the strongest proof: identical
objects need every detail the C parser applies (conversions, folding, symbol weights, label numbering).

**Seam 2, the cg interface (not started).** L2 lowered straight into cg calls, the front-end callbacks answered from L2's symbols and
types, for L2 that did not come from C (where L2 states Java's wrapping `int` or C#'s checked arithmetic). Its proof is behaviour, by
the equivalence judges.

The readable source handed over stays C text: the text path proves the deliverable compiles, the L2 path is proved to give the same
object.

### The proof, in order

1. **Identical objects:** every function of a corpus compiled both ways in the same folder, from a file of the same name and time,
   with the same switches. Each is the same, declined (not lowered yet: the text path is used) or different (a bug).
2. **Identical behaviour** where objects differ on purpose: the per-function equivalence judge and, at milestones, a Windows boot to
   Setup.
3. `x86cc.replay` stays 176 of 176.
4. Never slower: compile time both ways is reported.

### Steps and state

As of 2026-11-29; tests `build.l2cc.*`. `wcc386` first, then `wcc` (near, far and huge from L2's `PtrType::space` and `SegmentRef`).

| Step | What | State |
|---|---|---|
| 1 | The plan | Done |
| 2 | Names, integer literals, binary operators, `return` | Done: same object on `wcc386` and `wcc` |
| 3 | Locals, assignments, `if`, loops, `switch`, `goto` | Done |
| 4 | Calls, casts, unary operators, pointers, fields, `&&`, logical or, comma | Done |
| 5 | The corpus harness on lz32 and lzexpand | Done |
| 6 | `wcc` 16-bit: far and near pointers, segments | Partly: one 16-bit function tested; the 16-bit corpus is counted in step 5 |
| 7 | Declarations from the tree, no text scanned | Not started |
| 8 | Seam 2 | Not started |
| 9 | Build lanes compile through L2 by default | Not started |

Functions the module's 16-bit passes rewrote are built from the tree plus the text those passes gave its nodes. Casts' types come
from the tree where the front end can make them, and a helper macro the decompiler writes (`CONCAT22` and the like) is lowered as the
expression it stands for.

### Latest results

- **The decompiler's L2 documents** (`build.l2cc.corpus_lz32_and_lzexpand`, 2026-11-28): lz32.dll 87 of 93 functions give the same
  object, 0 different (6 do not compile through the text path either); lzexpand.dll 22 of 46, 0 different (24 do not compile through
  the text path).
- **The real build path** (`CB_L2CC_MEASURE=1`, 2026-11-29): lzexpand 43 of 46 the same, 0 different, 3 rewritten by the module's
  passes; lz32 37 of 39, 0 different, 2 rewritten by the build's text passes. The images are the same measured or not (but for time
  stamps).
- **Speed:** 10 to 40% slower than the text path (lzexpand's 43 functions 411 ms against 363 ms; a shared machine, so noisy).

## The Swift compiler

`codebreaker compile PROGRAM.swift... [-o PROGRAM.exe] [--c FILE.c]` makes a 32-bit Windows program from Swift. It needs neither Swift
nor Visual Studio: the program uses only `kernel32.dll`, and `--c` writes it as C to look at.

1. `Language.Swift` reads the source and works out every type. A generic function is made once for each set of types it is used with.
2. The typed program becomes a C-shaped L2 unit, and that C text (`backends/c_l2`).
3. WinCompiler (`codebreaker cl`) compiles it with `config/swift/runtime.c`, and CodeBreaker's linker links them (`build/swift_program.hpp`).

Memory is counted as Swift counts it. `CB_SWIFT_LEAKS=1` makes a program say what it did not let go of; the tests require nothing.

- **Taken:** structs, classes, enums, protocols with their extensions and associated types, generics, closures, optionals, errors,
  pattern matching, property wrappers, key paths that read, operators a program declares, `if` and `switch` as values, `lazy`, `weak`,
  `defer`, and the usual parts of Swift's library and of Foundation's text functions.
- **Refused, with its place in the source:** `async` and actors, macros, regular expressions, protocols with their types in brackets,
  key paths that write, observed or computed variables inside a function, two types of one name where one is inside a function.
- **Differs:** `some P` as a result is held as `any P`. Texts are equal when their bytes are.

## Limits

- x86link and x86cc run on Windows and Linux; off Windows, `build/host/Posix` gives them what they call of Windows' C library. Whether x86asm
  makes the same files on another system is not recorded.
- x86asm's captured cases are local files outside the repository and cannot be captured again.
- `wasm`, OpenWatcom's assembler, is started by module builds only with `CB_OWN_FRONT=0`. Without that, x86asm assembles the pieces of a Win16
  build (`own_assembler`, below) and masm those of the DOS, driver and 32-bit builds.
- x86cc is still OpenWatcom's code. WinCompiler is CodeBreaker's own, and what module builds use unless `CB_OWN_FRONT=0` is set.
- The L2 compile declines what it cannot lower (macros it does not read: `?:`, `sizeof`, `#`, strings) and uses the text path. Line
  numbers (`-d1` and up) are not lowered.
- Open in the L2 compile: `sub_7_01E0` and `sub_11_00D8` of lzexpand (the module's passes), the build's own text passes on the tree
  (calls by address named, function-pointer stores, the unspecified AX result, 32-bit relocations), and making the commonest handed
  texts real tree nodes.
