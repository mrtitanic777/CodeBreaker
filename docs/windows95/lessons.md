[Documentation](../README.md) / Windows 95

# Lessons from the Windows 95 rebuild

What went wrong while rebuilding Windows 95's 16-bit modules from source, what the tool does about each problem now, and what is
still left for a person to notice. Read it before you rebuild another module: each entry cost days the first time.

## At a glance

| Topic | The lesson | Where |
|---|---|---|
| Unsafe C | Some compiled functions cannot be shipped as C and are kept as instructions, with a recorded reason | [What makes a function unsafe in C](#what-makes-a-function-unsafe-in-c) |
| Moved code | When a function moves, every reference to its old offset must be symbolic | [Moving code](#moving-code) |
| Bad checks | A check that passes broken code is worse than none: measure the judge | [Checks that lied](#checks-that-lied) |
| VM-only bugs | Static reading missed them; the CPU's own exception trace found them | [Finding a bug that only the VM shows](#finding-a-bug-that-only-the-vm-shows) |
| Biggest open item | Setup's seven programs are all assembly, and SETUPX has 14 functions bisected with the cause unknown | [Status](#status) |

**Jump to:** [Status words](#status-words) · [Unsafe in C](#what-makes-a-function-unsafe-in-c) ·
[Calling contracts](#calling-contracts-and-results) · [Moving code](#moving-code) · [Fitting the layout](#fitting-the-originals-layout) ·
[Checks that lied](#checks-that-lied) · [VM bugs](#finding-a-bug-that-only-the-vm-shows) · [How to work](#how-to-work)

The work started in 2026-10 (the 15 modules of Setup's MINI.CAB reached Setup's License page on 2026-10-14 to 2026-10-17) and
continued through the 2026-11-14 audit and the conversion work after it. For where the project stands, see
[the Windows 95 page](README.md).

## Status words

Each entry is marked with one of these:

- **Automatic:** the build handles it with no one looking.
- **Detected:** the build notices and reports it.
- **Manual:** found only by someone booting and digging. Each "still manual" entry is a backlog item for the tool.

Words used below:

- **Gate:** the build's check that runs a function's C beside the original's instructions and compares what they do.
- **Fix-up:** a loader record that patches a selector or offset into the code when Windows loads the module.
- **Kept function:** a function whose C compiled but whose original instructions are shipped instead.

## What makes a function unsafe in C

A function whose origin is hand-written assembly stays assembly (the project's rule). Beyond that, these shapes make a *compiled*
function unsafe to ship as C. The build (`decide_forced` in `subsystems/Build/src/module_build16.cpp`) keeps such a function as its
instructions, and records the reason in the module's `module.l2.json`.

| Shape | Why C cannot do it | Where it is handled |
|---|---|---|
| Fault-range table: three words (start, end, resume) naming instructions inside a function | the instructions must sit where the table says; KERNEL's `IsBadStringPtr` chain is one | `subsystems/Decompiler/src/origin.cpp` (calls it assembly) |
| "DS keeper": `push ds`, call, `pop ds` without loading DS; the callee may change DS | C cannot promise to keep DS | `subsystems/Build/src/module_scan.cpp` |
| Hand-popped arguments, call-and-return stubs, argument-inserting thunks | the stack layout is not a C function's | `subsystems/Decompiler/src/origin.cpp`, `subsystems/Decompiler/src/describe_ne_facts.cpp` |
| Reads ES as entered; passes the caller's CS | no C expression for either | `subsystems/Build/src/module_build16.cpp` (`module_scan.cpp` for an ES result a callee leaves) |
| Leaves a result in a register the callers read (AX, DX, ES, flags) that the C does not set | the C returns something else | `subsystems/Build/src/module_build16.cpp` |
| Reads a variable nothing sets (a register live in at entry) | the C reads an undefined value | `subsystems/Build/src/module_build16.cpp` |
| Its address is in a near-pointer table of the data segment | the table holds the old offset | `subsystems/Build/src/module_build16.cpp` |
| Its segment is 32-bit (GDI's flat-thunk segments 36 and 38) | thunk-compiler assembly is correct as assembly | `subsystems/Symbols/src/flat_thunk.cpp` |
| No room: the segment is fixed-size or self-loading and the C is bigger than the original's code | the segment must keep the original's size | `decide_resident` in `module_build16.cpp` |
| The gate says its C differs from the original's | see [Checks that lied](#checks-that-lied) | `subsystems/Build/src/module_gate.cpp` |
| A whole-module run showed it wrong although the gate passed it | found by bisecting a boot | `config/build/kept_as_asm.txt` |

Two shapes turned out not to be what they looked like.

**A `push` popped back before the return is a save, not an argument.** WIN87EM's `WEP` was described as taking a register argument,
so the callee-pops count was wrong. `register_arguments` in `subsystems/Decompiler/src/describe_ne_facts.cpp` now ignores it.

**"Reads a variable nothing sets" is often not a live-in register.** In GDI and USER most cases were one of two things: the second
word (DX) of a callee's DX:AX result, or a path where the original left AX as it came in.

- Callers' reads of DX now make a callee's result four bytes (`results()` in `describe_ne_facts.cpp`; `CB_CALLER_RESULTS=0` turns it
  off).
- A result left unspecified is written as `return 0;` where no caller can read it (`unspecified_entry_result` in
  `module_build16.cpp`).
- The same decision for GDI's shared-body entries is `CB_DX_SHARED` and `CB_DX_UNSPECIFIED` (on by default; `=0` turns each off).

The DS rule above was a blanket at first. A caller of a callee that leaves DS changed is fine as C when it loads its own data
segment before the call. `leaves_ds` and `loads_own_ds_before` in `module_scan.cpp` say so, tested; `CB_NO_DS_OWN=1` turns the
excuse off. Two callers still broke the boot as C (see [window procedures](#moving-code)).

## Calling contracts and results

Each entry is a symptom, its real cause, and how it is handled now.

**Crash "Invalid DPMI return" at boot**

- Cause: OpenWatcom's default convention passes arguments in registers; an unnamed `typedef int code();` did so for every indirect
  call.
- Automatic: every emitted prototype names `__cdecl` or `__stdcall` (`subsystems/Decompiler/src/c_text_win16.cpp`).
- Still wanted: a lint that refuses C text with an unnamed convention.

**Caller's stack off after a call**

- Cause: the bytes a callee removes were guessed from the C.
- Automatic: `describe_ne_facts.cpp` reads `retf N`, hand-popped arguments, thunks (`forwards`) and the callers' consensus
  (`callers_say`).
- Also: `subsystems/Verify/src/gate16/contract16.cpp` compares the caller's cleanup with the original's.

**Results cut to 16 bits**

- Cause: a DX:AX result where DX comes from a segment register before AX.
- Automatic: `segment_in_dx` in `describe_ne_facts.cpp` locks result sizes from the instructions.

**Arguments shifted in far calls**

- Cause: callers decompiled before the callee was found.
- Automatic: callers are decompiled again when new functions appear.

**Wrong far reads**

- Cause: `*MK_FP(seg, p+2)` typed by a near cast.
- Automatic: typed by the pointer's element type (`far_addresses` in `subsystems/Language.L2/src/backends/c/`).

**Stack records (WNDCLASS, BITMAP, PAINTSTRUCT) split or half filled**

- Cause: a structure passed by address looked like separate locals; the decompiler core cut aliases off at level 0; `mov [bp-x], ss`
  stores were dropped.
- Automatic: `buffer_fields` and `stack_segment_stores` (`subsystems/Language.L2/src/backends/c/passes2.cpp`).
- Also: the alias fix in `subsystems/Decompiler/src/decompile/engine/core/cpp/varmap.cc`.

**Registers clobbered across calls**

- Cause: Watcom used FS and GS as scratch.
- Automatic: `-zfp -zgp` (`subsystems/Build/src/functions.cpp`).

**`__loadds` took effect too late**

- Cause: the DS load came after the frame setup.
- Automatic.

**"Call to Undefined Dynalink" in KRNL386**

- Cause: a self-loading module (its MZ part covers the whole file) got extra `CODE<n>X` segments.
- Automatic: none for self-loaders.
- Also: the linker options `STUBVERBATIM` and `SELECTORFIXUPS` (`subsystems/Build/src/build/x86link/link/formats.h`) keep the stub and chain the
  selector fix-ups.

**Calls of Windows functions with arguments in the wrong order**

- Cause: Windows functions are Pascal (first argument pushed first); the decompiler lists words as they lie on the stack.
- Automatic where every call of the module fits the SDK prototype: `subsystems/Decompiler/src/calls16.cpp`.

## Moving code

A function rebuilt from C goes after its segment's assembly frame. Its old place becomes `int 3` filler, and anything that still
reaches the old place runs the filler into the next function. These were the last USER failures, and none was the C.

> [!IMPORTANT]
> When a function moves, every reference to its old offset must be symbolic.

**Raw near calls into a moved function**

- Cause: `E8`/`E9` bytes in code kept raw (reached only through a table).
- Automatic: `raw_calls_into_holes` in `subsystems/Build/src/asm16.cpp`.

**One window procedure in C kills Windows (`pop ds` takes garbage inside `CreateWindowEx`)**

- Cause: the procedure was registered as a far pointer built in code: `mov [bp-18h], 1587h` plus a selector fix-up. Only the
  selector moved.
- Automatic: `far_pointer_offsets` writes the number as `offset SYMBOL`.

**Setup quits cleanly after three functions are C**

- Cause: a raw `call far 12:085E` (offset a number, selector a fix-up) ran filler into the next function.
- Automatic: `raw_far_pointers` (offset before the selector, or `push seg / push off`).

**A helper renumbers segments**

- Cause: the runtime's long division was linked before the original's second data segment (44 became 46).
- Automatic: link order keeps the original's segment numbers, additions last (`module_build16.cpp`).

**Far calls land in `int 3` filler**

- Cause: a second entry point merged into the function before it; once that is C, the entry is gone.
- Automatic: `raw_far_entries` makes the entry a label or keeps the container as assembly.

**Pairs that fail only together**

- Cause: far C that did not fit its slot was put in a new segment; a segment the original lacks renumbers every selector loaded
  after it.
- Automatic: a function stays in its own segment and a new one starts only past 64 KB.
- Left: the C runtime's helpers still make one extra segment at the end.

**BEAR306 and `sub_25_0429` (USER window procedures) break the boot as C, though the gate passes them**

- Cause: seven functions in C build a WNDCLASS on the stack and store `lpfnWndProc` as two plain words. The offset kept the
  original's number; the selector was symbolic.
- Automatic since 2026-11-18: `name_function_offsets_beside_selectors` and `name_function_pointer_stores` in
  `subsystems/Build/src/module_check.cpp` (`CB_FN_PTR_STORES=0` turns it off).

**(Latent) a moved function's offset stored in a data segment with no fix-up beside it**

- Cause: a near pointer table.
- Manual: scan data segments for words equal to moved offsets that code references and report them.

Still wanted: after linking, look for any word in the image equal to a moved function's old offset that sits beside a selector
fix-up or is used as a call target, and fail the build if one is left.

## Fitting the original's layout

KERNEL, GDI and USER's segment 1 must keep the original's size. This is the largest class of kept functions (104 of the 306 kept in
the 15 boot modules on 2026-11-23). What helped:

- **OpenWatcom writes a Windows prologue** (14 bytes) for a far function; the original had none. A function that finds no room and
  whose original has no Windows far prologue is compiled again with `-zW` (`refit_without_prologue`, `windows_far_prologue` in
  `module_build16.cpp`).
- **A stub that takes parameters still got a frame.** The compiler built a BP frame for any routine with stack parameters, whatever
  the flags (measured with every `-o` switch and calling convention). The compiler is ours, so it was fixed there.
- **The fix:** `NeedBPProlog` in `subsystems/Build/src/build/x86cc/codegen/x86/shared/x86proc.cpp` now asks for BP only when an instruction names a
  stack parameter, so the 6-byte stub `mov ax,1 / retf 2` fits its 6-byte place.
- **A pad byte that was not needed.** Objects compiled `-os` have byte-aligned code, but the packer put one pad byte before an
  object at an odd offset. `pack_holes` (`subsystems/Build/src/module_pack.cpp`) takes `word_aligned`, and the 16-bit build passes false.
- **A budget, not a rule:** USER's segment 1 grown by about 1.5 KB still ran Setup, a larger growth did not. Whether to allow growth
  is open (the install gate, not `all15`, would have to decide).

## Checks that lied

Each entry is a symptom, its real cause, and how it is handled now.

**Hours of hunt results void**

- Cause: the VM verdict "screen is 640x480 graphical" counted Windows' error boxes as passes.
- Automatic: the verdict passes only on the License page's grey pixels, with early exit on DOS or an error box
  (`subsystems/Verify/src/gate16/setup16.cpp`).
- Still manual: it reads pixels, not Setup's state.

**"Gated 0" while the gate crashed**

- Cause: worker processes crashed; "not run" was cached as "same".
- Automatic: worker errors are captured and shown; "not run" is never cached.

**Stale gate verdicts**

- Cause: the cache key held the function's C but not the descriptions of the callees the checker fakes calls with.
- Automatic: keys include the callee descriptions and the gate's modes (`subsystems/Build/src/module_gate.cpp`).
- Rule: audit every cache's inputs whenever its producer changes.

**The regression passed a build that faults**

- Cause: the harness pressed Enter during Setup's DOS phase, which hid the fault; its "Welcome" check took a white error box for
  the Welcome dialog.
- Automatic: no keys before Welcome, and an error box before Welcome is `FAIL(error box before Welcome)` (`setup16.cpp`).

**"USER alone passes" while USER is broken**

- Cause: the original KERNEL's fault handler skips a faulting instruction, so USER's fault was silently recovered; with our KERNEL
  too it was not.
- Detected only by a verdict by the CPU: any ring 3 #GP, #DE or #UD outside KERNEL's own handlers in a QEMU `-d int` trace. Not
  built in as a command yet.

**A "fix" blamed for a regression it did not cause**

- Cause: compared against the wrong baseline.
- Manual: run old, new and control in the same harness.

**The gate passes functions that break Windows**

- Cause: the gate runs one function with its callees faked; it cannot see far pointers, init-time state or callee side effects.
- Detected only in the VM. Wanted: a gate that dumps the running VM and replays functions in it.

### What the gate cannot see

Three ideas were tried to make it see more, and none explained the two window-procedure failures (the cause was the stored offset
above):

- **A model of Windows calls that fill a structure** (13 calls: `BeginPaint`, `GetClientRect`, `GetMessage` and others), in
  `config/knowledge/models/win16.json` (`fill`), on with `CB_FILL=1`. It moved no verdict.
- **A sequence-aware gate** that runs a script of messages through the same function and data segment (`CB_SEQ=1`,
  `judge_sequences` in `subsystems/Verify/src/gate16/isolated16.cpp`). It passed both functions, so state kept in the data segment between
  messages was not the cause.
- **Its `chain` mode** blames a caller for its callees' C and is a lead, not a gate. Neither the fill model nor the sequence gate is on by default.
- **Reading a window procedure's C against the original by hand** found nothing, because the C was right.

Before relaxing the gate for a class of false alarms (it blocks `DISABLE` and `POWEREVENTPROC` of the mouse drivers by answering a
call through a data-segment pointer with `INQUIRE`), prove it keeps its teeth with `codebreaker teeth <module>`.

## Finding a bug that only the VM shows

Static reading did not find the moved-offset bugs: the functions blamed were correct. What did:

1. **`qemu -d int`** on the failing run. Look for CPU exceptions at ring 3: `v=0d` (general protection: the faulting CS:IP and
   selector), `v=00` (divide), and **runs of `v=03`**, which is the filler of a moved function being executed.
2. **Name the code.** The CS base and limit in the log give the module segment (by length, then by its bytes in a memory dump).
   USER's selectors in the Setup VM are `81Fh + 8 * segment`.
3. **Break in the live VM** through QEMU's gdb stub. Find the segment in the LDT by its bytes (mask the fix-up sites), set
   breakpoints, log each call's arguments and AX/DX, and diff ours against the original. Attach **from power-on**: USER loads its
   bitmaps and icons at start, before anything shows.
4. **Catch the fault**: a breakpoint on the faulting instruction with a condition (BX = 0 at a `div bx`), then walk the BP frames
   (far frames keep the return CS at `[bp+4]`) to the caller.
5. **Bisect by message** for a window procedure: keep the original assembly under another name and let the C answer only a chosen
   set of messages. About five boots find the case among 28.

Pitfalls:

- QEMU's monitor takes one client at a time (connect per command, read to the `(qemu)` prompt).
- An LDT copy read early is stale for selectors made later.
- An error box can look like "Setup's graphical screen".
- The VM runs without paging (CR0 = 11h), so linear equals physical.
- Bisecting with subsets of forced-assembly functions (`CB_ASM_ONLY`) is not reliable, because forcing a subset moves other
  functions.

> [!WARNING]
> A probe that writes to an I/O port does not work: the guest cannot execute `out` at ring 3, so the probe itself stops Setup. Log
> through memory instead (a ring buffer in a block the probe allocates, saved with the monitor's `pmemsave`), or use the gdb stub.

These are scratch scripts that never became commands. They belong in `subsystems/Verify` as `watch`, `catch` and `trace`, beside the
snapshot gate. They do not exist yet.

## Bugs the boot gate cannot see

Reaching Setup's License page never calls most of a module's code, and `build --check-source` compares the source form with the
build, not with the original. Four bugs of the readable-source work were found only by reading the output against the original:

- **A field read as a byte.** The C back end read `*MK_FP(seg, &x->f)` as bytes where the original reads a word, so LZSeek past 255
  bytes was wrong (`far_target` in `subsystems/Language.L2/src/backends/c/passes.cpp`).
- **A store through a near cast.** In the medium model a near cast stores through DS, not the far pointer's segment. A cast of a
  four-byte number, of far pointer arithmetic or of a field's address is now written `__far` (`far_concat_casts` in
  `passes2.cpp`).
- **Two words paired as one far pointer when they were not** (`subsystems/Decompiler/src/farptr16.cpp`). Three USER functions' C differed from
  the original because of it. Words are now paired only at a far pointer of the SDK prototype.
- **`MK_FP(0, n)` is folded by Watcom to the near pointer `n`**, which it makes far with DS. `MAKEINTRESOURCE` arguments came out
  as `DS:n`. The gate caught four USER functions this way; such calls keep their form (`subsystems/Decompiler/src/calls16.cpp`,
  `subsystems/Decompiler/src/globals16.cpp`).

The same lesson in general: when a pass changes how code is *written* without changing a byte, prove the image is unchanged. When it
changes code, run the gate and `regress all15`, and read the diff against the original for functions the boot never reaches.

## How to work

Each entry is a problem and the rule it led to.

**A boot test leaked 650 MB per run; about 230 runs filled the drive**

- Every harness deletes its per-run images when it ends.
- `regress` refuses to start under 30 GB free (`shells/CodeBreaker.App/src/app/regress.cpp`); `tools\Scripts\src\disk_guard.cmd` guards the build scripts.

**A change to shared machinery broke modules that had passed**

- After any change to describe, origin, the C text, the decompiler, the build or a cache, rebuild and run **all** MINI.CAB modules
  through `regress all15`, and say what was not re-verified.

**Cold rebuilds of USER cost minutes per step**

- Every expensive step is cached on its real inputs (`kernel/Core.Base/include/base/cache.hpp`).

**Hunts ran stale code while sources were edited**

- Stop a hunt before a shared change.

**Six VMs at once strained the PC**

- `regress` runs at most 3 machines (`--vms`, default 1) and stops only the machines it started.

**Two sessions collided on one build folder**

- Run one `regress` at a time; use a private copy of the exe.
- The decompile slots (four lock files, `kernel/Core.Base/src/budget.cpp`) are shared by the whole machine, so an install can wait behind
  other decompiles. Retry; do not kill it.

**A regex named `_LOCAL` in two places; the 16-bit one shadowed the 32-bit one**

- Use unique names. The 32-bit lane was not re-verified after that fix.

**A fix for one function's reason must not widen a class silently**

- Prove each rule with `regress all15 --runs 2`, then `regress install --runs 1`.
- A rule that moves a verdict for a third function sends that function back to assembly.

## Status

- The classes above are handled in the build, except the entries marked manual or "still wanted".
- The 2026-11-23 build records still keep 306 compiled functions of the 15 boot modules as instructions
  ([the Windows 95 page](README.md#why-306-functions-are-still-instructions)).
- Setup's seven programs are built as all assembly because every C version crashes. SETUPX alone has 14 functions bisected to
  assembly (`config/build/kept_as_asm.txt`) with the cause unknown.

The full record, as of 3.0.0: [WIN16_LESSONS.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN16_LESSONS.md),
[WIN95_COMPLETION.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/WIN95_COMPLETION.md).
