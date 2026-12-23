[Documentation](../README.md) / Development

# Speed

Speed is a product requirement: a slow rebuild or a slow test is a bug. This page says how CodeBreaker's speed is measured, what the
numbers were when last measured, what was learned fixing it, and what is still open.

## At a glance

| Question | Answer |
|---|---|
| How do I time a module? | `codebreaker measure <module>`, once cold and once warm. |
| What must a speed change prove? | The same answers as before: identical database rows, identical file hashes, a unit test per shortcut. |
| Where does the time go? | In the 32-bit judge: thousands of emulator runs per module. |
| What is the biggest open gain? | Branch-logged and shadow runs, about 15 to 20% of judge time. |
| How exact are the numbers? | About 20%: they were taken on a shared machine. |

**Jump to:** [How speed is measured](#how-speed-is-measured) · [What a speed change must prove](#what-a-speed-change-must-prove) · [Where a measure's time goes](#where-a-measures-time-goes) · [Lessons worth keeping](#lessons-worth-keeping) · [Latest results](#latest-results) · [Open opportunities](#open-opportunities)

## How speed is measured

- **`codebreaker measure <module>`** reconstructs and judges one module and prints the stage split:
  `(Ns: decompile Ns, build Ns, judge Ns)`. Run it in a fresh state folder for a cold time and again at once for a warm time.
- **`CB_PROFILE=1`** adds a table of the judge's stages on stderr (`Kernel/Core.Base/include/base/stage_timer.hpp`): seconds summed over every thread,
  and calls. Off, a timer costs one cached boolean. A judging worker is a process of its own and prints its own table.
- **Writers:** `cb_tests_source --filter source.writers_speed` with `CB_WRITER_SPEED_FILES=a;b` and `CB_WRITER_SPEED_OUT=<folder>`
  writes each file as source, builds it again, and prints one line per file: seconds, and the SHA-256 of the source and of the
  rebuilt file, so two runs can be diffed.
- **`Tools/Scripts/src/prof_sampler.cpp`** is an in-process sampling profiler: add it to a harness built with debug information.
  `PROF_FOCUS=<fn>` lists a function's callers.
- **Noise.** Timings here were taken on a shared machine, usually with other builds running, so a single number is good to about
  20%. Compare before and after back to back, and keep the same load.
- **The gate** runs 8 jobs (`CB_GATE_JOBS`); parallel work in the program follows `CB_JOBS` or the processors minus two, and
  `low_load` (or `CB_LOW_LOAD`) holds it to four.

### Other timing tests

These print their numbers and do not check them.

- `pcode_cpu_bench_test`: the p-code emulator against the own core on the 6502 and Z80.
- `asset_bench_test`: Xbox asset readers (`CB_XBOX_BENCH_DIR`).
- `fixes_speed_test`: Java text passes; a loose bound that catches an accidental quadratic.
- `port.arith16.bench`: `CB_BENCH_JSON`, `CB_BENCH_SOURCE`.
- `CB_P2_TIME`: the old-C port's passes.
- `cb_sdk_bench`: times each SDK call against the internal call it wraps. The SDK may not add measurable cost.

## What a speed change must prove

A faster program must give the same answers. The proof used so far:

- **For the judge:** the program database dumped before and after for each module (every function's address, signature, verdict,
  reason, limits, detail), identical row for row. One count is normalised, `paths=N` in the limits, which varies from run to run on
  unchanged code.
- **For the writers:** the same SHA-256 for every source and rebuilt file.
- **For every new shortcut:** a unit test, checked against the slow way on a toy input.

## Where a measure's time goes

Measured 2026-11-14 with a fresh state folder (cold), then again at once (warm). The 32-bit rows are after the kept-machine change
described below (before it, mpr.dll took 42-59 s and msacm32.dll 53-65 s cold).

<details>
<summary>Cold and warm times of six workloads (measured 2026-11-14)</summary>

| Workload | Functions | Cold wall | Warm wall | Warm judged |
|---|---:|---:|---:|---:|
| lz32.dll (32-bit thunk) | 39 | 2.4-3.2 s | 1.1 s | 0 |
| mpr.dll (32-bit, 40 KB) | 227 | 25-35 s | 1.2 s | 0 |
| msacm32.dll (32-bit, 92 KB) | 273 | 38-48 s | 2.5 s | 0 |
| lzexpand.dll (16-bit) | 46 | 4.9 s | 0.3 s | 0 |
| commdlg.dll (16-bit, 98 KB) | 207 | 26 s | 1.7 s | 0 |
| PS1 programs (50 to 203 functions) | 50-203 | under 0.6 s | under 0.5 s | 0 |

</details>

What this shows:

- A warm re-run judges nothing; what remains is decompiling again (1 to 2.5 s).
- Judging is already parallel. The 32-bit lane shares names between the parent and up to four worker processes
  (`engine/lane_kit_workers.cpp`), and the 16-bit lane uses `judge_threads`. Results are kept by signature and by object-code digest,
  and the original's fingerprints are kept across runs.
- PS1 is not a speed problem. The 16-bit lane's 17 s on commdlg.dll (0.09 s per function, already threaded) is not worth chasing.

### The 32-bit judge is the cost

On mpr.dll before the change, per process, `judge.function` took 34 s. It was made of three parts:

- the original's runs: 15-18 s (1,900-3,100 uncached);
- the rebuild's runs: 6-9 s;
- the path explorer's observed runs: 9-12 s.

That is 5,000 to 7,000 emulator runs per process, about 145 per function. After the change it was about 15 s on mpr.dll and 16 s
on msacm32.dll. What is left of msacm32.dll's 38-48 s is decompile (11 s) and build (4 s), both serial and before judging starts.

## Lessons worth keeping

### A run on a kept machine must not throw away translated code

About 95% of a run's time is inside Unicorn's start call. An ordinary run took 4 to 5 ms for about 700 instructions, a fixed cost
that did not scale with the work, because the translated code was dropped again and again:

- Unicorn drops its translated code when a code hook is added, and a run ended by `uc_emu_stop` costs the next runs their
  translation (measured: 28 microseconds for a 100-block function run to its end address, 830 when the same run is ended by a stop
  from a hook).
- Every run put its hooks on and took them off. Every run that had to go one instruction at a time stopped the engine, added the
  instruction hook, flushed, and started again. In msacm32.dll 40% of the runs were such runs.

The fix is in `Subsystems/Emulator/src/native_trace.cpp`:

1. `HookHost`, kept by each machine: hooks stay on the engine between runs while the runs ask for the same set. Plain runs fell from
   4-5 ms to 0.15-0.6 ms.
2. The instruction hook stays on too, unarmed. A run that must go one instruction at a time arms it and goes on where it is.
3. Machines are kept apart by whether they log branches, up to six kept machines.
4. Translated code now outlives a run, so `forget_code` throws away what was translated from a page the host wrote. Unicorn does
   not drop code for host writes. Without this, a call into scratch memory ran stale code and one function's verdict changed from
   run to run. A test covers the mix.

### Look for quadratic copies in shared code

The first pass of the ARM, MIPS and 68000 assemblers copied the whole label table for every instruction that names a later label.
Fixing that one function (`assemble_with_guesses`, `build/asm_text.hpp`) was 98% of the writer time for the 3DS and PSP, and the
same code serves a dozen other console writers.

The Switch writer re-walked all found code for each candidate; `walk_beyond` walks only what is new. Memory: one bit per byte
(`ByteMarks`) instead of a tree node per byte.

### Independent checks go on the pool

The per-instruction "does this text assemble back to its word" check is independent, so it runs on `parallel_for` and is filed in
address order. The AArch64 assembler's second pass assembles side by side; the first fault in line order is still the one reported.

### Keep the cache's keys honest, and the cache cheap

A compiler or assembler result is keyed by the bytes of the tools and files that went in (never a path or a date). That includes
the stem, the INCLUDE headers, and the compiler's environment variables; missing inputs once served one module an object that named
another module's file.

- A kept object is rewritten for the folder it is used in (`omf_here`), so the linked file is identical to a fresh build.
- The cache keeps each entry's time of use in a table of its own, so renewing it never rewrites a result.
- It uses a hardware CRC-32C for the entry checksum (a bytewise CRC made a 100 KB read three times slower).

### Things measured while the code moved from Python to C++

Measured 2026-11-10 to 2026-11-13. The Python program is gone, so the comparisons with it cannot be repeated:

- The system heap was about a quarter of the typed ports' CPU. A per-thread free-list allocator for small blocks (16-byte classes
  up to 1 KiB) cut one port's CPU from 52 to 39 s. It lives in `Shells/CodeBreaker.App/src/app/allocator_main.cpp`, and only in the programs, never in a
  library.
- A regular-expression engine needs an ASCII path (a one-character instruction tests a byte from a table, no UTF-8 decode), a check
  of the literal after a greedy loop, and an inline backtrack stack. `^#define` over 14.6 MB went from 454 ms to 21 ms (CPython:
  283 ms), and 500 searches from 33 s to 0.3 ms.
- Do not cache a hash in every string: it grew each string by 16 bytes and deep recursive code overflowed the stack.
- Answering through JSON costs more than returning typed structs: the analyses got 1.2 to 2.5 times faster when the engine stopped
  writing every decoded instruction as text and reading it back.
- RSA 1024-bit modular exponentiation took 295 ms before it was fixed; 0.97 ms after (CPython: 4.07 ms).
- Of 65 timed harnesses (2026-11-10), 43 ran faster than Python, 8 the same and 14 slower; the median was 1.5 times faster. Each
  slow one had a stated cause, and the causes above were the fixes. The Python it was timed against is gone.
- A program that mostly waits on other programs (a compile, `objdump`, a DOS emulator boot, `wasm`) is bound by them, whatever
  language drives it. Count process starts before optimising the driver.

## Latest results

| Date | What | Before | After |
|---|---|---:|---:|
| 2026-11-14 | mpr.dll judge CPU per process (kept machines) | 34 s | About 15 s |
| 2026-11-14 | msacm32.dll judge CPU per process | 35 s | About 16 s |
| 2026-11-15 | PSP EBOOT.PBP source writer (14,975 functions) | 185 s | 3.4 s |
| 2026-11-15 | 3DS Universal-Updater.3dsx writer (5,629 functions) | 102 s | 3.2 s |
| 2026-11-15 | 3DS FBI.3dsx writer (4,221 functions) | 25 s | 1.5 s |
| 2026-11-15 | Switch NX-Shell.nro writer (14,580 functions) | 44 s | 6.8 s (peak memory 1,297 to 1,136 MB) |
| 2026-11-15 | Switch ftpd.nro writer (2,357 functions) | 3.0 s | 1.5 s |
| 2026-11-15 | Wii U SuDokuL.rpx `measure` (6,645 functions) | 528 s | 5.5 s |
| 2026-11-30 | Emulators' floating-point add, subtract, multiply and divide | 1.68 ns per dependent add | 0.74-0.79 ns (a plain add: 0.74) |

On 2026-11-30 the floating-point operations were changed to do the operation first and apply the ARM manual's NaN rule only when
the result is a NaN, in a function of its own kept out of line. The results are the same bits as before on 16 million cases with
MSVC, clang-cl and GCC. The ARM, PowerPC and SH-4 emulator tests take 30.4 s against 30.3 s with the earlier code.

## The disassembler against Zydis (the speed program, from 2026-12-18)

The goal: CodeBreaker's x86 reader faster than Zydis, as accurate, and reading every newer instruction set. The comparison it starts
from is `work/zydis-compare/REPORT.md` (Zydis 5.0, Capstone 5.0.7 and the SLEIGH reader on 11 million real instructions); it is
measured with that folder's `Compare3.exe --bench`, and the reader alone with `x86prof` (below).

**Where `Reader::at()` spent its time** (64-bit, 2 MB of ntdll, ucrtbase and D3DCompiler_47; a sampling profile): text 54% -- two
`ostringstream`s made for every instruction, and the hex and names written through the stream's formatting; the p-code made only to
find how control leaves the instruction 31%; decoding (`Sleigh::resolve`, the decision tree) 21%; heap traffic about 25% across them,
a map insert per instruction among it.

**Done (round 1):** the streams are made once per thread; an instruction whose parse tree has no constructor whose p-code can take
control falls through without its p-code being made (most instructions; anything that could differ -- a context change for the
instructions after it, a delay slot, a constructor with no p-code, an unaligned address -- still makes it); hex and names go straight
to the stream's buffer; the text is written to a string kept per thread and reaches the reader as views (one copy, not three); the per-instruction map of the bytes each parse
was made from is gone (a parse keeps its bytes: `Sleigh::staleParse`). `Reader::at` also takes a `Part`: `Text` (no flow) and
`Length` (the length alone, for a sweep). Output is the same on 1.39 million instructions (`x86prof dump`, before and after).

| | before | after |
|---|---:|---:|
| 64-bit, `at()` | 0.66 M insn/s | 1.93-1.98 M insn/s (3.0x) |
| 32-bit, `at()` | 0.68-0.71 M insn/s | 2.41-2.62 M insn/s (3.6x) |

(A and B run alternately on the same machine; other sessions' builds make any one run noisy, so the pairs are what to compare.)
Zydis, for the same work (decode and text): 6.2-9.4 M insn/s; decode alone 14-23 M insn/s.

**Done (round 2): the reader keeps what it read.** 72% of the instructions of the three 64-bit DLLs repeat bytes read before. `at()`
keeps each instruction whose reading does not depend on where it is (no constructor of its tree reads `inst_start`, `inst_next`
or a flow's destination in its operands, text or p-code: so not a relative branch, a call or a RIP-relative operand), under its
bytes and the context, in a trie a root per context; the same bytes are then answered from it. The key is every byte the decoder
looked at, not only the instruction's own: x86's `9B` is WAIT alone and the first byte of FSTSW before an FNSTSW, so its reading
looks at the byte after it. A parse counts how far its reads reached (`ParserContext::getReach`); a pattern block reads whole words
but counts only the bytes its mask compares. `Reader::drop_kept` forgets it all, and `x86prof` drops it before each pass, so the
numbers are of reading, with hits only from repeats inside the 2 MB:

| | before both rounds | after round 1 | after round 2 |
|---|---:|---:|---:|
| 64-bit, `at()` | 0.58-0.66 M insn/s | 1.93-1.98 | 2.99 (about 5x) |
| 32-bit, `at()` | 0.62-0.71 M insn/s | 2.41-2.62 | 3.82-4.24 (about 6x) |

A bug found on the way: an instruction longer than the 16 bytes a parse loads (`67` x13 then `68` and an imm32) took its last bytes
from whatever memory followed the parse's buffer, so the same bytes read differently from run to run. The buffer now has 8 zero bytes
after it (a decision may read a token that starts in the instruction and ends past it), and an instruction longer than 16 bytes is
refused, as Zydis and Capstone refuse it.

**Done (round 3): tables and shapes** ([design](../design/sleigh-compiled.md)). The description is read from flat tables instead of
the runtime's objects, and an instruction read before with other numbers in it is answered from its shape. Side by side with Zydis
5.0 and Capstone 5.0.7 in one run of `Compare3 --bench` on 2026-12-21 (the median of five passes, 2 MB of code per mode; the machine
was 85% busy with other work, so compare within a column and not with the tables above):

| M insn/s | 64-bit | 32-bit |
|---|---:|---:|
| Capstone, decode and text | 3.34 | 3.50 |
| Zydis, decode and text | 5.75 | 6.28 |
| **`at()`, nothing kept from the pass before** | **9.27** | **11.43** |
| **`at()`, with what it kept** | **14.61** | **13.33** |
| Zydis, full decode, no text | 8.00 | 10.44 |
| Zydis, minimal decode (length and mnemonic) | 12.99 | 16.04 |

So for an instruction as text the reader is 1.6 to 1.8 times as fast as Zydis on code it has not seen, and 2.1 to 2.5 times on code
it has. `at()` also gives how control leaves the instruction and where to; it does not give Zydis's structured operands (`detail()`
does, see below). Zydis's minimal decode, which makes no text, is still faster than a first `at()`.

**Next:** nothing in the decompiler stands out. Making p-code is 6 to 9% of a decompile; no function of the core has more than 8% of
the time to itself (`decprof`, below). What is left is in doing less: fewer passes over a function, not faster ones.

**Done (2026-12-22): starting.** A description was decoded whole by every thread of the decompiler and every reader (64-bit x86: 11 MB, 190 ms,
and 84 ms to take down again), and a reader then made its tables (65 ms) for its first instruction. Now the file is unpacked once for a
process, and p-code and decision branches are decoded when they are first reached (C27 in [the fork's record](../design/decompiler-fork.md));
the tables are made once for all readers, and only when one of them has read 20,000 instructions. Medians or best of alternating runs, 64-bit
x86, with the same output:

| | Before | Now |
|---|---:|---:|
| A reader made and one instruction read (`x86prof load`) | 345 ms | 71 ms |
| `decompiler.exe`, 1 function | 262 ms | 124 ms |
| `decompiler.exe`, 40 functions on 6 threads | 1,041 ms | 435 ms |
| its peak memory, 40 functions on 6 threads | 429 MB | 108 MB |

What is left of a start is mostly the 25,000 operand symbols, and finding where each part of the description ends.

**Done (2026-12-22): the decompiler's small blocks.** The engine makes and frees many small objects; blocks up to 1,024 bytes now come from
lists kept per thread (`small_blocks.hh`), and the memory budget is told every 64 KB, not at each. Output is the same byte for byte. One
thread: 26 to 30% less CPU time (`mpr.dll` 17.7 to 13.1 s). Six threads: 1.8 to 2.4 times as fast, since they no longer wait for one heap.

**Done (2026-12-22): the decompiler's lists and sorted sets** (C28 in [the fork's record](../design/decompiler-fork.md)), **and a profiled
release.** `Tools/Scripts/src/speed/profiled_decompiler.cmd` makes `decompiler.exe` with link-time code generation and a profile of itself
at work on `winmm.dll`, in about two minutes; `package_release.cmd` runs it, so a release has it and an everyday build does not. Processor cycles
for functions of `mpr.dll`, which the profile did not see (the mean of the best three of six alternating runs), with the same output:

| | Before | C28 | C28, profiled |
|---|---:|---:|---:|
| 64-bit, 186 functions, one thread | 4,827 M | 4,305 M (1.12x) | 3,754 M (1.29x) |
| 32-bit, 209 functions, one thread | 6,655 M | 6,105 M (1.09x) | 5,392 M (1.23x) |
| 64-bit, 186 functions, six threads | 5,654 M | 5,234 M (1.08x) | 4,459 M (1.27x) |

Tried and left out, each with the same output but 1% or nothing gained: an operation's inputs kept in the operation itself; the passes over all
Varnodes in the order they were made, fetched ahead; and a pool of rules that stops where the pass before made its last change.

**Done (2026-12-22): `detail()` from kept shapes.** Structured operands are filled in from the shape, as the text is: 3.7 times as fast on code
not seen before and 6.7 times on code seen. `x86prof dcheck` found no difference from the runtime in 2 million instructions (16-, 32- and 64-bit).

**Done (2026-12-22): APX and AVX10.2** (L16 in [the fork's record](../design/decompiler-fork.md)), with no change in reading speed beyond
the noise (best of three runs, before and after: 64-bit 10.5 and 10.7 M insn/s, 32-bit 12.1 and 12.6).

L14 and L15, on 2026-12-22, came at little cost in speed (M insn/s before and after, medians of 12 alternating runs: 64-bit 8.8 and 8.9, its
lengths 13.0 and 12.3; 32-bit 10.9 and 10.8, its lengths 17.5 and 17.0): the accuracy defects and the missing instruction sets, L14 and L15 in [the fork's record](../design/decompiler-fork.md). In the generated encodings, what Zydis and
Capstone both read and this reader does not fell from 7,166 to 0 in 64-bit code. (EVEX VNNI was never missing: the hits counted as
such have an EVEX bit set that only APX defines, and are most likely data.)

**The profiler.** `Tools/Scripts/src/speed/x86prof.cmd` builds `build\x86prof\x86prof.exe`: the reader compiled from source with
symbols. `x86prof <16|32|64> <at|text|length|detail|open|load|tables|dump|check|dcheck> <PE files>` reads their code sections (up to 2 MB), times five passes and samples
the last -- a thread suspends the worker every 100 microseconds and walks its stack (no administrator rights or kernel tracing) --
then prints the functions with the most samples, exclusive and inclusive. `dump` (with `X86PROF_DUMP=<file>`) writes every
instruction as read, to compare two builds; `check` reads every instruction by the tables and by the runtime and prints what differs; compiled with `X86PROF_BASE` it calls `at()` without a `Part`, for an older reader.

`decprof.cmd` builds `build\decprof\decprof.exe`: `decompiler.exe` with the same sampler. It takes a description (`describe_dll.ps1` makes one
from a DLL) and writes the C to stdout and the profile to stderr. `DECPROF_LINES` sets how many functions it lists,
`DECPROF_OF=<text;text>` shows who calls the functions with that in their names, and `DECPROF_AT` their source lines with the most samples. It needs
`CB_LANGUAGES` set to the languages folder.

## Open opportunities

By expected gain, from the last profile of the 32-bit judge:

1. **Branch-logged and shadow runs.** The code hook on the function's range is added per run, which flushes translated code each
   time. A full-range hook that ignores addresses outside the range, left attached, removes it. About 15 to 20% of judge time.
2. **Fewer runs.** The original's runs for the path explorer are made again by `run.observed` after `run.original` made the same
   inputs: the fingerprint and the branch log of one input are two runs. One run could give both, at the cost of the branch log's
   hook in the fingerprint run (measure first).
3. **Start the judging workers while the build runs.** They wait for the parent's build today; `Prepared` and the build are serial,
   5 to 10 s of a 50 s `measure` on larger modules. Share the platform-independent set-up across them.
4. **Cache the decompile of an unchanged module.** A warm re-run spends 1 to 2.5 s decompiling; across a sweep of 566 modules that
   is 10 to 20 minutes. The key is the problem: the decompile depends on the knowledge base, so the key needs its version.
5. **The writers.** For NX-Shell (6.8 s): the A64 assembler's first pass and second-pass assembling (2.9 s), the text check (1.4 s)
   and the listing (1.3 s). The ARM and MIPS assemblers' passes are still serial, because their first pass sizes instructions that
   name later labels.
6. **The 16-bit module build.** Measured 2026-11-05, before the compiler, assembler and linker were built into the program. Time it
   again with today's built-in compiler before acting on these numbers.

Details of item 6: rebuilding the 15 MINI.CAB modules took 4,617 s cold with 2 workers.

- Link rounds were 1,908 s, the gate 1,126 s and decompile 766 s.
- The largest single cost was two compiler starts per function (a compile and a flow check): 7,656 starts at 0.14 to 0.28 s each.
- A shared build cache and building modules side by side cut it to 3,817 s.

Not worth doing: the runs cut at the instruction cap (already 0.3 microseconds per instruction, and the cap is part of the verdict).

The full record, as of 3.0.0: [SPEED.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/SPEED.md),
[NATIVE.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/NATIVE.md) and
[TYPED_CPP_SPEED.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/history/TYPED_CPP_SPEED.md).
