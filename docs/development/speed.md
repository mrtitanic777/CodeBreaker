[Documentation](../README.md) / Development

# Speed

A slow rebuild or a slow test is a bug. This page says how speed is measured, what a speed change must prove, the latest numbers, the traps
learned, and what is open.

**Jump to:** [How speed is measured](#how-speed-is-measured) · [Proof](#what-a-speed-change-must-prove) · [Latest results](#latest-results) ·
[Lessons](#lessons-worth-keeping) · [Open opportunities](#open-opportunities)

## How speed is measured

- **`codebreaker measure <module>`** reconstructs and judges one module and prints `(Ns: decompile Ns, build Ns, judge Ns)`. Run it in a
  fresh state folder for a cold time and again at once for a warm time.
- **`CB_PROFILE=1`** adds a table of the judge's stages on stderr (`base/stage_timer.hpp`): seconds summed over all threads, and calls. Each
  judging worker process prints its own.
- **Writers:** `cb_tests --filter source.writers_speed` with `CB_WRITER_SPEED_FILES=a;b` and `CB_WRITER_SPEED_OUT=<folder>` prints, per file,
  seconds and the SHA-256 of the source and rebuilt file, so two runs can be diffed.
- **`tools/Scripts/src/prof_sampler.cpp`:** an in-process sampling profiler to add to a harness built with debug information;
  `PROF_FOCUS=<fn>` lists a function's callers.
- **The disassembler:** `tools\Scripts\src\speed\x86prof.cmd` builds `build\x86prof\x86prof.exe`, the reader compiled with symbols.
  `x86prof <16|32|64> <at|text|length|detail|open|load|tables|dump|check|dcheck> <PE files>` reads their code sections (up to 2 MB), times
  five passes and samples the last. `dump` (with `X86PROF_DUMP=<file>`) writes every instruction to compare two builds; `check` compares the
  tables against the runtime. The comparisons with Zydis and Capstone used a program that is not in the repository.
- **The decompiler:** `speed\decprof.cmd` builds `decompiler.exe` with the same sampler; it takes a description (`describe_dll.ps1` makes one
  from a DLL). `DECPROF_LINES`, `DECPROF_OF` (callers) and `DECPROF_AT` (source lines) choose the report; set `CB_LANGUAGES`.
- **A test or any other program:** `speed\testprof.cmd [program]` links the last Release build's objects again with function names, into
  `build\testprof`, and builds `testprof.exe`, which starts a program and samples it from outside:
  `testprof.exe -lines 30 -seconds 45 build\testprof\cb_tests.exe --filter NAME` (`-of NAME` lists a function's callers). Give the program's
  path with backslashes. `cb_tests --filter NAME --times` gives the seconds.
- **A whole run, every process of it:** `speed\flame.cmd` builds `build\flame\flame.exe` and copies of the programs that note who holds the memory.
  `flame.exe -out run.json -title "a build" -heap build\flame\heap build\flame\CodeBreaker.exe build FILE` measures processor time, real time, memory,
  disk and graphics card. `flame_page.html` draws it: write `[`, the file's text and `]` in place of its `/*RUNS*/[]`.
- **Timing tests** that print and do not check: `pcode_cpu_bench_test` (p-code emulator against the own core), `asset_bench_test`
  (`CB_XBOX_BENCH_DIR`), `fixes_speed_test` (a loose bound that catches an accidental quadratic), `port.arith16.bench` (`CB_BENCH_JSON`,
  `CB_BENCH_SOURCE`), `CB_P2_TIME` (old-C port passes), and `cb_sdk_bench` (each SDK call against the internal one: the SDK may add no
  measurable cost).
- **Noise:** other builds usually share the machine, so one number is good to about 20%. Compare back to back under the same load.
- The gate runs 8 jobs (`CB_GATE_JOBS`); parallel work in the program follows `CB_JOBS`, else processors minus two that the memory carries, and `low_load`
  (`CB_LOW_LOAD`) holds it to four.

## What a speed change must prove

The same answers:

- **Judge:** the program database dumped before and after for each module (address, signature, verdict, reason, limits, detail), identical
  row for row. One count, `paths=N` in the limits, varies between runs of unchanged code and is normalised.
- **Writers:** the same SHA-256 for every source and rebuilt file.
- **Every new shortcut:** a unit test against the slow way on a toy input.

## Latest results

### Disassembler (2026-12-21)

One run of the comparison with Zydis 5.0 and Capstone 5.0.7 (median of five passes, 2 MB of code per mode, machine 85% busy), in million
instructions per second. Compare within a column only.

| | 64-bit | 32-bit |
|---|---:|---:|
| Capstone, decode and text | 3.34 | 3.50 |
| Zydis, decode and text | 5.75 | 6.28 |
| **`at()`, nothing kept** | **9.27** | **11.43** |
| **`at()`, with what it kept** | **14.61** | **13.33** |
| Zydis, full decode, no text | 8.00 | 10.44 |
| Zydis, minimal decode (length and mnemonic) | 12.99 | 16.04 |

`at()` also gives control flow; Zydis's structured operands come from `detail()`. Zydis's minimal decode is still faster than a first
`at()`. Later changes (2026-12-22): `detail()` from kept shapes is 3.7 times faster on unseen code and 6.7 on seen code; added instruction
sets (APX, AVX10.2 and others) moved reading speed within the noise. The design is in [the disassembler](../design/disassembler.md).

### Decompiler (2026-12-22)

Starting (64-bit x86, same output):

| | Before | Now |
|---|---:|---:|
| Make a reader and read one instruction | 345 ms | 71 ms |
| `decompiler.exe`, 1 function | 262 ms | 124 ms |
| `decompiler.exe`, 40 functions on 6 threads | 1,041 ms | 435 ms |
| Its peak memory | 429 MB | 108 MB |

What is left of a start is mostly the 25,000 operand symbols and finding where each part of the description ends.

Per-thread lists for small blocks cut one thread's CPU time by 26 to 30% (`mpr.dll` 17.7 to 13.1 s) and made six threads 1.8 to 2.4 times as
fast. A release's `decompiler.exe` is also built with link-time code generation and a profile of itself
(`speed\profiled_decompiler.cmd`, run by `package_release.cmd`). Processor cycles for functions of `mpr.dll`, unseen by the profile, with the
newer lists and sorted sets:

| | Before | Now | Now, profiled |
|---|---:|---:|---:|
| 64-bit, 186 functions, one thread | 4,827 M | 4,305 M | 3,754 M (1.29x) |
| 32-bit, 209 functions, one thread | 6,655 M | 6,105 M | 5,392 M (1.23x) |
| 64-bit, 186 functions, six threads | 5,654 M | 5,234 M | 4,459 M (1.27x) |

Making p-code is 6 to 9% of a decompile and no function of the core has more than 8% of the time to itself, so what is left is doing fewer
passes, not faster ones. Tried with nothing or 1% gained: operation inputs kept in the operation; fetching Varnodes ahead; a rule pool that
stops where the last pass made its last change.

### `decompile`, the program's own share (2026-12-24)

`avifil32.dll` (32-bit, 775 functions), without the time of `decompiler.exe`: 14.0 to 9.8 s of processor time; `version.dll` as a whole,
4.1 to 1.6 s (machine shared, same output). The size of each import's arguments was found by reading its whole table of 7,279 rows
(`Store::authored_value` reads one), and the system's hash provider was opened for every hash.

Reading instructions was 1 to 9% of the program's own time in `decompile` and `pe-source`, so a faster first `at()` would not show there.

### `decompile`, memory and a second run (2026-12-27)

A whole `decompile` command, the same output byte for byte (17 files: 32- and 64-bit, 16-bit Windows, DOS, a VxD, C++):

| File | First run, memory | Again, processor time | Again, memory |
|---|---:|---:|---:|
| `avifil32.dll` (775 functions) | 420 MB, now 223 MB | 9.8 s, now 0.35 s | 420 MB, now 36 MB |
| `tracert.exe`, 32-bit | 176 MB, now 149 MB | 0.92 s, now 0.35 s | 164 MB, now 32 MB |
| `CLOCK.EXE`, Windows 1.01 | 199 MB, now 147 MB | 0.58 s, now 0.32 s | 134 MB, now 28 MB |

- **A finished source is saved** (`decompiler_saved.cpp`) under everything it was made from, with the digest of each fact read from the
  knowledge base; a run that was cut short is not saved. A kind of answer an `Environment` gives that is made from something new has to be
  named in `answers_from`, or be a recorded read.
- **A tree is asked itself, not written as JSON and read again** (`native_l2::Library` takes a node), and a tree read from a document shares
  its types: a type was a copy at every use, most of a tree's size.
- **A table is read where it is asked:** a prototype by its name (`KeptPrototypes`), the 10,000 runtime signatures a row at a time into 40
  bytes each (`Store::each`, `SignatureTable`).
- **Code that runs past the program's end stops there** (`Image::zerosFrom`, `flow.cc`): one wrong function of `vmouse.vxd` was followed
  through 20,000 instructions of zeros before it was given up, 320 MB and most of its time: 371 MB, now 66, the same C.
- **A stamp that is kept counts from 1970** (`fs::kept_time`): the file clock starts at another year with each compiler, so programs built
  with GCC and with Visual C++ made the table of prototypes again after each other, seconds of processor time each.
- **The guard:** `@most=MB,SECONDS` in `tools/tests/exe_gate/cases.txt` fails a command that takes more than about twice what it does now.

### Many programs, and the engine tuned (2026-12-28)

38 small programs of Windows 95 (2 to 90 KB), the same output byte for byte, one job at a time:

| | Processor time |
|---|---:|
| A start of `codebreaker decompile` for each | 141 s |
| `codebreaker decompile FOLDER` | 93 s |

148 programs up to 3 MB, eight side by side: 1,094 s one by one, 760 s together with the tuned engine.
How many run at once goes by `parallel::fitting_engines` and `process_megabytes`: eight files of Windows 95 on Windows XP with two processors and
512 MB took 508 s when each process counted for its whole budget (one ran at a time), 214 s now, in 245 MB for all processes together.

- **A start costs 2.6 s of processor time** however small the program: the tables of names, the signatures, the processor's description. Copies of
  the program (`engine/decompile_many.hpp`) read them once and take one program after the other; one that holds too much memory ends and another goes on.
- **What a module's calls and structures are read from is worked out once** (`KitEnvironment::method_names`, `recover_structures`), and an instruction of a
  16-bit program is decoded once (`Code16::decode`).
- **Compiling the engine by a record of itself at work gains nothing to count on.** With Visual C++ and a real record (332 functions), 662 other functions took
  as long as before in three runs each. `tools/Scripts/src/speed/tuned_engine.sh` does it for a GCC build; it now stops when nothing was written down, which
  is what happens today: the engine's processes are ended with the program that started them, before they write their record.
- **All of Windows 95 on a small computer's terms** (2026-12-29; the 32-bit program, `CB_LITTLE_MEMORY=1`, `CB_JOBS=1`, on a 64-bit PC): 1,352 files, 2 hours 16 minutes
  of processor time, 293,148 of 294,983 functions. About 1,440 of the others are the C runtime's, called by name.
- **A big program starts in a new process when memory is little** (`engine/decompile_many.cpp`): MSJT3032.DLL behind five others took 314 MB for all processes together,
  239 MB so.
- **A profile without the program's private symbols misleads:** it gave the time of unnamed functions to the nearest exported name (`Regex::match`, 60%
  of a 16-bit file's), which describing such a file does not use.

### Modules, writers, emulators

Measured 2026-11-14, cold and warm (`measure`, fresh state folder):

| Workload | Functions | Cold | Warm |
|---|---:|---:|---:|
| lz32.dll (32-bit thunk) | 39 | 2.4-3.2 s | 1.1 s |
| mpr.dll (32-bit) | 227 | 25-35 s | 1.2 s |
| msacm32.dll (32-bit) | 273 | 38-48 s | 2.5 s |
| lzexpand.dll (16-bit) | 46 | 4.9 s | 0.3 s |
| commdlg.dll (16-bit) | 207 | 26 s | 1.7 s |
| PS1 programs | 50-203 | under 0.6 s | under 0.5 s |

A warm re-run judges nothing; what remains is decompiling again. The 32-bit judge is the cost: about 145 emulator runs per function. The
32-bit lane judges in up to four worker processes sharing names with the parent (`engine/lane_kit_workers.cpp`), the 16-bit lane in threads;
results are kept by signature and object-code digest.

| Date | What | Before | After |
|---|---|---:|---:|
| 2026-11-14 | mpr.dll, msacm32.dll judge CPU per process (kept machines) | 34, 35 s | about 15, 16 s |
| 2026-11-15 | PSP EBOOT.PBP source writer (14,975 functions) | 185 s | 3.4 s |
| 2026-11-15 | 3DS 3dsx writers (5,629 and 4,221 functions) | 102, 25 s | 3.2, 1.5 s |
| 2026-11-15 | Switch NX-Shell writer (14,580 functions) | 44 s | 6.8 s (peak 1,297 to 1,136 MB) |
| 2026-11-15 | Wii U SuDokuL.rpx `measure` (6,645 functions) | 528 s | 5.5 s |
| 2026-11-30 | Emulators' floating-point add (dependent) | 1.68 ns | 0.74-0.79 ns (plain add 0.74) |

The floating-point change does the operation first and applies the ARM manual's NaN rule, out of line, only when the result is a NaN (same
bits on 16 million cases with MSVC, clang-cl and GCC).

### Tests (2026-12-24)

The longest tests, alone in the program, beside other builds that kept the machine about 90% busy:

| Test | Before | After | What was slow |
|---|---:|---:|---|
| Nintendo DS homebrew (DinoDS, 1,588 runs) | 126 s | 25 s | memory compared a byte at a time after each run (now `lane_kit::add_changes`, by blocks) |
| C to Java and back | 289 s | 100 s | clang's JSON: an object's members copied each time it grew (now `QuickReader` in `core/json`) |
| NASM corpus (234 runs, 317 MB) | 195-230 s | 155 s | the system heap |
| PlayStation 4 homebrew, part 2 of 4 | 210 s | 144 s | the system heap |

`cb_tests` now has the programs' small-block allocator, which every test gains from.

### The x86 assembler (2026-12-24)

A program written whole (`pe-source`, `ne-source`, `le-source`) is assembled once a round, and each time the assembler goes over the source four
times or more. mfc40.dll (199,210 instructions, two rounds and the last writing), the old and the new program one after the other:

| Step | Time |
|---|---:|
| before | 19.6 s |
| the lines of the first pass handed out again in the later ones (`Preproc::keep_lines`) | 15.0 s |
| the parsed form of a text kept (`Engine::parse`) | 11.6-13.4 s |

Both keep only what cannot differ: anything that said something, used a label or the current place counts up `Assembly::pass_dependent`, and
such a line is read or parsed again. MASM source is always read again (its lines use the sizes found so far). Tried with no gain that could
be measured: expressions of two terms held without the heap, labels looked up without copying the name, lines read in runs.

## Lessons worth keeping

- **A run on a kept machine must not throw away translated code.** About 95% of a run is inside Unicorn's start call. Unicorn drops
  translated code when a code hook is added, and a run ended by `uc_emu_stop` costs later runs their translation (28 microseconds for a
  100-block function run to its end address, 830 when a hook stops it). The fix (`subsystems/Emulator/src/native_trace.cpp`): hooks stay on
  between runs that want the same set (`HookHost`), the instruction hook stays on unarmed, machines are kept apart by whether they log
  branches, and `forget_code` drops what was translated from a page the host wrote (Unicorn does not; stale code once changed a verdict from
  run to run). Plain runs fell from 4-5 ms to 0.15-0.6 ms.
- **The x86 reader** was 54% text formatting (streams made per instruction) and 31% p-code made only to find control flow. It now keeps
  instructions whose reading does not depend on their address. The cache key must be every byte the decoder *looked at*, not the
  instruction's own (`9B` is WAIT alone or the start of FSTSW).
- **An instruction longer than the 16 bytes a parse loads** read past the buffer and gave different answers from run to run; such
  instructions are refused, with 8 zero bytes of slack after the buffer.
- **Quadratic copies in shared code.** The ARM, MIPS and 68000 assemblers copied the whole label table per forward reference; fixing one
  function was 98% of the 3DS and PSP writer time. One bit per byte (`ByteMarks`) beats a tree node per byte.
- **Independent checks go on the pool** ("does this text assemble back to its word"), filed in address order.
- **Cache keys** are the bytes of the tools and input files, never a path or date, including the stem, INCLUDE headers and compiler
  environment variables; a missing one once served a module an object naming another's file. A kept object is rewritten for the folder it is
  used in. Use-times are kept apart from results; the checksum is hardware CRC-32C (bytewise made a 100 KB read three times slower).
- **General C++ traps:** the system heap was about a quarter of some CPU time (a per-thread small-block allocator,
  `allocator_main.cpp`, in programs only); a regex engine needs an ASCII path, a literal check after a greedy loop and an inline backtrack
  stack (454 ms to 21 ms); a cached hash in every string overflowed the stack in deep recursion; answering through JSON costs far more than
  typed structs (1.2 to 2.5 times); RSA-1024 modular exponentiation took 295 ms before a fix, 0.97 ms after.
- A program that mostly waits on other programs (a compiler, `objdump`, a DOS boot) is bound by them: count process starts before
  optimising the driver.

### Memory

What made the big programs of Windows 95 fit a small computer (2026-12-27). CodeBreaker's own process with the engine's answers saved: USER.EXE 440 to
108 MB, KERNEL32.DLL 311 to 134. From nothing and with the engine's processes counted, USER.EXE went from 590 MB (the rest of this list) to 236 (the look ahead):

- **Measure where it is held** (a sampler that notes the stack at each new peak) before changing anything.
- **One function's tree at a time.** Who needs trees one after another reads them through
  `RunOptions::each`, or unpacks them from `Run::packed`; the C++ lane changes the trees it is given and copies none.
- **Say it once.** Types are shared between documents, register names and sets are interned (`analyze::Word`, `RegisterSet`), and a module is carved and its
  conventions read once for all who ask.
- **Look ahead before keeping.** Data taken for code decodes until the instruction limit: 370 MB of p-code to learn that a function fails
  (`FlowInfo::willExceedMaximum`). Past 1,000 instructions the flow is followed to its end first with only the lengths kept.
- **One copy for all the processes of a job** (`core/shared_block.hpp`, 2026-12-31). 15 judges each held the whole table of x86 instructions, 35 MB. It is a block
  with no pointers in it now, made by the first process that asks and mapped by the others: COMDLG32's build from 2,483 to 1,967 MB.
- **The allocator gives empty slabs back** to Windows. Before, the peak of the first step was held until the program ended.
- **`parallel::little_memory()`** chooses the slow, small way (under 1 GB, or `CB_LITTLE_MEMORY=1`). It may never change what is written: the gate's
  `decompile-little-memory-cost` case and a comparison of both ways guard that.

## Open opportunities

From the last profile of the 32-bit judge, by expected gain (not checked again since 2026-11):

1. **Branch-logged and shadow runs:** the range hook added per run flushes translated code. A full-range hook that ignores addresses outside
   the range, left attached, would remove that. About 15 to 20% of judge time.
2. **Fewer runs:** the path explorer's observed run repeats the original's run on the same input. One run could give both, at the cost of the
   branch hook in the fingerprint run (measure first).
3. **Start the judging workers while the build runs** (the serial part is 5 to 10 s of a 50 s `measure`).
4. **Cache the decompile of an unchanged module in the judge's lanes** too (1 to 2.5 s per warm run, 10 to 20 minutes over a 566-module
   sweep): `decompile` does since 2026-12-27.
5. **Writers:** the A64 assembler's passes, the text check and the listing; the ARM and MIPS assemblers' passes are still serial.

Not worth doing: the runs cut at the instruction cap (the cap is part of the verdict).
