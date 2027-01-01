[Documentation](../README.md) / Design

# The kernel

CodeBreaker has one real kernel that does the work, instead of the large program with a small kernel beside it that 4.0.0 was. The
kernel was made in a copy of 4.0.0 (commit `9382f6a4e`) and joined CodeBreaker on 2026-12-25; the code moved over as it was.

The shape comes from two systems. **In the middle, xboxkrnl:** one binary that holds the function bodies, behind one numbered list of
exports. **Around the edges, NT:** parts that only some files need are DLLs, loaded when needed. **Underneath, a hypervisor:** a small
separate program that decides what counts as proven.

```
  CodeBreaker.exe      the window and the commands: no real work
  CodeBreaker.dll      the only door into the kernel, as ntdll is                 + CodeBreaker.lib
  ------------------------------------------------------------------------------------------------
  Core.dll             the kernel: objects, requests, cache, knowledge, decompiler, build, emulator, L2, the C writer
     Formats.*.dll       file formats            loaded when a file needs them
     Java, DotNet, Xbox360, consoles, languages
  Platform.dll         the operating system
  ------------------------------------------------------------------------------------------------
  Judge.exe            runs the original and the rebuild itself; the only one that can record "verified"
```

## What is done

| Part | State |
|---|---|
| Exports by manager (`Ob`, `Io`, `Ke`, `Dc`, `Cc`, `Cm`, `Bd`, `Em`, `Vf`), checked by RuleCheck | done |
| The decompiler in Core.dll (`Dc`) | done; its text is `decompiler.exe`'s, byte for byte, on the modules measured below |
| CodeBreaker's commands using `Dc` | done for up to 64 functions of an x86 program at a time; a larger module, another processor, or a second try at an oversized function still starts `decompiler.exe` |
| Judge.exe | done: it judges in its own process, and the store takes a match from no other; on `lz32.dll` every verdict, reason and source is as before |
| A small Judge.exe (only the emulator, the comparison and the formats) | done: every kind of program comes to it decompiled and built, and it opens, judges and records it. The decompiler, the source writers and the compilers are not in it, which its test checks: 15 MB, 25 before |
| CodeBreaker.dll, the only door into the kernel | done for the shells and the SDK, which RuleCheck holds to it. The engine's own decompile calls still open Core.dll directly |
| `Worker.exe`: a worker process with its own copy of the kernel, for a module's functions | done |
| The cache (`Cc`), names and types (`Cm`), and the C compilers, linker and assembler (`Bd`) in Core.dll | done |
| Windows XP | Core.dll, CodeBreaker.dll and Platform pass their own tests on XP (5.1.2600, a virtual machine, December 25, 2026), and the programs around them work there: `Judge.exe` starts the decompiler and OpenWatcom and judged 91 of the 93 functions of XP's `version.dll` (58 verified, 4 known library functions) |
| The engine that runs code (`Em`) in Core.dll | done; the SDK's `cb_cpu` calls use it. The machines built on it (consoles, DOS, 16-bit Windows, the judge's) stay in the programs that use them |
| Asking the judge (`Vf`) in Core.dll | done: every judgement CodeBreaker and the SDK ask for goes through it. The verdict stays with `Judge.exe` |
| Formats (`Fm`) and memory (`Mm`) as managers | not made: nothing would call them ([why](#two-managers-that-were-not-made)) |

## What goes where

1. If nearly every job needs it, it is in the kernel.
2. If only some files need it, it is a DLL outside.
3. If it runs code from the opened file, it is a separate program.
4. If it decides whether a result is right, it is in `Judge.exe` and nowhere else.

**A part introduces itself.** A language, a console or a tool is a component with a `src/part.cpp`
([part.hpp](../../kernel/Core.Base/include/base/part.hpp)): its commands, its help and the files it understands. The build finds them, so adding
a part is adding a folder.

**A part becomes a DLL where few places call it, because the border then holds by itself.** It is done for order, not for speed: Windows reads a
program's pages when they are first used, so a DLL saves neither memory nor time at the start (measured on December 25, 2026: of
`CodeBreaker.exe`'s 56 MB, 3.4 MB are in memory while it waits for work). `DotNet.dll` is the first: five C functions
([CbDotNet.h](../../subsystems/DotNet/include/CbDotNet.h)) that hand their answers over piece by piece, and a small library with C++ types for the
callers (`DotNet.Client`). The program is 5.9 MB smaller and the DLL is 9.2, since each carries its own copy of what both use; the start is as
fast as before, and every conversion gives the same files. A tree goes through as an L2 document, the form every language already reads and
writes. A part that many others reach into (the decompiler, the L2 tree) stays a library.

## Two forms from one source

The separate files are the wall between the parts, and what people download should be one file. So every part is compiled once into an object
library (`Core.dll.Objects`), and linked twice:

| Form | What it is | What it is for |
|---|---|---|
| Separate | `Core.dll`, `Platform.dll`, the drivers, `Judge.exe` and so on, each a file | development and the tests, here and on GitHub: a call past an export list does not link |
| One | `shells/CodeBreaker.One`: all of them in one `CodeBreaker.exe`, with every part's exports in its own numbered list (each part's numbers begin at the `base` its `component.json` gives) | the download |

Nothing is unpacked. The one program finds a part by asking itself (`CbProgram_GetPartName`, [parts.hpp](../../kernel/Runtime/include/core/parts.hpp)),
"loads" one by looking in its own export list, and starts `Judge.exe` or a worker as a second copy of itself under that name. The judge is a process of
its own in both forms, so what may record "verified" is the same. The one program keeps its settings, keys and cache in the user's application data
(`CodeBreaker` folder), or in `CodeBreaker data` beside it on a USB stick.

Measured on December 31, 2026, 64-bit, the same source in both forms: 102 MB against 150 MB on disk; `version` in 0.051 s against 0.057 s, with 8 MB
of memory against 11; `version.dll` decompiled in 4.66 s against 4.71, with 162 MB against 172; LZEXPAND.DLL rebuilt in 18.2 s against 19.3, with
1,219 MB against 1,381. The files made were the same.

## The managers

Every export of Core.dll starts with its manager's two letters, so one search finds everything a manager offers.

| | Manager | Holds | Exists | Ordinals |
|---|---|---|---|---|
| `Ob` | objects | names, handles, lifetimes | yes | 1–99, with `Ke` and `Io` |
| `Ke` | kernel | start and stop; later the worker threads | yes | |
| `Io` | requests | drivers, images, volumes | yes | |
| `Dc` | decompiler | opened programs, functions as C | yes | 100–199 |
| `Cc` | cache | results and what each was made from, so only what changed is redone | yes | 200–299 |
| `Cm` | knowledge | names, types and signatures, as the registry holds settings | yes | 300–399 |
| `Bd` | build | compilers, linker, assembler | yes | 400–499 |
| `Em` | emulator | machines: one processor, its memory, and running its code | yes | 500–599 |
| `Fm` | formats | what the drivers share | no: that is the library `Formats` | 600–699, kept free |
| `Mm` | memory | the engines' allocator and limits | no: they are in Core.dll, set by `DcInitialize` | 700–799, kept free |
| `Vf` | verify | asking the judge; never the verdict itself | yes | 800–899 |

An ordinal is never given to another function, even after its function is gone.

## The door

`CodeBreaker.dll` passes on every export of `Core.dll` under its own name and number, as `kernel32.dll` does `ntdll.dll`'s: the loader sends the
call straight to the kernel, so it costs nothing. The build writes the list from `Core.dll`'s `component.json`; nothing is kept twice. Its own
calls (`CbSdk_`) start at 1000. A program links `CodeBreaker.lib` and includes `CodeBreaker.h`, and that is all it needs.

## Rules for a kernel function

- **Coarse calls.** A call does a whole function or a whole step. Reading bytes and decoding instructions stay direct C++ calls
  inside the kernel: a boundary there would cost more than the work.
- **No lock while working.** The object manager's lock is held to find an object, never while it is decompiled.
- **Nothing ends the process.** A function over its memory or time limit fails, and the next one runs.
- **State belongs to an object or a thread.** Two programs can be open at once, so no setting of one may live in a global.
- **The answer is kept.** A second request for the same thing copies it.

A crash while one function is decompiled (a bad address, the stack used up) ends that function only: `DcDecompileFunction` answers
`CB_STATUS_UNHANDLED_EXCEPTION`, the analysis is thrown away, and CodeBreaker asks `decompiler.exe` instead ([crash_guard.hpp](../../kernel/Runtime/include/core/crash_guard.hpp);
on Windows, whichever compiler built it). A crash anywhere else in the kernel still ends its process. Big jobs therefore run in a few worker processes (`Worker.exe`), each with its own copy of the
kernel, so a crash loses one function.

## How the decompiler works in the kernel

`DcOpenProgram` reads a description once and makes `\Programs\<name>`. Decompiling needs an *analysis*: the processor's rules and the
program's facts, set up. That setup is most of the cost of a small function, so the program keeps its analyses, one for each thread
that has worked on it at once. `decompiler.exe` runs the same code ([session.hh](../../kernel/Core.Decompiler/src/decompile/engine/session.hh)).

Measured on 2026-12-24, 8 threads, Release, with other work running on the computer:

| | mpr.dll 64-bit | mpr.dll 32-bit | winmm.dll 64-bit (200 functions) |
|---|---|---|---|
| One function by starting `decompiler.exe` | 189–223 ms | 153–200 ms | 198–296 ms |
| The kernel, first function of a program | 105 ms | 61 ms | 95 ms |
| The kernel, program already open | 3.5 ms | 8.6 ms | 0.6 ms |
| The kernel, asked before | 0.002 ms | 0.002 ms | 0.002 ms |
| Whole module, `decompiler.exe` | 615 ms | 1,064 ms | 806 ms |
| Whole module, kernel | 796 ms | 971 ms | 813 ms |

So the gain is in asking for one function at a time (the window, an editor, a rebuild after one change). A whole module takes as long
as before, because the work is the same. To measure again: `tools\Scripts\src\speed\kernel_decompile.cmd`.

In the window and the MCP server a function of `lz32.dll` took 480-790 ms with the kernel and 720-980 ms with `decompiler.exe`: every request described the
module anew with only the function asked for, so the kernel never had the program open already. The module is now described once and kept for a minute
(`Decompiler::functions32`): 47-66 ms for each function after the first, against 307-327 ms with `decompiler.exe`.

The workers are for safety, not speed. On the same 64 functions of `mpr.dll` a worker took 0.96-1.25 s and `decompiler.exe` 1.15-1.56 s; for whole modules
the two took about as long. Nearly all of it is the analysis itself.

## How the cache works in the kernel

`CcOpenCache` makes `\Caches\<name>` over two folders: the state's own and the one every checkout shares. Every kind of result has its own file and its own
lock, and checksums and packing are done outside the locks. Before, one lock held every read and write of a process, so threads waited for each other even
for different kinds. Keys are still made by the caller (`base/cache.hpp`); a program with no `Core.dll` beside it keeps nothing and works without.

Measured on 2026-12-24, two runs of each taking turns, with other work running on the computer (time for each result):

| | Before | In the kernel |
|---|---|---|
| Read 8 KB, 1 thread | 21-25 us | 25-29 us |
| Read 256 KB, 1 thread | 324-350 us | 361-374 us |
| Read 8 KB, 8 threads, a kind each | 23-25 us | 3.6-4.9 us |
| Read 8 KB, 8 threads, one kind | 21-22 us | 27-32 us |
| Write 8 KB, 8 threads, a kind each | 245-1,252 us | 83-86 us |

Threads that use different kinds gain most. One thread alone, and threads that share a kind, pay a few microseconds more for a small result and 10 to 50 for a large one.

## How the knowledge base works in the kernel

`CmOpenBase` makes `\Knowledge\<name>` over one SQLite file: names, types and other facts by platform, kind and key, and the names of bodies. The kernel
keeps a value as bytes and never looks inside. The files people write, and what a value means, stay with `knowledge/store.hpp`, whose callers did not
change. Writes and digests take turns on one connection; a read that finds it taken uses one of its own. With no `Core.dll` beside the program there
is no knowledge base, and opening one says so.

Measured on 2026-12-24 with a kind of 5,000 pieces, two runs of each taking turns, with other work running on the computer (time for each):

| | Before | In the kernel |
|---|---|---|
| Read one piece, 1 thread | 4.5-4.7 us | 5.7-5.8 us |
| Read one piece, 8 threads | 8.0-8.1 us | 1.0 us |
| Read the whole kind, 1 thread | 11.2-12.4 ms | 12.2-13.0 ms |
| Read the whole kind, 8 threads | 8.7-8.9 ms | 2.2-2.4 ms |
| Digest, 8 threads | 6.5-6.9 us | 7.4-7.6 us |

## How the build tools work in the kernel

`BdCompileSource` is one compile and `BdLinkProgram` one link: the arguments, the folder and the variables go in; the files are written, and the
messages and the exit code come back. The code is OpenWatcom's, moved as it was (`kernel/Core.BuildTools`).
The assembler (`kernel/Core.Assembler`) works in memory: `BdAssembleSource` gets its files from the caller and hands back what it wrote.
`BdRunOwnTool` is one run of WinCompiler's linker, librarian, import librarian or resource compiler, with the arguments of Microsoft's ([WinCompiler](../development/own-compiler.md)).

- **Several at once.** Each compile has a state of its own and each link's belongs to its thread, so nothing waits. Before, one lock held all
  compiles and one all links.
- **A crash ends one run.** The caller gets `CB_STATUS_UNHANDLED_EXCEPTION`; what the run held is left alone, and the next starts new.
- **Bodies as calls.** A function's body can come from the caller as steps (`CbBodyStep`) instead of text, which is how L2 is compiled directly.

| Recorded runs, replayed (the same objects, files and messages every time) | One at a time | Eight threads |
|---|---|---|
| 176 compiles | 3.3 s | 0.55 s |
| 47 links | 1.9 s | 0.47 s |

(December 24, 2026, on a computer busy with other work. The old code held a lock, so it always ran one at a time.)

## How the emulator works in the kernel

`EmOpenMachine` makes `\Machines\<name>`: one processor from its description, with memory of its own. The caller writes code and data, sets
registers and the program counter, and `EmRunMachine` runs to a stop address; calling a function is writing its arguments and a return
address and stopping there. The engine is the one the programs have always used (`pcode_emulator.hh`), already in Core.dll with the decompiler.

- **Only the engine.** A Game Boy or a PlayStation answers nearly every memory access itself. Across a DLL's edge each of those would be a call,
  so the machines stay linked into the programs that use them, and Core.dll does not carry code that only some files need.
- **Each machine has its own lock.** Two machines never wait for each other. A routine the machine calls (trace, memory) may call it back.
- **A crash ends one machine.** It gives `CB_STATUS_UNHANDLED_EXCEPTION` from then on; the kernel and the other machines go on.

Measured on 2026-12-24 with `cb_sdk_bench`, on a computer busy with other work: 40,001 Z80 instructions took 6.5 ms through the kernel and
7.0 ms with the engine called directly (no real difference); opening and closing a Z80 took 2.2 ms against 1.6 ms.

## How asking the judge works in the kernel

`VfAskJudge` ([CbVerify.h](../../kernel/Core/include/CbVerify.h)) is one judgement. The caller writes what is to be judged into a folder; the kernel starts
`Judge.exe` on it, passes on how far it is, has it stop when the caller wants that, and hands over its report or the reason it could not judge. The code is the
engine's, moved. What the job and the report say is between the engine and the judge; the kernel does not read them.

- **Never the verdict.** Core.dll contains neither the comparison nor the store of verdicts (its `component.json` does not name them, and RuleCheck holds
  it to that). A report is only what a program said. The judge's own test puts another program in `Judge.exe`'s place: the kernel starts it and passes on
  its claim of a match, and the store refuses that match from it and from the program that asked.
- **Nothing is shared.** All that is known of a judgement is on the stack of the call, so any number can run at once.
- **A judge that dies has judged nothing.** Whatever it wrote, the caller gets `CB_STATUS_UNHANDLED_EXCEPTION` and its exit code.

With no `Core.dll` beside the program nothing can be judged, and asking says so.

## Two managers that were not made

A kernel function is made when something calls it. On December 25, 2026 nothing would have called these two, so their letters and numbers are only kept free.

- **`Fm`.** What the drivers share is reading bytes safely, inflating and a few kinds of volume: the library `Formats`. The same readers are part of the
  programs, which use them without a kernel, and they are called for a few bytes at a time, where a DLL's edge would cost more than the work. As kernel functions
  they would be a second copy. What the driver DLLs do repeat is small (copying a name into a fixed field, turning a PE section's flags into
  Core's), and is a matter for a header of theirs.
- **`Mm`.** The engine's allocator and its limits ([governor.hh](../../kernel/Core.Decompiler/src/decompile/engine/governor.hh)) are in Core.dll, for all of it. `DcInitialize`
  takes the limits, and only the decompiler goes by them. No program asks what the kernel holds or changes a limit later. A limit on a whole worker process belongs
  to the program that starts it (`ProcessSpec::memory_limit`); `Worker.exe` is not given one yet.

## How the commands reach it

`Decompiler::run_native` asks the kernel first ([kernel_programs.hpp](../../subsystems/Decompiler/include/decompile/kernel_programs.hpp)). The last four
programs asked about stay open. The kernel says nothing, and the program is started, when a function crashed it or was stopped by a
limit that depends on what else is running. `CB_DECOMPILER_PROCESS=1` always starts the program, to compare the two.

An analysis learns the types of shared variables as it goes, so in principle a function's C could depend on what was asked before it.
On x86 it did not: about 270 functions of six modules (16, 32 and 64-bit), each decompiled alone and as part of its module, were the
same. Other processors wait for the same check.

## How judging works

A command or the SDK asks for a module to be judged. `Reconstructor::make` decompiles it and builds what has no verdict; what was made
(`Made`: the source, where each function is in the build) is written down for `Judge.exe`
([judge_program.hpp](../../subsystems/Engine/include/engine/judge_program.hpp)), and handed over by the kernel (`VfAskJudge`). `Reconstructor::judge` there opens the build, runs the original and the
rebuild, and records the verdicts. For a console or DOS program whose source builds back byte for byte, that it does is what the maker found
and said; the judge does not compare the files again. The asking program is told each step, can stop it, and reads the results from the store.

The store keeps the rule, not the callers: `FunctionStore::record_many` refuses "equivalent" and "consistent" from a process that is
not in the judge's seat ([judge_seat.hpp](../../kernel/Core.Store/include/store/judge_seat.hpp)). `Judge.exe` takes the seat, and so
does `cb_tests`, whose judges are part of what it tests. This stops mistakes, not a person who edits the store's files.

Measured on `lz32.dll` (39 functions), the two ways taking turns: 8.5 s with `Judge.exe` against 7.8 s in one process the first time, 2.2 s against
2.1 s when nothing changed. About 3 s of a first run is setting up a new state folder's knowledge base.

## Ideas kept for later

A crash screen for one function (what it was, what it had read, where it stopped); a test mode that gives a driver bad input on
purpose, as Driver Verifier does; a kernel debugger that shows objects and requests; a log of the start sequence.
