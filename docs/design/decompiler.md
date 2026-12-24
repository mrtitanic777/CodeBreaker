[Documentation](../README.md) / Design

# The native decompiler

How CodeBreaker turns machine code into C, and the rules that keep that engine safe to change. Where the engine came from and every
change we made to it is in [Decompiler core](decompiler-fork.md); the tree the decompiler writes is described in [L2](l2.md).

## At a glance

| Question | Answer |
|---|---|
| What is it? | One decompiler for every executable: Ghidra's decompiler core, kept as source in `Subsystems/Decompiler/src/decompile/engine/core` |
| What does it write? | Each function as an L2 tree, then C from the C back end ([L2](l2.md)) |
| What keeps it safe? | A governor (memory and time limits per function) and bounded analysis inside the core |
| What was measured? | Gotos 6,923 to 5,034 (-27%) and structures in 1,701 functions, on 2026-10-18/19 |
| Biggest limit | Every count here is from 2026-10 and was not re-measured; about 1,980 gotos remain |

**Jump to:** [How it works](#how-it-works-now) · [Rules](#rules-every-core-change-follows) · [Bounded analysis](#bounded-analysis) ·
[Structures](#structures) · [Gotos](#structuring-and-gotos) · [SLEIGH checks](#checking-the-sleigh-descriptions) ·
[Settings](#settings-and-switches) · [Next](#what-is-next) · [Status](#status)

## How it works now

The native decompiler is a fork of Ghidra's decompiler core: C++, about 190,000 lines, Apache 2.0, driven by our own `Subsystems/Decompiler/src/decompile/engine/decompiler.cc`.
C# comes from CodeBreaker's C++ port of ILSpy and Java from its C++ port of Fernflower ([the .NET decompiler](dotnet.md)).
The core was written for flat memory. Win16 programs are segmented, DOS programs run in real mode and VxDs call the system with
`int 20h`, so the core was changed where that matters.

The path from file to source, in four stages:

```mermaid
flowchart LR
  A[executable] --> B[file readers]
  B --> C["describe: facts read from the file"]
  C --> D["decompiler.exe: core + SLEIGH description"]
  D --> E["each function: C text, notes, L2 tree"]
  E --> F["C back end, from the L2 tree"]
  F --> G["module-wide decisions (c_text)"]
  G --> H[source that builds]
```

1. **Read.** The readers in `Drivers/Formats` take the file apart, and `Subsystems/Decompiler/src/describe*.cpp` writes a *description* (table below).
2. **Decompile.** `decompiler.exe` reads the description. The core turns each instruction into *p-code* (a small, exact account of
   what it does) through a SLEIGH description of the processor, then analyses and structures the function.
3. **Notes.** Before each function's C the program writes lines for what C cannot carry (`split_notes`, `decompile/decompiler.hpp`).
4. **Write.** The C back end writes each function's C from its L2 tree. For 16-bit and 32-bit x86 and for PowerPC this is the only
   path. A function the back end declines is reported as not decompiled.

The SLEIGH descriptions are in `Subsystems/Decompiler/src/decompile/engine/languages` (compiled `.sla` files; their `.slaspec` source is under
`languages/src`). What a module decides over all its functions is decided in `Subsystems/Decompiler/src/c_text*.cpp` from what each function was
found to use: the globals' types, structures, the selectors a 16-bit module uses as values, and the declarations ahead of everything.

### The description file

A description is a text file, one fact to a line, tab separated.

| Line | What it says |
|---|---|
| `arch` | The processor |
| `bytes` | Where the file's bytes sit in memory |
| `F` | A function's start, name and how it returns |
| `X`, `I` | Every import |
| `O` | A call's convention |
| `J` | The exact targets of a switch table |
| `R` | A return that is a jump |

A 16-bit module is a set of segments; segment 1 gets the selector 0x1000, then every 8, so an address is `selector * 0x10000 +
offset`. Describers exist for PE (x86 and PowerPC), NE, LE (VxD), DOS (MZ, COM, drivers, IO.SYS) and NES.

### The notes before each function

| Note | What it carries |
|---|---|
| `/*@G` | A global the function touches |
| `/*@P` | A pointer and its size |
| `/*@S` | A structure it recovered |
| `/*@L2 {...}` | The function as an L2 tree |

### Processes and cache

The program runs in processes of 64 functions, as many at once as the machine's slots and memory carry. A process that dies part
way is started again from the next function it had not written; a function it dies on at once is left out and reported.

Results are cached under a hash of everything they depend on (the program, its language files, the description, each function's own
lines). A module is decompiled once, and a changed function alone again.

Every processor with a SLEIGH description shares the core, so the PowerPC (Xbox 360), 6502, Z80 and other console lanes gain from
every core fix. Windows x64 has the `x86-64` description and its own text rules (`c_text_x64.cpp`).

## Rules every core change follows

Five rules, each learned the hard way.

1. **Compare before and after.** Compare the C of a fixed set of functions before and after, function by function. A change lands
   only when each difference is one it meant to make.
   - The corpus of 2026-10 was 11 modules, 6,813 functions (MINI.CAB's NE modules, PE kernel32 and gdi32, LE vkd, DOS COMMAND.COM).
   - Its script (`tools/golden.py`) was Python and is gone ([Status](#status)).
2. **Behaviour, not text.** Where output must change, check it by running the original and the rebuilt code (the per-function
   judge, the gate, the VM) as well as by eye.
3. **The machine stays up.** The governor ([below](#bounded-analysis)) is a hard backstop and stays. Heavy work runs as one heavy
   process at below-normal priority.
   - Two blue screens on 2026-10-17 are why: a third-party driver, since removed, and memory commit exhaustion.
   - `decompiler.exe` had reached 27.7 GB against a 4 GB page file.
4. **Fix the core, not the text after it.** The old way was 32 regular-expression passes over the printed C, and most Win16 bugs
   were born in them. Teach the core or the L2 tree, then delete the pass ([L2](l2.md)).
5. **Mark and number every change** with a `CodeBreaker:` comment and a row in [Decompiler core](decompiler-fork.md).

## Bounded analysis

A wrong function start (the middle of an instruction, data that decodes) sends the analysis through flow that never ends, and its
structures grow with the square of what it saw. A bad function must fail early and cheaply, and the machine must survive the
ones that do not. There are two layers.

### The governor

In `decompiler.cc`. The program counts every `new` and `delete`.

- **Memory:** a function over its budget (`CB_MEMORY_MB`, 1536 by default) is ended, and its failure is written after its marker.
- **Time:** the same for a function running longer than `CB_FUNCTION_SECONDS` (120).
- **Hard ceiling:** a Windows job object adds one (the budget plus 512 MB) for what the count misses.

### Bounded analysis in the core

This is fork change C1. At the places the analysis can stop cleanly (between actions, between rule applications, whenever an op is
made) it asks whether it must.

- **Over budget:** a function past three quarters of the budget, or past `CB_MAX_STEPS` rule tests (400,000,000), fails there like
  any analysis error. Memory is freed and the next function goes on in the same process.
- **Instruction limit:** a function is first limited to 20,000 instructions (`CB_MAX_INSTRUCTIONS`) and tried again with 200,000.

### Root causes found and fixed

- A MULTIEQUAL behind another op kept an input for a removed edge (C2). Five functions that failed now decompile.
- Jump tables were sized by the core from a wrong range (C9). The description now gives each 16-bit `jmp cs:[reg+table]` its exact
  targets as `J` lines, and USER `sub_1_032E` went from a runaway to 0.37 s.
- The governor stopped a function "over the time limit" because the one before it on its thread had run long.

Still open (2026-10-17): other jump-table forms the core mis-sizes, GDI32's 38 failures, and COMMAND.COM's speed (116 s for 536
functions, about ten times the NE rate).

## Parallel analysis

`CB_THREADS=N` (setting `threads`) analyses N functions at once in one process. Each thread has its own architecture over one
shared, read-only program image (C11).

Measured 2026-10-18:

- Output was identical to one thread on all 11 corpus modules.
- 868 s on one thread, 366 s on four (2.4 times faster).
- Peak memory about three times (USER 72 to 216 MB).

It found a real bug: a function's C depended on the functions decompiled before it in the same process, because the globals an
analysis named, and their types, stayed for the next. Each function now starts from the description alone. 418 corpus functions
changed, each only in a global's name, size or type. That also made the per-function cache sound.

## Structures

Left alone, memory is typed by what each single access reads, so a structure shows as `*(int4 *)(p + 8)`. `decompiler.cc`
("Structures") recovers it from the function's own accesses.

- **Constraints:** every load and store through `v + c` is a constraint on `v`: "points at something with a field of this size at
  offset `c`".
- **Following the address:** it is followed back through constant additions, copies and, in 16-bit code, a near segment (the DS or SS
  the function was entered with) or a far pointer (`les bx, p; mov ax, es:[bx+8]`).
- **A structure:** a variable whose constraints agree gets one with exactly those fields, the rest padding. They agree when there
  are two or more fields, none overlapping or negative, and the variable is never indexed by a value only known at run time (which
  would make it an array).
- **Second analysis:** the function is analysed again with the structure and reads `p->f_8`. The structure is the function's own,
  reported before it as `/*@S name bytes off:bytes:type ... */`. C12 lets the core build a structure from known offsets (packed).
- **Gaps:** an offset with no field is the bytes there. A pointer compared with a number is compared as one.
- **Frames:** the structure's size keeps a frame's locals at their offsets. On the second analysis the globals keep the first one's types.
- **Selectors:** 16-bit code reached through a selector (`*MK_FP(sel, 0x3e)`) reads as one packed structure per selector. A selector
  that is a module global (KRNL386's, in 28 functions) is one structure for the module, every function's fields together.

The setting `struct_recovery` is `off`, `32` (32-bit x86 only) or `all`. **The default is `all`** (`Kernel/Core.Base/src/config.cpp`); 16-bit
structures were held back until the Win16 gate and the VM approved them. The setting is part of the cache key.

<details>
<summary>Structure measurements, 2026-10-18/19 (tools since removed)</summary>

- 2,349 structures with 9,096 fields in 1,701 corpus functions; `*(T *)(p + n)` 17,302 to 7,347 (-58%); no new failures.
- Of 25 exported parameters that the SDK headers declare as a pointer to an SDK structure, 24 agree field for field.
- On KERNEL32 and GDI32 no verdict got better or worse and 790 functions read differently.
- 16-bit (off against all): USER 1 better and 3 worse (already divergent, now not compiling), KRNL386 2 and 2, and no function that
  behaved like the original stopped doing so.
- Found: OpenWatcom's `wingdi.h` has `FONTSIGNATURE.fsCsb[4]`; Microsoft's SDK and GDI32 have `[2]`.

</details>

## Structuring and gotos

`CollapseStructure` (`core/cpp/blockaction.cc`) folds the flow graph with shape rules until one block is left. When no rule fits,
`selectGoto()` marks an edge as a goto and folding goes on. Every goto is born there.

The rules are `ruleBlockCat`, `ruleBlockOr`, `ruleBlockProperIf`, `ruleBlockIfElse`, `ruleBlockWhileDo`, `ruleBlockDoWhile`,
`ruleBlockInfLoop`, `ruleBlockSwitch` and `ruleCaseFallthru`.

### What worked

Changes C13 to C18 copy a small tail onto the paths that jump to it. Each is described, with its own goto count, in
[Decompiler core](decompiler-fork.md#c13-to-c18-fewer-gotos).

On the corpus (2026-10-18/19) gotos went 6,923 to 5,034 (-27%; 20.2 per 1,000 lines at the start) and gotos to a bare `return` 225
to 26. No module got worse, there were no new failures, and one thread and four agreed.

### What is left

About 1,980 gotos remain outside COMMAND.COM (hand-written assembly, whose C is never the deliverable). They are not near-misses
of a shape the structurer knows; they are flows C cannot write without a goto unless the code is reshaped first.

| Left (2026-10-19) | About | What it needs |
|---|---:|---|
| Forward out of several nested blocks | 630 | The join block copied, or nested under a combined condition |
| Backward into the middle of a loop (a second entry, irreducible) | 590 | Node splitting |
| Forward out of a loop past more than one block | 450 | The exit code copied into the loop |
| Into a sibling block | 260 | As the first row |

### The plan, and what became of it

Extend, do not replace: where `selectGoto()` would give up, reshape the stuck region so the rules can fold it, and mark a goto only
if that fails. Each step sits behind a switch for A/B runs and is its own fork change.

1. **Loop exits past code** (about 450): **tried and dropped, 2026-10-21.** C18 widened to a region of up to 8 blocks, run as a
   per-function trial. A function that printed gotos was analysed again with the wider reading, and the one with fewer gotos was kept.
   - Corpus gotos 5,034 to 5,032; on the open-source bench (1,346 functions) the gotos the decompiler adds 460 to 458.
   - A first count said 460 to 297 and was false. The trial of lua's `luaV_execute` (169 gotos) failed and the empty text, with no
     gotos, was kept, so the function was lost, not improved.
   - A trial must fall back to the first reading when it fails, and must not run on a function whose first analysis is already slow.
   - **Choosing among readings the core already has does not move the count; the stuck regions have to be reshaped.**
   - Every count of fewer gotos is checked against the functions it comes from.
2. **Out of nested blocks, into a sibling** (about 890): not built. Copy a small join block per way in (within a growth budget) or
   nest it under the combined condition (`if (a && !b)`) where that can be evaluated again safely. No flag variables: making
   variables this late is the riskiest change.
3. **Loops with a second entry** (about 590): not built. Node splitting, copying the loop from the second entry to the head, with a
   size limit above which the goto stays.
4. **Authentic gotos:** not built. A `goto cleanup` (one label reached only from error paths) is kept; the source is to read as
   written. The last few hundred gotos are likely the ones where a goto is the clearest C.

A step counts as safe when all of these hold:

- Gotos by class are no worse in any module, and there are no new failures.
- One thread and four agree.
- Behaviour holds on KERNEL32, GDI32 and USER.
- A synthetic set of small C programs passes (one shape each, compiled, decompiled, recompiled, run against the original).
- For 16-bit, the Win16 gate and the VM pass.

First target: half of the 1,980.

## Checking the SLEIGH descriptions

Every instruction becomes p-code through a SLEIGH description, so a wrong description poisons every later analysis. The 2026-10
checks against Unicorn and the chip documents, the bugs they found and what runs today are in
[Decompiler core](decompiler-fork.md#checking-the-sleigh-descriptions).

## Settings and switches

The command is `codebreaker convert FILE --decompile` (older name `decompile`); `codebreaker settings` lists the settings.

| Name | What it does |
|---|---|
| Setting `struct_recovery` | `off`, `32` or `all` (default `all`); sets `CB_STRUCTS` |
| Setting `threads` | Functions analysed at once in one process; unset is one thread; sets `CB_THREADS` |
| `CB_MEMORY_MB`, `CB_FUNCTION_SECONDS`, `CB_MAX_STEPS`, `CB_MAX_INSTRUCTIONS` | The governor's limits: 1536, 120, 400,000,000, 20,000 then 200,000 |
| `CB_L2` | Writes each function's L2 tree beside its C; the host asks for it whenever the C is to come from the tree |
| `CB_FRAME16` | 16-bit locals laid out as the original's frame, statements shaped as Microsoft C 8 writes them; off |
| `CB_LANGUAGES` | The folder of language files |
| `CB_TRACE` | Debugging output: what the analysis is doing |
| `CB_CRASH_TRACE` | Debugging output: where a crash happened |
| `CB_DEBUG_STRUCTS` | Debugging output: how each access's address is made |
| `CB_DUMP_PCODE` | Debugging output: a function's final p-code |
| `CB_PROGRESS_FILE` | Debugging output: a line per finished function |

`CB_FRAME16` was measured 2026-10-30 against Microsoft C 8.00c rebuilding SUWIN's 779 functions: 37 identical with every setting. The
switch gained no function and lost none, so it stays off for Microsoft C 8 modules.

## What is next

The order decided 2026-10-17; the finished parts are above.

1. The phase 1 follow-ups: jump-table forms the core mis-sizes, GDI32's failures, COMMAND.COM's speed.
2. **Segmented addresses in the core.** A far pointer is a type (selector:offset); DS and SS are known values per function; reads
   through ES and DS print as such. Part of this is in the L2 types ([L2](l2.md)) and changes C6 and C20; the repair passes this
   was to retire have mostly moved onto the L2 tree instead of into the core.
3. Frames as structures, Win16 conventions, system calls as functions (INT 21h, 2Fh and 31h by AH/AX; VxD `int 20h` services),
   real mode (`seg*16+off`), and function discovery in the core instead of the describer.
4. **Constraint-based type recovery** (Retypd/TIE style) in place of heuristic propagation, first for the structure and far-pointer
   cases.
5. Goto-free structuring: steps 2 to 4 above, once types settle.
6. Later: machine-learning names and type suggestions, layered on verified output and never changing its behaviour.

### The new core that was not built

A **new core** was the second track of 2026-10-17: a Rust engine built one subsystem at a time (p-code lift, data flow, types,
structuring) beside the Ghidra core. It would replace the core only where it matches or beats it on every corpus function, with one
SSA IR end to end, incremental, parallel by default. **No Rust engine exists in the repository.**

Ideas to weigh if it starts:

- Datalog for points-to.
- E-graphs for simplification.
- Sandboxed WASM plugins.
- A time-travel debugger.
- SLEIGH generated from vendor specifications (ARM ASL, RISC-V Sail, Intel XED).

## Status

- **Built and in use:** the governor and bounded analysis, parallel analysis, structure recovery (default `all`), changes C1 to C24,
  PrintL2, and the checked x86-16, x86-32, PowerPC and 6502 descriptions.
- **Not re-measured:** every count above (gotos, structures, speed) is from 2026-10-17 to 2026-10-19 on the old corpus. The scripts
  that produced them are gone and no command rebuilds that comparison; a before and after check of a fixed corpus is a gap to
  fill. The unit tests are what guard changes now.
- **Open:** the goto classes in the table above; GDI32's failures and COMMAND.COM's speed; frames, calling conventions and system
  calls as core features; constraint-based types.
- **Names:** unless a symbol, an import or a signature names them, functions are `sub_<address>`, structure members `f_<offset>` and virtual
  functions `vf<slot>`. The output is readable C, not the original authors' names.
- **Numbering:** the old structuring plan named its steps C19, C20 and so on, but those numbers went to other work (C19 to C24); the
  next structuring change takes C25.

The full record, as of 3.0.0: [CORE_ROADMAP.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/CORE_ROADMAP.md),
[STRUCTURING_PLAN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/STRUCTURING_PLAN.md),
[SLEIGH_VERIFY.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/SLEIGH_VERIFY.md).
