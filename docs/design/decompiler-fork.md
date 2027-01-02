[Documentation](../README.md) / Design

# The Ghidra fork

The provenance and licence record of the decompiler core in `kernel/Core.Decompiler/src/decompile/engine`: its upstream base, every
change made to it, how its SLEIGH descriptions were checked, and how to rebase. How the decompiler works is in
[Decompiler](decompiler.md).

## At a glance

| Question | Answer |
|---|---|
| Where is it from? | Ghidra's decompiler core, Apache License 2.0, vendored as source |
| What base? | Core: master `f0774b72f2` (2026-09-01), 12.2-DEV. Language files: release 12.1.3 |
| What did we change? | 28 changes to the core (C1 to C28) and 18 to the language files (L1 to L18) |
| How are they marked? | A `CodeBreaker:` comment at the place in the source, plus an entry on this page |
| Can IDs change? | No. Change IDs (`C1`, `L5`) are cited from the code and stay stable |

**Jump to:** [Upstream and licence](#upstream-and-licence) · [Core changes](#changes-to-the-core) ·
[Language file changes](#changes-to-the-language-files) · [SLEIGH checks](#checking-the-sleigh-descriptions) · [Rebasing](#rebasing-onto-a-newer-upstream)

## Upstream and licence

The native decompiler is Ghidra's decompiler core, vendored as source and driven by our `kernel/Core.Decompiler/src/decompile/engine/session.cc`.
Upstream is https://github.com/NationalSecurityAgency/ghidra, under the Apache License 2.0.

- `core/LICENSE` and `core/NOTICE` are upstream's, unchanged.
- The language files carry `languages/src/GHIDRA_LICENSE` and `GHIDRA_NOTICE`.
- Every change keeps that licence and has a `CodeBreaker:` comment at its place in the source.

| Part | Upstream path | Base | State now |
|---|---|---|---|
| `core/cpp` | `Ghidra/Features/Decompiler/src/decompile/cpp` | **master `f0774b72f2` (2026-09-01), version 12.2-DEV**, cpp tree `c35e0406` | 175 files (the Ghidra-GUI protocol, the console and its command language, BFD, XML and raw-binary architectures, Java printing, the rule compiler and the call-graph and parameter-ID analyses: never built or never linked, removed 2026-12-08; plus our `oplist.hh`) |
| zlib | `.../decompile/zlib` | Same commit, unchanged since 12.1 | Not vendored here: the engine links our `thirdparty/Bundled/zlib` |
| `languages/` | `Ghidra/Processors/{x86,PowerPC}/data/languages`, later more processors | **Release `Ghidra_12.1.3_build`** | 38 compiled `.sla` files (2026-12-24); the match counts below are of 2026-10-17 and were not redone |

### How the base was found

The search (2026-10-17, with a script that no longer exists) scored every upstream release tag and every commit touching the cpp
directory since 12.0 by how many files were byte-identical to ours, line endings ignored.

- **No release tag is close:** the best, 12.1.2 to 12.1.4, matched 139 of 236 files.
- **The best commit** is `f17a0b5719` "GP-7167 highPtrPossible in ActionConstantPtr" (2026-08-25), which reached master as merge
  `f0774b72f2` on 2026-09-01. It matched 224 of 236 at the time, and each file left differed only by a change marked "CodeBreaker".
- **The copy date:** the next cpp change on master is `e46ab18c5d` (merge of `Ghidra_12.2`, 2026-09-08), so the copy was taken
  between 2026-09-01 and 09-08.
- **Not vendored:** upstream's `Makefile`, `Doxyfile` and `.gitignore` (we build with our CMake).
- **Version:** the decompiler reports itself as version 6.2 (`architecture.cc`), upstream's numbering, unchanged.

> [!IMPORTANT]
> **Mixed base.** The core is 12.2-DEV; the language files are from the 12.1.3 release, and their `.sla` files were compiled by its
> SLEIGH compiler. That works because the `.sla` format (`slaformat.cc/.hh`) did not change between the two. A rebase must check it
> again and should recompile the `.sla` files with our compiler.

On 2026-12-24, 53 files in `core/cpp` have a `CodeBreaker` comment. C1, C23 and C24 also change files whose comment does not say so
(`action.cc`, `context.cc`, `semantics.cc`, `slgh_compile.cc/.hh`). Each C entry below names its files; **unnumbered changes** found
in the source are listed after the C entries.

## Changes to the core

All files are in `kernel/Core.Decompiler/src/decompile/engine/core/cpp`. Symbol names were checked against the source on 2026-12-24. Entries marked
"upstream bug" fix something wrong in Ghidra itself; those marked "candidate for upstream" could be sent back.

| ID | What changed |
|---|---|
| C1 | Analysis governor hook: the core can stop a runaway function |
| C2 | Removing an edge removes that input from every MULTIEQUAL (upstream bug fix) |
| C3 | A jump to another known function's start becomes a call and a return |
| C4 | "Arguments by position" for software interrupts |
| C5 | Registers handed back by an `__int16*` call are named `int_<register>` |
| C6 | A segmented address prints as `MK_FP(seg, off)` unless its segment is the entered DS/SS (upstream bug) |
| C7 | A pointer to a local reaches through unmapped stretches of the frame (candidate for upstream) |
| C8 | `Override::clear()` made public |
| C9 | A jump table's index scale is only the INT_MULT directly before the ADD (upstream bug) |
| C10 | SLEIGH numbers read with `std::stoull` (upstream bug on Windows) |
| C11 | The governor's state and the translator cache are `thread_local` |
| C12 | A structure completed from fields with known offsets and size |
| C13 | Return blocks of up to 8 plain ops are copied onto the paths that jump to them |
| C14 | Block cloning copies CALL/CALLIND ops and INDIRECTs |
| C15 | A block that flows only into a shared return gets its own copy of it |
| C16 | A block with one way out can be split |
| C17 | A goto into a small tail region gets its own copy of the region |
| C18 | A loop's exit that a goto from inside also reaches becomes the loop's exit, the goto a break |
| C19 | Two printer hooks so the L2 tree gets PrintC's casts, fields, indexing and conditions |
| C20 | `ss:` accesses through an offset other than the stack pointer or BP print whole |
| C21 | A jump table that flow never linked to a BRANCHIND is dropped (upstream bug) |
| C22 | `ZEXT(PTRSUB(sp,#c1)) + #c2` folds; the alias checker follows the stack pointer through ZEXT and SUBPIECE |
| C23 | A bad instruction instead of an access violation when an operand has no address space (upstream bug) |
| C24 | The SLEIGH compiler rejects a subtable used as a value that exports nothing (candidate for upstream) |
| C25 | Up to 48 operands per constructor (20 upstream) |
| C26 | A compiled description is read a little faster |
| C27 | A description's p-code and decision branches are decoded when they are first reached |
| C28 | Lists of PcodeOps without a separate end node; the Varnode sets carry what they are sorted by |

### C1 to C12: safety, 16-bit code and threads

**C1: Analysis governor hook**

- **Files:** `action.hh`, `action.cc`, `funcdata_op.cc`.
- **What:** `cb_action` and `cb_rule` record where the analysis is. `cb_check()` (every 1024 steps: each action, each rule application,
  each new PcodeOp) calls `cb_over_budget` and throws a `LowlevelError` if it says stop.
- **Why:** no function may take the machine down; a runaway stops cleanly and the next one goes on (see
  [Decompiler](decompiler.md), "Bounded analysis").

**C2: MULTIEQUAL inputs on edge removal**

- **Files:** `funcdata_block.cc` (`branchRemoveInternal`).
- **What:** removing an edge removes that input from every MULTIEQUAL of the destination block, not only those at its head.
- **Why:** *upstream bug fix.* A MULTIEQUAL behind another op kept an input for the removed edge, and removing the source block then
  looped forever (LZEXPAND's runtime exit, 11:01C5). Candidate to send upstream.

**C3: Jump to a known function is a call**

- **Files:** `flow.cc` (`processInstruction`).
- **What:** a jump to the start of another known function becomes a call followed by a return.
- **Why:** tail calls and import thunks. Ghidra's application supplies this as a per-instruction override; we have the whole function
  table before analysis, so it is decided on the spot.

**C4: Arguments by position**

- **Files:** `fspec.hh`, `fspec.cc` (`ParamListStandard::keepHoles`, `ProtoModel::keepArgumentHoles/argumentsByPosition`,
  `FuncCallSpecs::modelArgumentsByPosition`).
- **What:** every register before the last one set is an argument. A constant put in one is an argument however early folded; a
  register set before the call is one even if used elsewhere; unused slots are not cleared.
- **Why:** software interrupts take arguments in fixed registers (`mov dx,3E8h; xor cx,cx; int` must keep CX). Used by the `__int16`
  prototypes of L2 (see the language-file change L2 below).

**C5: Names for registers a call hands back**

- **Files:** `database.cc` (`Scope::buildDefaultName`).
- **What and why:** a register handed back by a call under an `__int16*` model is named `int_<register>`, not `extraout_...`
  (readable `int_CF`, `int_BX`).

**C6: Segmented addresses**

- **Files:** `printc.hh`, `printc.cc` (`opSegmentOp`, `checkArrayDeref`, new `enteredSegment`).
- **What:** a segmented address whose segment is not a constant and not the DS/SS the function was entered with prints as
  `MK_FP(seg, off)`. Entry DS and SS stay plain near pointers.
- **Why:** *upstream bug* for 16-bit code. SEGMENTOP printed only the offset, so `es:[6c]` and `ds:[6c]` were the same thing.

**C7: Aliases at block level 0**

- **Files:** `varmap.cc` (`ScopeLocal::markUnaliased`).
- **What:** at alias block level 0 a pointer to a local reaches through unmapped stretches of the frame.
- **Why:** upstream stops aliases at unmapped ranges even at level 0, against the level's meaning. USER's CreateWindow builds a
  CBT_CREATEWND on the stack and passes its address, and the stores past the first local were cut as dead. Candidate for upstream.

**C8: Override::clear()**

- **Files:** `override.hh`.
- **What and why:** `Override::clear()` is public, so `session.cc` frees a function's call overrides once it is written.

**C9: Jump table index scale**

- **Files:** `jumptable.cc` (`JumpBasicOverride::findLikelyNorm`).
- **What:** the index's scale is only the INT_MULT directly before the ADD, by a constant 2, 4 or 8, not any MULT further back.
- **Why:** *upstream bug* for supplied jump tables. USER 1:03A5 indexes by `((x - (x & 0xf)) + 0x1000) >> 3`, whose subtraction is an
  ADD of a MULT by -1. It was taken for the scale, the switch printed on its targets' addresses, and USER `sub_1_032E` ran away.
  Candidate for upstream.

**C10: 64-bit constants in SLEIGH**

- **Files:** `slghscan.l`, `slghscan.cc` (`scan_number`).
- **What:** numbers are read with `std::stoull`, not `std::stoul`.
- **Why:** *upstream bug* on Windows, where `unsigned long` is 32 bits: the C++ SLEIGH compiler refused every 64-bit constant and
  could not compile x86. Candidate for upstream.

**C11: Thread-local state**

- **Files:** `action.hh`, `action.cc`, `sleigh_arch.hh`, `sleigh_arch.cc`.
- **What:** C1's `cb_action`, `cb_rule`, `cb_steps` and `SleighArchitecture::translators` (the cache of loaded `.sla` translators)
  are `thread_local`.
- **Why:** parallel analysis in one process. Each thread builds its own Architecture, and a Sleigh translator is not safe to share.
  Setting up (which runs the p-code snippet compiler, whose parser state is global) is done one thread at a time by `session.cc`.

**C12: Packed structures from known fields**

- **Files:** `type.hh`, `type.cc` (`TypeFactory::assignFixedFields`).
- **What and why:** completes a structure from fields whose offsets and size are known (packed; checked: none outside, none
  overlapping). The public `assignRawFields` lays fields out by alignment instead.

### C13 to C18: fewer gotos

Each splits or copies a small piece of the flow graph so that structuring needs no goto. The running goto counts are the
corpus's, from [Decompiler](decompiler.md), "Structuring and gotos".

**C13: Return blocks copied onto goto paths**

- **Files:** `blockaction.hh`, `blockaction.cc` (`ActionReturnSplit::isSplittable`).
- **What:** a return block that paths reach by `goto` is copied onto each path when it holds up to 8 plain ops (no calls, branches or
  INDIRECTs), not only copies.
- **Result:** gotos 6,923 to 6,449.

**C14: Cloning calls and INDIRECTs**

- **Files:** `funcdata_block.cc` (`CloneBlockOps::patchInputs`), `funcdata.hh` (friend), `blockaction.*` (`ActionReturnSplit`).
- **What:** block cloning copies CALL/CALLIND ops (each a clone of its call specification) and INDIRECTs; upstream threw "Can't clone
  CALLs/INDIRECTs". Return tails with up to 2 calls are split; a longer tail at most 4 times per RETURN per function.
- **Limit:** never a tail that loads or stores through an address derived from the stack pointer. Copying a settled stack variable
  loses the frame's locals: KERNEL32 SetMailslotInfo printed `register0x00000010 + -4`.
- **Result:** gotos 6,449 to 5,701.

**C15: Own copy of a shared return**

- **Files:** `blockaction.*` (`ActionReturnSplit::joinReturn`, `tally`).
- **What:** a block reached by goto that flows only into a shared return gets its own copy of it (`nodeSplit`, `spliceBlockBasic`),
  splitting onto the goto paths on the next pass; at most 4 per block per function.
- **Result:** gotos 5,701 to 5,417.

**C16: Splitting a block with one way out**

- **Files:** `funcdata.hh`, `funcdata_block.cc` (`Funcdata::canSplitThrough`, `nodeSplitThrough`, `CloneBlockOps::patchSuccessor`),
  `blockaction.*` (`splitJoin`, `jumpedOver`).
- **What:** a block with one way out can be split (upstream: only blocks with none) when everything it computes is used inside it or
  by a MULTIEQUAL of its successor on its own edge. For the jump-over shape `if (a) { ...; goto L; } x = 0; L:`.
- **Result:** gotos 5,417 to 5,361. Split more widely it added gotos in COMMAND.COM.

**C17: Copying a small tail region**

- **Files:** `funcdata.hh`, `funcdata_block.cc` (`regionToSplit`, `nodeSplitRegion`, `CloneBlockOps::cloneOps`, `patchRegion`,
  `patchOrdinary`; `buildOpClone` takes a CBRANCH with its sense flags), `blockaction.*` (`splitRegion`).
- **What:** a goto into a small tail region (up to 4 blocks, 12 plain ops, 4 calls; one entry; acyclic; every way out a RETURN) gets
  its own copy, one goto per pass, at most 4 per entry per function.
- **Result:** gotos 5,384 to 5,046 (KERNEL32 1,079 to 862).

**C18: A loop exit that a goto also reaches**

- **Files:** `blockaction.*` (`LoopBody::findExit`, `exitPastStep`).
- **What:** a loop's normal exit is one block X, and another exit (a goto from inside) also goes to L. Then L is the loop's exit, X
  joins the body, and the goto is a break.
- **Limit:** a region of up to 8 blocks was tried and traded gotos elsewhere.
- **Result:** gotos 5,046 to 5,034.

### C19 to C24: printing, jump tables and descriptions

**C19: Printer hooks for L2**

- **Files:** `printlanguage.hh`, `printlanguage.cc` (`PrintLanguage::placeOp`, `placeAtom`).
- **What:** two virtual hooks, empty by default, called where `pushOp` and `pushAtom` place an operator or a leaf. PrintC's own output
  is unchanged.
- **Why:** `session.cc`'s PrintL2 is PrintC with its output discarded and rebuilds each expression as a tree from these calls, so
  L2 has PrintC's casts, fields, indexing and negated conditions ([L2](l2.md)).

**C20: Near pointers and the stack segment**

- **Files:** `printc.hh`, `printc.cc` (`nearSegment`, `enteredSegment`, new `frameAddress`).
- **What:** C6's "segments C's near pointers already mean" no longer includes the entry stack segment, except for an address made
  from the stack pointer or from BP as entered. An `ss:` access through any other offset prints whole, `MK_FP(unaff_SS, offset)`.
- **Why:** C's near pointer is read through DS. USER's `sub_1_2293` read a RECT its caller built in its own frame from the data
  segment at that offset.

**C21: Unlinked jump tables**

- **Files:** `funcdata_block.cc` (`Funcdata::switchOverJumpTables`).
- **What:** a jump table installed before flow that flow never linked to a BRANCHIND is dropped, with the warning "Supplied jumptable
  not reached by flow: dropped".
- **Why:** *upstream bug.* `JumpTable::switchOver` read the op without checking and the process died; USER's
  MSGTHKCONNECTIONDATALS and `sub_28_444E` were lost with L2 on. Candidate for upstream.

**C22: Stack addresses widened on Xenon**

- **Files:** `ruleaction.*` (new `RuleZextSpacebaseAdd`), `coreaction.cc` (registered after RuleSubZext), `varmap.cc`
  (`AliasChecker::gatherAdditiveBase`, `gatherOffset`, `gatherInternal`).
- **What:** `ZEXT(PTRSUB(sp,#c1)) + #c2` becomes `ZEXT(PTRSUB(sp,#c1+c2))`, and the alias checker follows the stack pointer through
  INT_ZEXT and a low-part SUBPIECE. `CB_DUMP_PCODE=1` came with it.
- **Why:** on Xenon (`ppc_64_32_homed`: r1 is 8 bytes, addresses 4) a local's address kept 8 bytes wide was untied from the local, so
  the stores that set it up were dropped as dead (sprintf's string-FILE vanished).
- **Result:** xboxkrnl 17559: untied `ZEXT48(&xStack` 108 to 31; 116 of 4,357 functions change.

**C23: Operands with no address space**

- **Files:** `context.cc` (`ConstructState` constructors), `sleigh.cc` (`Sleigh::resolveHandles`), `semantics.cc`
  (`ConstTpl::fixSpace`).
- **What:** a constructor that exports nothing clears the handle it leaves in the (reused) parse state. A p-code operand whose
  handle has no address space throws `BadDataError("Instruction operand has no value")`.
- **Why:** *upstream bug.* A description that named an exportless table as a value made the translator dereference a stale or null
  space, an access violation on about 1 word in 200,000 for AArch64 and microMIPS. Now a bad instruction.

**C24: Compiler check for exportless subtables**

- **Files:** `slgh_compile.cc`, `slgh_compile.hh` (`ConsistencyChecker::checkOperandExports`).
- **What:** the compiler rejects p-code that uses a subtable none of whose constructors exports a value: "Operand 'x' is used as a
  value but its table 'x' exports nothing".
- **Why:** upstream accepted it silently, which is how the descriptions of L11 shipped with it. Candidate for upstream.

**C25: More operands per constructor**

- **Files:** `context.hh` (`ParserContext::MAX_OPERAND`, 20 upstream, now 48).
- **What:** a constructor may have up to 48 operands.
- **Why:** PowerPC's AltiVec adds (`vaddubm`, `vadduhm`, `vsubuhm` ...) are described lane by lane, which takes 24-27 operands. Over 20,
  the parser threw "SLEIGH parser out of state space", so every PowerPC description except the `xenonexact` one read none of them,
  in the disassembler and in the decompiler alike (found 2026-12-17, comparing the PowerPC disassembler with Capstone).

**C26: A compiled description is read a little faster**

- **Files:** `marshal.cc`, `marshal.hh` (`PackedDecode::attributeAt`, `skipAttributesInChunk`), `slghpattern.cc` (`PatternBlock::decode`).
- **What:** an attribute asked for by its id is looked for first after the last one read, where it mostly is; attributes are skipped on
  plain pointers; a pattern's words are allocated once.
- **Why:** each start of the decompiler reads the description. About 5 to 10% less time (2026-12-22).

**C27: A description's parts are decoded when they are first reached**

- **Files:** `marshal.hh`, `marshal.cc` (`Decoder::setAside`, `moveTo`), `slaformat.cc` (`FormatDecode::ingestFile`), `sleigh.cc`
  (`Sleigh::initialize`), `sleighbase.hh` (`description`), `slghsymbol.hh`, `slghsymbol.cc` (`Constructor::decodeLate`,
  `DecisionNode::decodeLate`).
- **What:** the unpacked `.sla` is kept as one array, shared by every translator of that file in the process. A constructor's p-code sections and
  a decision node's content are passed over, and decoded the first time something asks for them. A decoder that cannot come back (a stream, XML)
  decodes everything at once, as upstream.
- **Why:** every thread has a translator of its own, and one function uses a small part of it: loading took longer than decompiling
  a function (2026-12-22; numbers in [speed.md](../development/speed.md)). A damaged file is now found when its part is reached, not when it is loaded.

**C28: Lists and sorted sets with fewer trips to memory**

- **Files:** `oplist.hh` (ours; `error.hh` and `marshal.hh` include it for `list`), `varnode.hh`, `varnode.cc` (`VarnodeEntry`,
  `VarnodeLocEntry`, `VarnodeDefEntry`, `Varnode::hasHigh`).
- **What:** `list<PcodeOp *>` is a list of our own that works as `std::list` does, but keeps its end in itself; any other `list<T>` is
  still `std::list`. An entry of the two sets of Varnodes holds, beside the pointer, two numbers made from what the set is sorted by;
  the Varnodes are compared only when both numbers are equal. `hasHigh` says whether `getHigh` would throw, so our code need not catch it.
- **Why:** Microsoft's `std::list` allocates a node for its end, one for every Varnode made, and each comparison in the sets went to a Varnode and
  often on to the PcodeOp that defines it. 8 to 12% fewer processor cycles (2026-12-22; [speed.md](../development/speed.md)), with the same output.
  The numbers must sort as the comparators do: checked on 69 million comparisons of four DLLs' functions, none different. If upstream changes
  `VarnodeCompareLocDef` or `VarnodeCompareDefLoc`, change the entries' constructors with it.

### Unnumbered changes

Marked `CodeBreaker` in the source, without a C number.

- **Files:** `globalcontext.hh` (`defaultValues`, `ContextInternal::clearChangePoints`, a `forget()` for the database's cached blob)
  and `sleigh.hh/.cc` (`forgetParses`, `forgetContextRange`, `DisassemblyCache::forget`).
- **What and why:** they let our instruction reader and assembler (`sleigh_reader.cc`, `sleigh_assembler.cc`) read new bytes at
  addresses already read and put context back to its defaults. `forgetParses` marks the kept parses unparsed instead of making a new
  cache (2026-12-17): the reader forgets for every buffer it is handed, which is every instruction for a caller that reads one at a
  time, and the new cache's allocations took more than half of each read. The reader's `keep_context_changes(false)` uses upstream's
  `allowContextSet(false)`: what an instruction sets for the ones after it (ARM's BLX switching its target to Thumb) is not kept, so a
  disassembler reading one instruction at a time (the Capstone API) reads each in the context it started in.
- **Files:** `fspec.cc` (`FuncCallSpecs::lateRestriction`), `ia.sinc` (the operations `pow`, `fmod`, `acos` ...), `x86win.cspec` (the call fix-ups `CIpow` and its like).
- **What and why:** a call through an import's slot is known late; where its result is in two registers (EDX:EAX) the analysis starts again, because neither
  half was among the outputs there were by then. And what Visual C++ works out with its numbers on the x87 stack (`_CIpow`) is that operation, not a call of nothing (2027-01-02).

## Changes to the language files

Folders are under `kernel/Core.Decompiler/src/decompile/engine/languages`; `.sla` files are built from `languages/src`. Some languages
added or fixed were committed without IDs: the `*exact` variants for the 6502, Z80, TLCS-900, V810 and Xenon, the
6809 fixes, and more. `git log -- kernel/Core.Decompiler/src/decompile/engine/languages` is their record.

| ID | What changed |
|---|---|
| L1 | x86-16 default prototype returns DX:AX as a 3-4 byte result |
| L2 | New `__int16` and `__int16keepds` prototypes for software interrupts |
| L3 | `ppc_64_32_homed` convention: no stack arguments, for Microsoft's PowerPC compilers |
| L4 | Compiled `.sla` files that are not in the upstream source tree |
| L5 | x86 description fixes found against Unicorn (`pushf`, `AAD`/`AAM`, `IRET`, `SHR`/`SHRD`) |
| L6 | PowerPC fixes (`mtxer`/`mfxer`, `stwcx.`/`stdcx.`, `fctid`/`fctiw`) |
| L7 | The Xbox 360 language: AltiVec plus VMX128 (`PowerPC:BE:64:Xenon`) |
| L8 | The NES lane's 6502, fixed against the chip's documentation |
| L9 | A direct far `CALLF` no longer writes CS |
| L10 | `lwarx`/`ldarx` take the reservation |
| L11 | AArch64, microMIPS and ARMv8-M operands that exported nothing now export their value |
| L12 | The Xenon as the console runs a title, for the recompiler (`XENON_EXACT`) |
| L13 | 15 x86 decoding fixes found against Capstone: prefixes, `MOV Sreg`, prefetch, invalid forms, 64-bit mode checks, broadcast, BND/NOTRACK |
| L14 | x86 decoding fixes found against Zydis: operands, vector lengths, prefixes, reserved fields, the 15-byte limit |
| L15 | The x86 instruction sets that were missing: XOP, FMA4, TBM, LWP, AMX, AVX-VNNI-INT8/16, Key Locker and others |
| L16 | APX, AVX10.2 and the newest AMX; EVEX fields, displacement scales and LOCK read as the processor does |
| L17 | `VERR` and `VERW` name the selector they test (`src/x86/map1.sinc`): without it the C tested nothing, in every Windows 95 pointer check |
| L18 | The Xbox 360's `dcbzl` (`dcbz128`) is `dataCacheLineClearToZero`, which clears 128 bytes, not `dcbz`'s 32 (`src/ppc/ppc_embedded.sinc`); `vmaddfp128` and `vnmsubfp128` add and subtract the old `vD` instead of multiplying by it (`src/ppc/vmx128.sinc`, written from `vmx128.cpp`) |

### L1 to L6: x86 and PowerPC basics

**L1: 16-bit return values**

- **Files:** `x86-16.cspec`.
- **What and why:** the default prototype returns DX:AX (`join`) as a 3-4 byte result (16-bit far pointers and longs).

**L2: `__int16` prototypes**

- **Files:** `x86-16.cspec`.
- **What:** new prototypes `__int16` and `__int16keepds`: arguments AX BX CX DX SI DI DS ES by position, result AX or DX:AX,
  killed-by-call registers and CF/ZF as outputs. `keepds` is for interrupts that keep DS (all but 21h and 2Fh).
- **Why:** they go with C4 and C5.

**L3: The homed PowerPC convention**

- **Files:** `ppc_64_32_homed.cspec` (ours) and one line in `ppc.ldefs` (compiler id `homed`).
- **What:** `ppc_64_32.cspec` without stack arguments.
- **Why:** Microsoft's PowerPC compilers keep locals directly above the outgoing argument home area. So "8 bytes above SP is an
  argument" made locals look like arguments, and branches vanished as unreachable.

**L4: Compiled files only**

- **Files:** `x86.sla`, `ppc_32_be.sla`, `ppc_64_isa_altivec_be.sla`.
- **What and why:** compiled SLEIGH, not in the upstream source tree.

**L5: x86 description fixes**

- **Files:** `src/x86/*.slaspec, *.sinc` (12.1.3's, now in the tree) and `x86.sla` built from them.
- **What:** fixes found by checking the 16-bit corpus's instructions against Unicorn. `packflags` sets FLAGS bit 1 (`pushf` pushed 0);
  `AAD`/`AAM` set SF ZF PF from AL; `IRET`/`IRETD` unpack the flags they pop; `SHR`/`SHRD` set OF correctly.
- **See:** [Checking the SLEIGH descriptions](#checking-the-sleigh-descriptions), below.

**L6: PowerPC description fixes**

- **Files:** `src/ppc/*.slaspec, *.sinc` and the `.sla` built from them.
- **What:** fixes found against Unicorn and the PowerPC interpreter. `mtxer`/`mfxer` move XER's SO OV CA bits too; `stwcx.`/`stdcx.`
  store the register, clear LT GT EQ when the reservation is gone, and drop it either way; `fctid`/`fctiw` round instead of truncating.

### L7 to L12: Xbox 360, 6502, far calls, AArch64

**L7: The Xbox 360 language (VMX128)**

- **Files:** `src/ppc/vmx128.sinc` and `ppc_64_xenon_be.slaspec` (ours), `ppc_64_xenon_be.sla`, a `PowerPC:BE:64:Xenon` entry in
  `ppc.ldefs`.
- **Guards:** `@ifndef XENON` around the Power ISA 2.07/3.0 additions in `altivec.sinc`, and around `maddhd`/`maddhdu`/`maddld` and the
  external-PID vector stores in `ppc_isa.sinc`.
- **Unaligned loads and stores:** the Xenon's opcode-31 `lvlx lvlxl lvrx lvrxl stvlx stvlxl stvrx stvrxl`, generated from the same
  table (same decode on 100,000 words; only line numbers moved).
- **What:** AltiVec plus VMX128 (77 instructions, registers v32 to v127). Upstream has no VMX128: its words decoded as other
  instructions (`lvx128` as `vucmprlb`).
- **Generated file:** `vmx128.sinc` is generated from the decode table in `subsystems/Decompiler.PowerPC/src/vmx128.cpp`. The tests `decompile.vmx128.*`
  check it (17,875 distinct VMX128 words of one game decoded as the table says, every other word as before).
- **Machine type:** `describe.cpp` gives the decompiler `PowerPC:BE:64:Xenon:homed` for machine type 0x1F2.

**L8: The 6502 for the NES lane**

- **Files:** `src/6502/6502.slaspec`, `65c02.slaspec`, `6502.sla`, `65c02.sla`, `6502.ldefs`, `.pspec`, `.cspec`; `nes.pspec` (ours) and a
  `6502:LE:16:NES` entry.
- **What:** fixes found against the chip's documentation. All 151 instructions agree.
  - `ADC` sets V from signed overflow and counts the carry in; `SBC`'s carry is "no borrow".
  - `JSR` pushes the address of its last byte and `RTS` adds one; `BRK` pushes the address two past itself.
  - `PHP`/`BRK` push B set; `BIT` reads its operand once; `$89` is not `STA #imm`.
  - `JMP ($xxFF)` takes its high byte from the same page, and `(zp,X)`/`(zp),Y` wrap in page zero (NMOS only: `65c02.slaspec`
    defines `CMOS`).
- **Why `nes.pspec`:** it marks $2000-$401F volatile, so no hardware access is merged or dropped.

**L9: Direct far CALLF leaves CS alone**

- **Files:** `src/x86/ia.sinc` (`callptr1616`, `callptr1632`) and `x86.sla`.
- **What:** a direct far `CALLF` (9A) no longer writes CS. Its target goes through new subtables without `CS = j16`; `JMPF` still
  uses `ptr1616`/`ptr1632`. The rebuilt `x86.sla` was byte-identical to the committed one before the change.
- **Why:** the code after every far call read CS as the callee's segment. `push cs / push 26FAh` came out as the constant `0x26fa,
  -0x2000` (USER `sub_21_53CC`, to RegOpenKey), now `unaff_CS`.

**L10: Load-and-reserve takes the reservation**

- **Files:** `src/ppc/ppc_instructions.sinc` (`lwarx`, `ldarx`) and the PowerPC `.sla` files.
- **What:** the load-and-reserve instructions take the reservation (`RESERVE = 1`, address, length).
- **Why:** upstream left it commented out, so after a function's first atomic loop every later one read as never succeeding, an
  endless loop, and the code after it was dropped.
- **Result:** xboxkrnl 17559: `sub_8015CF18` decompiles whole; "Removing unreachable block" 128 to 69; 130 of 4,353 functions change.

**L11: Operands that exported nothing**

- **Files:**
  - `AARCH64instructions.sinc` (`vIndexHL32`, `Re_VPR128.dot.sel`, `Re_VPR128.2H.vIndexHL32`, `Re_VPR128.4B.vIndexHL32`).
  - `AARCH64neon.sinc` (`bfdot`, `sudot`, `usdot` by element, `bfdot`'s accumulator).
  - `mips/mipsmicro.sinc` (`DIDISP`, `CPSEL`, `STYPE`, `COP2CC` export their value) and `arm/ARMv8.sinc` (`VPmask`).
  - The rebuilt `AARCH64.sla`, `mips32be/le.sla`, `mips64be/le.sla`.
- **What:** the by-element dot products take `Vm.4B[H:L]` / `Vm.2H[H:L]` instead of an operand that exported nothing. SUDOT by
  element, which no word could match, now decodes.
- **Also:** the microMIPS DI, EI, MFC0, MFHC0, MTC0, MTHC0, SYNC, DVP, EVP, BC2F, BC2T and ARMv8-M's VPST family pass the value their
  operand shows.
- **Why:** C24's check found each; they were C23's crashes.

**L12: The Xenon as the console runs a title**

- **Files:**
  - `ppc_common.sinc` (`cr0flags`, `addExtendedCarry`, `subExtendedCarry`, macros `addCarry`, `subCarry`).
  - `ppc_instructions.sinc` (carries of `addc`, `addic`, `addze`, `subfc`, `subfic`; `divw`; `mulhw`).
  - `altivec.sinc` (`lvebx`, `lvehx`, `lvewx`, `stvebx`, `stvehx`, `stvewx`, `lvsl`, `lvsr`, `vsldoi`, `vaddubm`, `vadduhm`,
    `vsubuhm`, the record compares' CR6).
  - `vmx128.sinc` (`vsldoi128`) and `ppc_isa.sinc` (`ldarx`'s EH form).
  - `ppc_64_xenonexact_be.slaspec` (ours) and its `.sla`.
- **Also:** POWER's `attn` as an instruction that does nothing; the fused multiply-adds, `lwarx`/`ldarx`/`stwcx.`/`stdcx.`, `mffs`,
  `mtfsf` and CTR's count-down as user operations the recompiler serves. Each is an `@ifdef XENON_EXACT` block whose `@else` is the
  old text.
- **What:** the Xenon as the console runs a title, for the recompiler ([Recompiler](../xbox360/recompiler.md)): 32-bit mode (record
  forms compare the low word, XER[CA] is the low words' carry), `divw` zero-extends its quotient, `mulhw` sign-extends its high word,
  `lvebx`/`lvehx`/`lvewx` load the whole aligned quadword.
- **Other descriptions:** unchanged but for line numbers.

**L13: x86 decoding fixes found against Capstone**

- **Files:** `src/x86/ia.sinc`, `src/x86/lockable.sinc`, `src/x86/avx512.sinc` (each change marked `CodeBreaker (L13)`), `x86.sla`,
  `x86-64.sla`.
- **How found:** every code section of 17 binaries (about 11 million 16-, 32- and 64-bit instructions) read by the SLEIGH reader and by
  Capstone 5.0.7, instruction by instruction; each difference confirmed on chosen bytes (2026-12-17,
  [the comparison](disassembler.md#against-capstone); the cases are `subsystems/Decompiler/tests/sleigh_x86_test.cpp`).
- **What:**
  - A repeated `66` or `67` prefix counts once (two toggled the size back: `66 66 69 ...` read a 32-bit immediate). New context bits
    `opsizeOverridden`, `addrsizeOverridden`.
  - A REX prefix followed by another prefix is ignored, as the processor ignores it (`44 F0 00 00`, `40 41 B0 43` failed to decode).
  - `MOV Sreg,r/m` (`8E`) printed its operands the other way round; its p-code was right.
  - `0F 18 /0-/3` with a memory operand are `PREFETCHNTA`/`T0`/`T1`/`T2`, not `NOP`.
  - `REX.W A7` is `CMPSQ`; `F3 0F 09` is `WBNOINVD`.
  - Invalid forms are refused: `INC` of memory is `/0` only (`FF /7`, `FE /2`-`/7` decoded as `INC`); `JMPF`/`CALLF` with an
    immediate pointer (`EA`, `9A`) do not exist in 64-bit mode.
  - `SYSCALL` in 16- and 32-bit code (AMD), with ECX the return address; `D9 D8+i` is an alias of `FSTP ST(i)`.
  - A broadcast operand shows `{1toN}`; `F2` before a branch shows `.BND` and `3E` before an indirect `CALL`/`JMP` `.NOTRACK` in 32-
    and 64-bit code (display only).
  - "Not in 64-bit mode" asked `bit64` alone, which a `67` prefix clears in `x86-64.sla` (`bit64` shares a bit with `addrsize`):
    `AAA`, `AAD`, `AAM`, `AAS`, `DAA`, `DAS`, `SALC` and `INTO` now also ask `longMode`, and `MOVSXD` no longer needs `bit64` (so
    `67 63 ...` decodes).
  - In 64-bit mode `VMREAD` and `VMWRITE` are 64-bit without REX.W.
  - EVEX `VPBROADCASTB/W/D/Q` from a general register (`7A`, `7B`, `7C`): the generated constructors had no source operand (upstream's
    "did not recognize operand r32"); they now name it and their p-code reads it.
- **Left:** nothing: XOP, FMA4, TBM, LWP and AVX512_4FMAPS/4VNNIW came with L15.

**L14: x86 decoding fixes found against Zydis**

- **Files:** all of `src/x86` but `adx`, `lockable`, `macros`, `mpx`, `pclmulqdq`, `rao`, `smx` and `cmpccxadd`; `x86.sla`, `x86-64.sla`;
  the 15-byte limit is in `sleigh_reader.cc`.
- **How found:** about 1.6 million generated encodings (every opcode map, ModRM shape, prefix and VEX/EVEX payload that changes how an
  instruction is read, in 16-, 32- and 64-bit code) and the 17 binaries of L13, each read by the SLEIGH reader, Zydis 5.0 and Capstone
  5.0.7 (2026-12-22). First the length and mnemonic were compared, then the registers and the size of the memory operand.
- **Result:** encodings both others read and ours did not, or whose length was wrong:

  | Sweep | Not read before | Now | Wrong length before | Now |
  |---|---:|---:|---:|---:|
  | 16-bit | 4,413 | 2 | 95 | 0 |
  | 32-bit | 2,575 | 2 | 352 | 0 |
  | 64-bit | 7,166 | 0 | 1,007 | 0 |

- **What:**
  - Wrong operands, wrong p-code with them: `MOVDQ2Q` and `INVPCID` named the wrong register; `VPEXTRW` (`0F3A`) and the EVEX `VPEXTRB` wrote the
    register of the source field; `EXTRACTPS`, `SLDT`, `SMSW`, `LAR`, `LSL` and `PINSRB` used 4 or 8 bytes of memory for 1, 2 or 4;
    the EVEX `VCVTPD2DQ` of a YMM wrote a YMM; the ZMM register forms of `VMOVUPS`/`VMOVUPD`/`VPCOMPRESSD`/`VPCOMPRESSQ` moved 16 bytes;
    EVEX gathers and scatters used a general register as the index.
  - EVEX.b with a register operand is a rounding mode, and the vector is then 512 bits: these read as XMM, YMM or ZMM by the mode.
  - Mandatory prefixes: `66` no longer selects the plain form (`66 0F AE /6` is `CLWB`), and forms that take none refuse one.
  - Fields the processor checks: VEX.vvvv and EVEX.vvvv/V' unused must be 1111b; vector length 3 does not exist; zeroing needs a
    mask, gathers need a mask; VEX.L is ignored by scalars; register-only and memory-only forms ask for theirs.
  - `GF2P8MULB` has no immediate; `VGETMANTSS/SD`, `VREDUCESS/SD` and `VRNDSCALESS` have one (all had the wrong length).
  - `MOV` to and from CR and DR: only the registers there are, ModRM.mod ignored. `66` before a near branch in 64-bit code is ignored.
  - `RDSSPD` and `RDSSPQ` instead of `NOP`; byte registers under a `67` prefix (`67 43 B6 A5` was refused).
  - FMA, 256-bit VAES and VPCLMULQDQ, `CLFLUSHOPT` and SGX in 32-bit code. Six x87 aliases (`DC D0`, `DC D8`, `DE D0`, `DD C8`, `DF C8`, `DF D0`/`D8`).
  - An x86 instruction longer than 15 bytes is none.
- **Left:** nothing that L16 did not settle.

**L15: the x86 instruction sets that were missing**

- **Files:** `src/x86/newer.sinc` (new), the XOP prefix and the tile registers in `src/x86/ia.sinc`.
- **What:** XOP, FMA4, TBM and LWP (AMD); AMX; AVX-VNNI and AVX-IFMA in their VEX forms; AVX-VNNI-INT8 and INT16; AVX-NE-CONVERT; the VEX
  SHA512, SM3 and SM4; Key Locker; TDX, `XSUSLDTRK`/`XRESLDTRK`, `MCOMMIT`, `RDPRU`, `INVLPGB`/`TLBSYNC`, `PCOMMIT`; AVX512_4FMAPS and 4VNNIW.
- **P-code:** TBM and `BEXTR` are written out. The vector, tile and key operations are calls of a named operation on their operands, as
  the rest of this description does for AVX; an AMX tile is an opaque 64-byte register.
- **Left:** Knights Corner's forms (a processor no longer made, whose encodings overlap others').

**L16: APX, AVX10.2 and the newest AMX; what EVEX still read wrongly**

- **Files:** `src/x86/avx10.sinc`, `apx.sinc` and `map1.sinc` (new); `ia.sinc`, `avx512.sinc`, `avx512_manual.sinc` and most others; `x86.sla`, `x86-64.sla`.
- **How found:** L14's sweep, with REX2, EVEX maps 4 and 7 and random payloads added, and the operands compared too: registers, memory,
  displacements, immediates (2026-12-22; 721,300 encodings Zydis reads in 64-bit code, 549,164 in 32-bit code).
- **New:**
  - APX: registers R16 to R31, by REX2 and by EVEX; the third register (NDD) and flags left alone (`{NF}` after the name); `CCMPcc`,
    `CTESTcc`, `CFCMOVcc`, `SETZUcc`, `IMULZU`, `PUSH2`/`POP2`, `PUSHP`/`POPP`, `JMPABS`; the BMI, `CMPccXADD`, mask and tile moves in EVEX.
  - AVX10.2 (FP8, saturating conversions, `VMINMAX`, `VCOMX`, VNNI in EVEX and others), SM4 in EVEX, `MOVRS`, AMX-AVX512, AMX-MOVRS and ACE.
  - The instructions after an `0F` byte are in `map1.sinc`, which `x86.slaspec` includes twice: with that byte, and for REX2, whose M0
    bit stands for it.
- **Fixed:**
  - 19 mask instructions (`KANDB` and its like) refused every second source but K0: L14's own mistake.
  - 299 forms scaled an EVEX 8-bit displacement by the wrong size.
  - EVEX.b where there is no rounding or broadcast, zeroing without a mask or in memory, register numbers that do not exist, and LOCK
    before an instruction that cannot be locked are refused.
  - In 32-bit code: the fourth register of FMA4 and the VEX blends, quadword-indexed scatters, W ignored where the processor ignores it.
  - `LZCNT` with one register as source and result took CF from the result.
- **Result:** what Zydis reads and this does not: Knights Corner's forms, register forms of reserved NOPs and prefetches, and prefixes on
  `PCOMMIT` and `RDPRU` that only Zydis takes. Generated encodings read that Zydis and Capstone refuse, reserved NOPs aside: 16- and
  32-bit 3,016 to 850 (548 of them `MOV` with the 386's and 486's test registers, on purpose), 64-bit 2,378 to 282 (mostly forms whose
  result register is also a source, which the processor refuses).
- **P-code:** APX's is written out. Each form with an older self was run beside it on random registers, flags and memory: 610,203 runs of
  149 forms, all alike. AVX10.2 and the tiles are calls of a named operation, as in L15.

### Left on purpose in the x86 description

- **Not modelled or not written:** AF is not modelled; far `call`/`jmp`/`retf` do not write CS; an address-size prefix (`67`) widens a
  16-bit push's stack pointer to ESP.
- **Copies from the release:** `x86.ldefs`, `x86.opinion` and `x86gcc.cspec` differ from the base commit only because they are the
  12.1.3 release's copies. Master later added Swift and raised the x86 language version 4.8 to 4.9.

## Checking the SLEIGH descriptions

Every instruction the decompiler reads becomes p-code through a SLEIGH description. If a description is wrong, every later
analysis is built on the wrong meaning, so descriptions were checked against a real processor's emulator (2026-10-18 to 2026-10-28).

### The tools

- **`pcodecheck.exe`** (`kernel/Core.Decompiler/src/decompile/engine/pcodecheck.cc`, built beside `codebreaker.exe`) runs one instruction's p-code with the
  core's own emulator from a given state (registers, flags, memory) and prints what it left. Cases come on stdin.
  - Modes: `x86-16-real` (`segment() = base * 16 + offset`, as `x86-16-real.pspec` says), `x86-32-flat`, `ppc-be-64`, `6502`, each
    also with `-lift` (the p-code, for the judge's path explorer) and `asm`.
  - An operation the emulator has no meaning for (`in`, `out`, `int`, privileged ones) makes a case *untested*.
- **A Python harness** took every distinct instruction form the corpus uses (mnemonic, operand kinds and sizes, prefixes).
  - It tried up to 3 encodings of each, from 8 random states each.
  - It ran each in Unicorn and through the p-code, and compared registers, flags (except those Intel leaves undefined), bytes
    written and the next instruction.
- **`sleigh.exe`** (built on request: `Build.cmd msvc Release sleigh`, into `build\msvc\Migrated\bin\Release`) is the core's own SLEIGH compiler:
  `sleigh [options] x.slaspec [x.sla]` (`-a` scans a folder, `-y` writes the XML debug form).
  - Unchanged, it compiles 12.1.3's `x86.slaspec` byte for byte to the `.sla` the decompiler shipped with.
  - That became true once it could read a 64-bit constant on Windows (C10).

### Results

<details>
<summary>Check runs, 4 rows, 2026-10-18 to 2026-10-28</summary>

| Run (date) | Forms | Agree | Differ on purpose | Untested | Spec bugs fixed |
|---|---:|---:|---:|---:|---|
| x86-16, 16-bit corpus modules (2026-10-18) | 476 | 399 (395 before) | 9 | 68 | 4 (L5) |
| x86-16, USER GDI KRNL386 VGA KEYBOARD of MINI.CAB (2026-10-28) | 470 | 393 | 10 | 67 | 1 (L9) |
| x86-32 flat, KERNEL32 and GDI32 (2026-10-18) | 277 | 247 | 1 | 29 | 0 |
| PowerPC, the Xbox 360 SDK's instructions (2026-10-19) | 279 | 233 (226 before) | 4 | 42 | 3 (L6) |

</details>

The 6502 description was checked against the chip's documentation: 151 instructions, all agree after the L8 fixes.

### Description bugs the checks found

The bugs are entries L5, L6, L9 and L10 above (`pushf`, `iret`, `aad`/`aam`, `shr`/`shrd`, the direct far `call`, `mtxer`/`mfxer`, `stwcx.`/`stdcx.`,
`fctid`/`fctiw`, `lwarx`/`ldarx`).

### Left on purpose

The x86 items (AF, far `call`/`jmp`/`retf`, the address-size prefix) are under "Left on purpose in the x86 description" above. Also:

- **Untested in 32-bit** besides `in`/`out`/`int`: what needs descriptor tables and a segment register's push.
- **PowerPC differences:** `divwo.` (Unicorn keeps OV set after a division that does not overflow: a reference bug), `fctid` on an
  exact tie (the processor rounds to even, p-code `round` away from zero), and accesses that wrap past 0xffffffff.
- **PowerPC untested:** VMX vector ops, cache hints, `sync`, traps, `mtmsrd`, the time base.
- **PowerPC reference:** Unicorn's PowerPC cannot have its machine state register set, so the reference ran in 32-bit mode with
  floating point off. 64-bit and floating-point forms ran on CodeBreaker's own interpreter.

### What exists today

The Python harness and its reports are gone, so the results above have not been re-run. What runs now:

| What | How |
|---|---|
| x86 description against Unicorn, random instructions and programs | `build\msvc\Migrated\bin\Release\cb_tests.exe --filter emulate.pcode_cpu.x86` |
| The p-code emulator against Unicorn on a binary, after every instruction | `pcode_emucheck.exe unicorn <x86.sla> <16\|32> <binary> <steps>` (target `pcode_emucheck`, built on request) |
| The translator never faults on any word of any description | `--filter emulate.pcode_translator` |
| PowerPC lanes against the interpreter; PowerPC vector operations against a second model | `--filter emulate.pcode_cpu.ppc`, `--filter emulate.pcode_ops_ppc` |
| VMX128's decode table and its generated `vmx128.sinc` | `--filter decompile.vmx128` |
| The assembler as the reader's inverse on real code | `sleigh_asmcheck.exe <file.sla> <binary> <offset> <base> <count>` (target `sleigh_asmcheck`) |

`pcodecheck.exe` is still built and used (the judge's path explorer lifts through it), but nothing drives its run-one-instruction
mode over a corpus.

## Rebasing onto a newer upstream

Six steps. Each change above is small and marked, so re-applying them is mechanical.

1. Clone upstream: `git clone --filter=blob:none --no-checkout https://github.com/NationalSecurityAgency/ghidra.git`.
2. Copy its `cpp/` over `core/cpp` and its language files over ours.
   - Re-apply C1 to C28 and L1 to L18; each is small and marked (`git grep -l CodeBreaker -- kernel/Core.Decompiler/src/decompile/engine/core`, and the
     entries above).
   - Drop any change upstream has fixed itself, C2, C6, C7, C9, C10, C21, C23 and C24 first.
   - Keep our `languages/src` additions (the `*exact` and Xenon descriptions).
3. Recompile each `.sla` with `sleigh.exe x.slaspec x.sla` (above). A description we did not change must come back
   byte for byte; check the `.sla` format version still reads (the mixed-base note above).
4. Compare with upstream file by file, ignoring line endings (`git diff --no-index --ignore-cr-at-eol`). Only the files named in the
   entries above may differ. There is no script for this any more.
5. Run the tests that touch the engine (`build\msvc\Migrated\bin\Release\cb_tests.exe --filter decompile.`, `--filter emulate.pcode`) and the full suite
   (`python tools\Scripts\src\Measure.py test`), and explain every difference in the decompiled C.
6. Update this page: base commit, dates and the entries.
