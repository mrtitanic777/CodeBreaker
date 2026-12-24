[Documentation](../README.md) / Design

# The kernel

This repository tries a new shape for CodeBreaker: one real kernel that does the work, instead of a large program with a small
kernel beside it. It started as a copy of CodeBreaker 4.0.0 (commit `9382f6a4e`), and the code moves over as it is.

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
| Exports by manager (`Ob`, `Io`, `Ke`, `Dc`), checked by RuleCheck | done |
| The decompiler in Core.dll (`Dc`) | done; its text is `decompiler.exe`'s, byte for byte, on the modules measured below |
| CodeBreaker's commands using `Dc` | not yet: they still start `decompiler.exe` |
| Judge.exe | not yet |
| CodeBreaker.dll, worker processes | not yet |
| The other managers below | not yet: their code is still in the linked components |

## What goes where

1. If nearly every job needs it, it is in the kernel.
2. If only some files need it, it is a DLL outside.
3. If it runs code from the opened file, it is a separate program.
4. If it decides whether a result is right, it is in `Judge.exe` and nowhere else.

## The managers

Every export of Core.dll starts with its manager's two letters, so one search finds everything a manager offers.

| | Manager | Holds | Exists | Ordinals |
|---|---|---|---|---|
| `Ob` | objects | names, handles, lifetimes | yes | 1–99, with `Ke` and `Io` |
| `Ke` | kernel | start and stop; later the worker threads | yes | |
| `Io` | requests | drivers, images, volumes | yes | |
| `Dc` | decompiler | opened programs, functions as C | yes | 100–199 |
| `Cc` | cache | results and what each was made from, so only what changed is redone | | 200–299 |
| `Cm` | knowledge | names, types and signatures, as the registry holds settings | | 300–399 |
| `Bd` | build | compilers, assembler, linker | | 400–499 |
| `Em` | emulator | running code, for the kernel's own use | | 500–599 |
| `Fm` | formats | what the drivers share | | 600–699 |
| `Mm` | memory | the engines' allocator and limits | | 700–799 |
| `Vf` | verify | asking the judge; never the verdict itself | | 800–899 |

An ordinal is never given to another function, even after its function is gone.

## Rules for a kernel function

- **Coarse calls.** A call does a whole function or a whole step. Reading bytes and decoding instructions stay direct C++ calls
  inside the kernel: a boundary there would cost more than the work.
- **No lock while working.** The object manager's lock is held to find an object, never while it is decompiled.
- **Nothing ends the process.** A function over its memory or time limit fails, and the next one runs.
- **State belongs to an object or a thread.** Two programs can be open at once, so no setting of one may live in a global.
- **The answer is kept.** A second request for the same thing copies it.

A crash inside the kernel still ends its process. Big jobs will therefore run in a few worker processes, each with its own copy of the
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

## Ideas kept for later

A crash screen for one function (what it was, what it had read, where it stopped); a test mode that gives a driver bad input on
purpose, as Driver Verifier does; a kernel debugger that shows objects and requests; a log of the start sequence.
