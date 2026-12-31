[Documentation](../README.md) / Design

# The native decompiler

How CodeBreaker turns machine code into C, and the rules that keep that engine safe to change. Where the engine came from and every
change made to it is in [the fork's record](decompiler-fork.md); the tree it writes is described in [L2](l2.md).

## At a glance

| Question | Answer |
|---|---|
| What is it? | One decompiler for every native executable: Ghidra's decompiler core, kept as source in `kernel/Core.Decompiler/src/decompile/engine/core` |
| What does it write? | Each function as an L2 tree, then C from the C back end |
| What keeps it safe? | A governor (memory and time limits per function) and bounded analysis inside the core |
| Biggest limit | About 1,980 gotos were left on the test corpus (2026-10-19); the gotos and structure counts were not re-measured |

**Jump to:** [How it works](#how-it-works) · [Rules](#rules-every-core-change-follows) · [Bounded analysis](#bounded-analysis) ·
[Structures](#structures) · [Gotos](#structuring-and-gotos) · [Settings](#settings-and-switches) · [Open work](#open-work)

## How it works

![Inside the decompiler](../images/architecture/04-decompiler.svg)

The core is Ghidra's C++ decompiler (Apache 2.0), driven by our `engine/session.cc`. It was written for flat memory; Win16 is
segmented, DOS runs in real mode and VxDs call the system with `int 20h`, so the core was changed where that matters.
.NET and Java have their own decompilers ([.NET](dotnet.md)).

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

1. **Read.** The format readers take the file apart and `subsystems/Decompiler/src/describe*.cpp` writes a *description*.
2. **Decompile.** `decompiler.exe` turns each instruction into *p-code* through a SLEIGH description of the processor, then
   analyses and structures the function.
3. **Notes.** Before each function's C the program writes lines for what C cannot carry (`split_notes`, `decompile/decompiler.hpp`).
4. **Write.** The C back end writes the C from the L2 tree; for 16- and 32-bit x86 and PowerPC this is the only path, and a function
   it declines is reported as not decompiled. What a module decides over all its functions (globals' types, structures, the selectors
   a 16-bit module uses as values, declarations) is decided in `subsystems/Decompiler/src/c_text*.cpp`.

The SLEIGH descriptions are compiled `.sla` files in `engine/languages`, their source in `languages/src`. Every processor with one
shares the core, so the console and PowerPC lanes gain from every core fix. Windows x64 has its own text rules (`c_text_x64.cpp`).

### The description file

Text, one fact to a line, tab separated.

| Line | What it says |
|---|---|
| `arch` | The processor |
| `bytes` | Where the file's bytes sit in memory |
| `F` | A function's start, name and how it returns |
| `X`, `I` | Every import |
| `O` | A call's convention, and how many bytes it passes (-1: nobody could count them); a direct call that passes none names the function too, whose result stays known |
| `J` | The exact targets of a switch table |
| `R` | A return that is a jump |

A 16-bit module is a set of segments: segment 1 gets the selector 0x6803 (numbers programs do not use for anything else), then every 8, so an address is `selector * 0x10000 +
offset`. Describers exist for PE (x86 and PowerPC), NE, LE (VxD), DOS (MZ, COM, drivers, IO.SYS) and NES.

### The notes before each function

| Note | What it carries |
|---|---|
| `/*@G` | A global the function touches |
| `/*@P` | A pointer and its size |
| `/*@S` | A structure it recovered |
| `/*@L2 {...}` | The function as an L2 tree |

### Processes and cache

Functions are decompiled in processes of 64, as many at once as the machine's slots and memory allow. A process that dies part way
is restarted from the next function it had not written; a function it dies on at once is left out and reported. Results are cached
under a hash of everything they depend on (program, language files, description, each function's own lines), so a changed function
is decompiled alone.

## Rules every core change follows

1. **Compare before and after**, function by function, on a fixed set of functions. A change lands only when each difference is one
   it meant to make. The 2026-10 corpus was 11 modules, 6,813 functions (NE modules of MINI.CAB, PE kernel32 and gdi32, LE vkd,
   COMMAND.COM). Its script was Python and is gone, and no command rebuilds that comparison: a gap to fill.
2. **Behaviour, not text.** Where output must change, check it by running the original and the rebuilt code, as well as by eye.
3. **The machine stays up.** The governor is a hard backstop. Heavy work runs as one process at below-normal priority. (A
   `decompiler.exe` once reached 27.7 GB against a 4 GB page file and crashed the machine.)
4. **Fix the core, not the text after it.** The old way was 32 regular-expression passes over printed C, and most Win16 bugs were
   born in them. Teach the core or the L2 tree, then delete the pass.
5. **Mark and number every change** with a `CodeBreaker:` comment and an entry in [the fork's record](decompiler-fork.md). The next
   structuring change takes the next free C number.

## Bounded analysis

A wrong function start (middle of an instruction, data that decodes) sends analysis through flow that never ends, and its structures
grow with the square of what it saw. A bad function must fail early and cheaply.

**The governor** (`governor.cc`) counts every `new` and `delete`. A function over its memory budget (`CB_MEMORY_MB`, 1536) or its
time (`CB_FUNCTION_SECONDS`, 120) is ended and its failure written after its marker. A Windows job object adds a hard ceiling (the
budget plus 512 MB) for what the count misses.

**Inside the core** (change C1) the analysis asks at every point it can stop cleanly (between actions, between rule applications,
at each new op). A function past three quarters of the budget, or past `CB_MAX_STEPS` rule tests (400,000,000), fails like any
analysis error, and the next goes on in the same process. A function is first limited to 20,000 instructions
(`CB_MAX_INSTRUCTIONS`) and tried again with 200,000.

Causes of runaways found and fixed: a MULTIEQUAL behind another op kept an input for a removed edge (C2); jump tables sized from a
wrong range (C9; the description now gives each 16-bit `jmp cs:[reg+table]` its exact targets as `J` lines); and the time limit
being charged for the function run before on the same thread.

Open as of 2026-10-17, not checked again: other jump-table forms the core mis-sizes, GDI32's 38 failures, and COMMAND.COM's speed
(116 s for 536 functions, about ten times the NE rate).

## Parallel analysis

The setting `threads` (`CB_THREADS=N`) analyses N functions at once in one process; unset, one thread per process. Each thread has
its own architecture over one shared read-only image (C11). Measured 2026-10-18: identical output on all 11 corpus modules, 868 s on
one thread against 366 s on four, about three times the peak memory (USER 72 to 216 MB).

Each function starts from the description alone. It did not always: names and types of globals one analysis made stayed for the next,
so a function's C depended on what was decompiled before it. Keeping this true is what makes the per-function cache sound.

## Structures

Memory is typed by what each access reads, so a structure shows as `*(int4 *)(p + 8)`. `session.cc` ("Structures") recovers it from
the function's own accesses:

- Every load and store through `v + c` says `v` points at something with a field of that size at offset `c`. The address is followed
  back through constant additions, copies and, in 16-bit code, a near segment (entry DS or SS) or a far pointer
  (`les bx, p; mov ax, es:[bx+8]`).
- A variable gets a structure when its constraints agree: two or more fields, none overlapping or negative, never indexed by a
  run-time value (that would be an array). Gaps are padding; a pointer compared with a number is compared as one.
- The function is then analysed again and reads `p->f_8`, the structure reported as `/*@S name bytes off:bytes:type ... */` (C12 lets
  the core build it from known offsets). The structure's size keeps a frame's locals at their offsets, and the second analysis keeps the
  first one's global types.
- 16-bit code reached through a selector (`*MK_FP(sel, 0x3e)`) reads as one packed structure per selector; a selector that is a module
  global (KRNL386's) is one structure for the module.

The setting `struct_recovery` is `off`, `32` (32-bit x86 only) or `all` (the default), and is part of the cache key.

Measured 2026-10-18/19 (tools since removed): 2,349 structures with 9,096 fields in 1,701 corpus functions; `*(T *)(p + n)` 17,302 to
7,347. Of 25 exported parameters whose SDK headers declare a pointer to an SDK structure, 24 agree field for field. On KERNEL32 and
GDI32 no verdict got better or worse. In 16-bit, a few already divergent functions stopped compiling, and no function that behaved like
the original stopped. (OpenWatcom's `wingdi.h` declares `FONTSIGNATURE.fsCsb[4]` where Microsoft's SDK and GDI32 have `[2]`.)

## Structuring and gotos

`CollapseStructure` (`core/cpp/blockaction.cc`) folds the flow graph with shape rules (`ruleBlockCat`, `Or`, `ProperIf`, `IfElse`,
`WhileDo`, `DoWhile`, `InfLoop`, `Switch`, `ruleCaseFallthru`). When none fits, `selectGoto()` marks an edge as a goto and folding
goes on: every goto is born there.

Changes C13 to C18 copy a small tail onto the paths that jump to it
([C13 to C18](decompiler-fork.md#c13-to-c18-fewer-gotos)). On the corpus (2026-10-18/19) gotos went 6,923 to 5,034 (-27%) and gotos to
a bare `return` 225 to 26, with no module worse and no new failures.

About 1,980 gotos remained outside COMMAND.COM (hand-written assembly, whose C is never delivered). They are flows C cannot write
without reshaping the code:

| Left (2026-10-19) | About | What it needs |
|---|---:|---|
| Forward out of several nested blocks | 630 | The join block copied, or nested under a combined condition |
| Backward into the middle of a loop (irreducible) | 590 | Node splitting |
| Forward out of a loop past more than one block | 450 | The exit code copied into the loop |
| Into a sibling block | 260 | As the first row |

Lessons from the attempt on loop exits (2026-10-21, dropped):

- Widening C18 and analysing again, keeping the reading with fewer gotos, moved the corpus only 5,034 to 5,032. Choosing among
  readings the core already has does not help; the stuck regions have to be reshaped.
- A first count said 460 to 297 and was false: a trial that failed returned empty text with no gotos, which was kept, losing lua's
  `luaV_execute`. A trial must fall back to the first reading when it fails, and must not run on a function whose first analysis is
  already slow. Check every count of fewer gotos against the functions it comes from.

A structuring step is safe when gotos by class are no worse in any module, one and four threads agree, behaviour holds on KERNEL32,
GDI32 and USER, a set of small one-shape C programs still behaves after decompile and recompile, and (16-bit) the Win16 gate and a VM
pass. A `goto cleanup` reached only from error paths is kept: the source should read as written.

## Settings and switches

`codebreaker decompile FILE` or `convert`; `codebreaker settings` lists settings and `codebreaker help env` the variables.

| Name | What it does |
|---|---|
| Setting `struct_recovery` | `off`, `32` or `all` (default); sets `CB_STRUCTS` |
| Setting `threads` | Sets `CB_THREADS` |
| `CB_MEMORY_MB`, `CB_FUNCTION_SECONDS`, `CB_MAX_STEPS`, `CB_MAX_INSTRUCTIONS` | The limits: 1536, 120, 400,000,000, 20,000 then 200,000 |
| `CB_L2` | Writes each function's L2 tree beside its C |
| `CB_FRAME16` | 16-bit locals laid out as the original frame, statements shaped as Microsoft C 8 writes them; off (on 2026-10-30 it gained and lost nothing on SUWIN's 779 functions) |
| `CB_LANGUAGES` | The folder of language files |
| `CB_TRACE`, `CB_CRASH_TRACE`, `CB_DEBUG_STRUCTS`, `CB_DUMP_PCODE`, `CB_PROGRESS_FILE` | Debugging: progress of analysis, crash location, how each address is made, final p-code, a line per finished function |

The SLEIGH descriptions were checked against an emulator and chip documents; see
[the fork's record](decompiler-fork.md#checking-the-sleigh-descriptions).

## Open work

- The open runaway and speed items above; the goto classes in the table (half of the 1,980 was the first target).
- Segmented addresses as a type in the core (selector:offset, DS and SS known per function). Part is in the L2 types and C6, C20.
- Frames as structures, Win16 conventions, system calls as named functions (INT 21h, 2Fh, 31h; VxD `int 20h`), real mode, and function
  discovery in the core instead of the describer.
- Constraint-based type recovery instead of heuristic propagation.

Older plans at tag 3.0.0: [CORE_ROADMAP.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/CORE_ROADMAP.md),
[STRUCTURING_PLAN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/STRUCTURING_PLAN.md),
[SLEIGH_VERIFY.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/SLEIGH_VERIFY.md).
