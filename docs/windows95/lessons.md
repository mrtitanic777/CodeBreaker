[Documentation](../README.md) / Windows 95

# Lessons from the Windows 95 rebuild

What went wrong while rebuilding Windows 95's 16-bit modules from source, what the tool does about each problem, and what a person
still has to notice. Read it before rebuilding another module. Where the project stands is on [the Windows 95 page](README.md).

**Jump to:** [Status words](#status-words) · [Unsafe in C](#what-makes-a-function-unsafe-in-c) ·
[Calling contracts](#calling-contracts-and-results) · [Moving code](#moving-code) · [Fitting the layout](#fitting-the-originals-layout) ·
[Checks that lied](#checks-that-lied) · [VM bugs](#finding-a-bug-that-only-the-vm-shows) · [How to work](#how-to-work)

## Status words

- **Automatic:** the build handles it.
- **Detected:** the build notices and reports it.
- **Manual:** found only by booting and digging. Each is a backlog item for the tool.

Also: the **gate** is the build's check that runs a function's C beside the original's instructions and compares; a **fix-up** is a
loader record that patches a selector or offset into the code at load; a **kept function** is one whose original instructions are
shipped instead of its C.

## What makes a function unsafe in C

Hand-written assembly stays assembly. Beyond that, these shapes make a *compiled* function unsafe to ship as C. The build
(`decide_forced` in `subsystems/Build/src/module_build16.cpp`) keeps such a function as its instructions and records the reason in
`module.l2.json`.

| Shape | Why C cannot do it | Where |
|---|---|---|
| Fault-range table: three words (start, end, resume) naming instructions inside a function | the instructions must sit where the table says (KERNEL's `IsBadStringPtr` chain) | `subsystems/Decompiler/src/origin.cpp` |
| "DS keeper": `push ds`, call, `pop ds` without loading DS; the callee may change DS | C cannot promise to keep DS | `subsystems/Build/src/module_scan.cpp` |
| Hand-popped arguments, call-and-return stubs, argument-inserting thunks | not a C stack layout | `origin.cpp`, `subsystems/Decompiler/src/describe_ne_facts.cpp` |
| Reads ES as entered; passes the caller's CS | no C expression for either | `module_build16.cpp`, `module_scan.cpp` |
| Leaves a result the callers read in AX, DX, ES or flags that the C does not set | the C returns something else | `module_build16.cpp` |
| Reads a variable nothing sets (a register live in at entry) | the C reads an undefined value | `module_build16.cpp` |
| Its address is in a near-pointer table of the data segment | the table holds the old offset | `module_build16.cpp` |
| Its segment is 32-bit (GDI's flat-thunk segments 36 and 38) | thunk-compiler assembly | `subsystems/Symbols/src/flat_thunk.cpp` |
| No room: a fixed-size or self-loading segment and C bigger than the original code | the segment must keep its size | `decide_resident` in `module_build16.cpp` |
| The gate says its C differs | see [Checks that lied](#checks-that-lied) | `subsystems/Build/src/module_gate.cpp` |
| A whole-module run showed it wrong although the gate passed it | found by bisecting a boot | `config/build/kept_as_asm.txt` (empty on 2026-12-24) |

Two shapes were not what they looked like:

- **A `push` popped back before the return is a save, not an argument.** WIN87EM's `WEP` was described as taking a register argument,
  so the callee-pops count was wrong (`register_arguments` in `describe_ne_facts.cpp`). The reverse also happens: DS, SI or DI pushed
  at the start and never popped is an argument of the first call.
- **"Reads a variable nothing sets" is often not a live-in register.** In GDI and USER it was mostly the second word (DX) of a
  callee's DX:AX result, or a path where the original left AX as it came in.
  - Callers' reads of DX make a callee's result four bytes (`results()`; `CB_CALLER_RESULTS=0` turns it off).
  - A result left unspecified is written `return 0;` where no caller can read it (`unspecified_entry_result`).
  - The same for GDI's shared-body entries: `CB_DX_SHARED`, `CB_DX_UNSPECIFIED` (on by default; `=0` turns each off).

The DS rule was first a blanket. A caller of a function that leaves DS changed is fine as C when it loads its own data segment before
the call (`leaves_ds`, `loads_own_ds_before` in `module_scan.cpp`; `CB_NO_DS_OWN=1` turns the excuse off).

## Calling contracts and results

| Symptom | Cause | Now |
|---|---|---|
| "Invalid DPMI return" at boot | OpenWatcom passes arguments in registers by default; an unnamed `typedef int code();` did so for every indirect call | Automatic: every prototype names `__cdecl` or `__stdcall` (`subsystems/Decompiler/src/c_text_win16.cpp`). Still wanted: a lint |
| Caller's stack off after a call | the bytes a callee removes were guessed from the C | Automatic: `describe_ne_facts.cpp` reads `retf N`, hand-popped arguments, thunks (`forwards`) and the callers' consensus (`callers_say`); `subsystems/Verify/src/gate16/contract16.cpp` compares the cleanup |
| Results cut to 16 bits | a DX:AX result where DX comes from a segment register before AX | Automatic: `segment_in_dx` |
| Arguments shifted in far calls | callers decompiled before the callee was found | Automatic: callers are decompiled again |
| Wrong far reads | `*MK_FP(seg, p+2)` typed by a near cast | Automatic: typed by the pointer's element type |
| Stack records (WNDCLASS, BITMAP, PAINTSTRUCT) split or half filled | a structure passed by address looked like separate locals; aliases were cut off; `mov [bp-x], ss` stores were dropped | Automatic: `buffer_fields` (`subsystems/Language.L2/src/backends/c/passes2.cpp`); in the decompiler core the alias fix (`varmap.cc`) and the segment stores it keeps (`storesSegmentRegister`, `coreaction.cc`) |
| Registers clobbered across calls | Watcom used FS and GS as scratch | Automatic: `-zfp -zgp` (`subsystems/Build/src/functions.cpp`) |
| `__loadds` took effect too late | DS was loaded after the frame setup | Automatic |
| "Call to Undefined Dynalink" in KRNL386 | a self-loading module (its MZ part covers the whole file) got extra segments, which are never loaded | Automatic: its C goes into the original's segments; `STUBVERBATIM` and `SELECTORFIXUPS` keep the stub and chain the selector fix-ups |
| Windows calls with arguments in the wrong order | Windows functions are Pascal (first argument pushed first); the decompiler lists words as they lie on the stack | Automatic where every call of the module fits the SDK prototype (`subsystems/Decompiler/src/calls16.cpp`) |

## Moving code

A function rebuilt from C may not fit its old place. It then goes elsewhere in the segment and the old place is `int 3` filler, so
anything still reaching the old place runs the filler into the next function. These were the last USER failures, and none was the C.
A function keeps its own place when it fits; neighbouring places are joined only where the segment would pass 64 KB without it
(`CB_JOIN_HOLES` names segments to join anyway).

> [!IMPORTANT]
> When a function moves, every reference to its old offset must be symbolic.

| Symptom | Cause | Now |
|---|---|---|
| Raw near calls into a moved function | `E8`/`E9` bytes in code kept raw (reached only through a table) | Automatic: `raw_calls_into_holes` (`subsystems/Build/src/asm16.cpp`) |
| One window procedure in C kills Windows (`pop ds` takes garbage inside `CreateWindowEx`) | it was registered as a far pointer built in code (`mov [bp-18h], 1587h` plus a selector fix-up); only the selector moved | Automatic: `far_pointer_offsets` writes `offset SYMBOL` |
| Setup quits cleanly once three functions are C | a raw `call far 12:085E` (offset a number, selector a fix-up) | Automatic: `raw_far_pointers` |
| A helper renumbers segments | the runtime's long division was linked before the original's second data segment | Automatic: link order keeps the original's segment numbers, additions last |
| Far calls land in filler | a second entry point merged into the function before it | Automatic: `raw_far_entries` makes it a label or keeps the container as assembly |
| Functions that fail only together | far C that did not fit was put in a new segment, which renumbers every selector loaded after it | Automatic: a function stays in its own segment; a new one starts only past 64 KB |
| USER's BEAR306 and `sub_25_0429` window procedures break the boot as C though the gate passes them | a WNDCLASS built on the stack stores `lpfnWndProc` as two plain words; only the selector was symbolic | Automatic: `name_function_offsets_beside_selectors`, `name_function_pointer_stores` (`subsystems/Build/src/module_check.cpp`; `CB_FN_PTR_STORES=0` turns it off) |
| A moved function's offset kept as a number in a data segment | a near-pointer table | Automatic where found (2026-12-23): the word names its function, or the function starts there, or a jump to it does. Otherwise manual |

Still wanted: after linking, fail the build if a word equal to a moved function's old offset sits beside a selector fix-up or is used
as a call target.

## Fitting the original's layout

KERNEL, GDI and USER's segment 1 must keep the original's size. This was the largest class of kept functions (104 of 306 on
2026-11-23).

- **OpenWatcom writes a 14-byte Windows prologue** for a far function. A function that finds no room, and whose original had no
  Windows far prologue, is compiled again with `-zW` (`refit_without_prologue`, `windows_far_prologue` in `module_build16.cpp`).
- **A stub that takes parameters got a BP frame** whatever the flags (measured with every `-o` switch and convention). Fixed in our
  compiler: `NeedBPProlog` (`kernel/Core.BuildTools/src/build/x86cc/codegen/x86/shared/x86proc.cpp`) asks for BP only when an instruction
  names a stack parameter, so `mov ax,1 / retf 2` fits its 6 bytes.
- **An unneeded pad byte:** `-os` code is byte aligned, but the packer padded an object at an odd offset. `pack_holes`
  (`subsystems/Build/src/module_pack.cpp`) takes `word_aligned`; the 16-bit build passes false.
- **A budget, not a rule:** USER's segment 1 grown by about 1.5 KB still ran Setup; a larger growth did not. Whether to allow growth
  is open (the install gate, not `all15`, would have to decide).

## Checks that lied

| Symptom | Cause | Now |
|---|---|---|
| Hours of hunt results void | the VM verdict "screen is 640x480 graphical" counted Windows' error boxes as passes | Automatic: pass only on the License page's grey pixels, early exit on DOS or an error box (`subsystems/Verify/src/gate16/setup16.cpp`). It still reads pixels, not Setup's state |
| "Gated 0" while the gate crashed | worker processes crashed and "not run" was cached as "same" | Automatic: worker errors are shown; "not run" is never cached |
| Stale gate verdicts | the cache key held the function's C but not the descriptions of the callees the checker fakes | Automatic: keys include them and the gate's modes. Rule: audit a cache's inputs whenever its producer changes |
| The regression passed a build that faults | the harness pressed Enter in Setup's DOS phase, hiding the fault, and took a white error box for the Welcome dialog | Automatic: no keys before Welcome; an error box before it is `FAIL(error box before Welcome)` |
| "USER alone passes" while USER is broken | the original KERNEL's fault handler skips a faulting instruction; with our KERNEL it does not | Manual: judge by the CPU (any ring 3 #GP, #DE or #UD outside KERNEL's handlers in a QEMU `-d int` trace). No command does this |
| A "fix" blamed for a regression it did not cause | compared against the wrong baseline | Manual: run old, new and control in the same harness |
| The gate passes functions that break Windows | it runs one function with callees faked; it cannot see far pointers, init-time state or callee side effects | Detected only in the VM. Wanted: a gate that dumps the running VM and replays functions in it |

### What the gate cannot see

Three ideas for making it see more did not explain the two window-procedure failures (the cause was the stored offset above):

- **A model of Windows calls that fill a structure** (`BeginPaint`, `GetClientRect` and others; `fill` in
  `config/knowledge/models/win16.json`, on with `CB_FILL=1`). Moved no verdict.
- **A sequence gate** that runs a script of messages through one function and data segment (`judge_sequences` in
  `subsystems/Verify/src/gate16/isolated16.cpp`, `CB_SEQ`). It passed both functions, so state kept between messages was not the cause.
  Its `chain` mode, which also runs the module's other functions, is a lead, not a gate. Neither is on by default.
- **Reading the procedure's C against the original** found nothing, because the C was right.

Before relaxing the gate for a class of false alarms, prove it keeps its teeth with `codebreaker teeth <module>`.

## Finding a bug that only the VM shows

Static reading did not find the moved-offset bugs. What did:

1. **`qemu -d int`** on the failing run. Look for ring 3 exceptions: `v=0d` (general protection: faulting CS:IP and selector), `v=00`
   (divide), and **runs of `v=03`**, the filler of a moved function being executed.
2. **Name the code.** The CS base and limit in the log give the module segment (by length, then by its bytes in a memory dump). In the
   Setup VM, USER's selectors are `81Fh + 8 * segment`.
3. **Break in the live VM** through QEMU's gdb stub. Find the segment in the LDT by its bytes (mask fix-up sites), set breakpoints,
   log each call's arguments and AX/DX, and diff ours against the original. Attach **from power-on**: USER loads its bitmaps and icons
   before anything shows.
4. **Catch the fault:** a conditional breakpoint on the faulting instruction (BX = 0 at a `div bx`), then walk the BP frames (far
   frames keep the return CS at `[bp+4]`).
5. **Bisect by message** for a window procedure: keep the original under another name and let the C answer only chosen messages. About
   five boots find the case among 28.

Pitfalls:

- QEMU's monitor takes one client at a time (connect per command, read to the `(qemu)` prompt).
- An LDT copy read early is stale for selectors made later.
- An error box can look like "Setup's graphical screen".
- The VM runs without paging (CR0 = 11h), so linear equals physical.
- Bisecting with subsets of forced-assembly functions (`CB_ASM_ONLY`) is unreliable, because forcing a subset moves other functions.

> [!WARNING]
> A probe that writes to an I/O port does not work: the guest cannot execute `out` at ring 3, so the probe itself stops Setup. Log
> through memory instead (a ring buffer in a block the probe allocates, saved with the monitor's `pmemsave`), or use the gdb stub.

These steps were done with scratch scripts. No command does them yet.

## Bugs the boot gate cannot see

Reaching the License page never calls most of a module's code, and `build --check-source` compares the source form with the build,
not with the original. Bugs found only by reading the output against the original:

- **A field read as a byte.** The C back end read `*MK_FP(seg, &x->f)` as bytes where the original reads a word, so LZSeek past 255
  bytes was wrong (`far_target` in `subsystems/Language.L2/src/backends/c/passes.cpp`).
- **A store through a near cast.** In the medium model it stores through DS, not the far pointer's segment. A cast of a four-byte
  number, of far pointer arithmetic or of a field's address is written `__far` (`far_concat_casts`).
- **Two words paired as one far pointer when they were not** (`subsystems/Decompiler/src/farptr16.cpp`). Words are paired only at a
  far pointer of the SDK prototype.
- **`MK_FP(0, n)` is folded by Watcom to the near pointer `n`**, which it makes far with DS, so `MAKEINTRESOURCE` arguments came out
  as `DS:n`. Such calls keep their form (`calls16.cpp`, `globals16.cpp`).
- **Code no list names jumps into a function that became C** (`Function::raw_jump_into_a_hole`, `subsystems/Build/src/asm16.cpp`). Bytes no known
  function reaches are kept as they are, so a jump in them goes where it always went: into the filler left where the C was. WINOA386's 2:4670 does this
  to 2:4687, and every DOS window that closed fast crashed.
- **A 32-bit register passed as its lower half** (`registers_c_cannot_carry`, `subsystems/Build/src/module_scan.cpp`). The callee reads EAX, the C passes AX.
- **A rule that finds nothing says nothing.** The rules on calls in `module_scan.cpp` read instructions decoded without their operands, so no call had a
  target and none of them ever fired. When a rule's count over the corpus is 0, find out why; give each rule a test that must fire.

When a pass changes how code is *written* without changing a byte, prove the image is unchanged. When it changes code, run the gate
and `regress all15`, and read the diff against the original for functions the boot never reaches.

## How to work

- **Delete per-run disk images.** A boot test once leaked 650 MB a run and filled the drive. `regress` refuses to start under 30 GB
  free (`shells/CodeBreaker.App/src/app/regress.cpp`); `tools\Scripts\src\disk_guard.cmd` guards the build scripts.
- **A change to shared machinery breaks modules that had passed.** After any change to describe, origin, the C text, the decompiler,
  the build or a cache, run **all** MINI.CAB modules through `regress all15`, and say what was not re-verified.
- **A fix for one function's reason must not widen a class silently.** Prove each rule with `regress all15 --runs 2`, then
  `regress install`. A rule that moves a verdict for a third function sends that function back to assembly.
- **Cache every expensive step on its real inputs** (`kernel/Core.Base/include/base/cache.hpp`): cold rebuilds of USER cost minutes
  per step.
- **Stop a hunt before a shared change**, or it runs stale code.
- `regress` runs at most 3 machines (`--vms`, default 1) and stops only the machines it started.
- **Run one `regress` at a time.** The decompile slots (lock files, `kernel/Core.Base/src/budget.cpp`) are shared by the whole
  machine, so an install can wait behind other decompiles. Retry; do not kill it.

The full record as of 3.0.0: [WIN16_LESSONS.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN16_LESSONS.md),
[WIN95_COMPLETION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_COMPLETION.md).
