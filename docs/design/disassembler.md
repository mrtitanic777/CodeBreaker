[Documentation](../README.md) / Design

# The disassembler

CodeBreaker reads every instruction, of every processor, with one reader over SLEIGH descriptions
(`kernel/Core.Decompiler/src/decompile/engine/sleigh_reader.*`), the same descriptions the decompiler lifts to p-code and the
emulator runs. This page covers its two front ends, how it is made fast, and how it compares with Capstone and Zydis. Timing
numbers are in [speed](../development/speed.md), "The disassembler against Zydis".

## Using it

- **Command:** `codebreaker disassemble FILE` (any program or ROM; `--cpu NAME` for raw bytes; `disassemble --list` names the
  processors). Its inverse is `codebreaker assemble` ([architecture](architecture.md#one-engine-per-job)).
- **C++:** `sleigh::Reader` (`sleigh_reader.hh`): `at()` gives one instruction's length, text, control flow and target; `detail()`
  its operands, registers read and written, and where the immediate and displacement sit in the bytes; `pcode()` its p-code.
- **The Capstone API:** CodeBreaker ships no `capstone.dll`. Code written against Capstone (about 45 source files) calls
  `core/capstone_api`, and `decompile::install_capstone_provider()`, called at the start of each program, answers it with the
  SLEIGH reader. Capstone's headers stay, for the types.

| Architecture through the Capstone API | Description | What gives Capstone's numbering |
|---|---|---|
| x86 | `x86.sla`, `x86-64.sla` | Registers and operand access from tables generated from Capstone (`capstone_x86_forms.inc`) |
| PowerPC 32 and 64 (big-endian) | `ppc_64_isa_altivec_be.sla` | SLEIGH says which instruction; `capstone_ppc.cc` writes it with Capstone's aliases and ids |
| ARM, Thumb | `ARM7_le.sla` | SLEIGH gives existence, length and operands; the form comes from Capstone's decoder tables (`capstone_arm_tables.inc`) |
| AArch64 | `AARCH64.sla` | As ARM (`capstone_a64_tables.inc`) |

The tables were generated once from Capstone 5.0.7 under its BSD licence (`thirdparty/Bundled/bin/capstone-LICENSE.txt`).

## The fast path

SLEIGH's runtime walks a parse tree of constructors, prints through virtual calls and streams, and makes an instruction's p-code
to find where a branch goes: 3,000 to 6,000 cycles an instruction, against Zydis's 320 to 500 (2026-12-21). `sleigh_compiled.hh`
and `.cc` turn a loaded description into two things:

1. **Tables.** The decision trees, patterns, operands, context changes, print pieces and way out, as flat arrays; reading from
   them allocates nothing and calls nothing virtual. They are made once per description per process, and only after a reader has
   read 20,000 instructions (making them costs as much as reading 100,000 to 200,000 without), or at once with `use_tables(true)`.
2. **Shapes.** Most instructions have been read before with other numbers in them. A reading notes which bytes decided it and is
   kept as text with a gap and a recipe for each number; the next instruction with the same deciding bytes fills them in. Shapes
   are found by a trie over those bytes, one root per context. About 96% of a program's instructions were answered this way
   (2026-12-21). A pattern that only asks whether a byte is zero is kept as that question, or every displacement would make a
   shape. Memory is bounded (131,072 shapes); at the bound all are dropped and remade. `detail()` uses shapes too
   (`sleigh_detail.hh`).

A C++ generator per description was considered; tables need no generated files, no check that they match the description, and
serve every processor.

**What it leaves to the runtime:** `read` answers an instruction, "none here", or "ask the runtime". The runtime is asked for delay
slots, a context change for later instructions, `inst_next2`, cross-builds, divisions, a constructor with named p-code sections
(or, when the way out is wanted, one with no p-code) and unaligned addresses. A description whose code space is addressed in words,
or with more than eight context words, gets no tables. P-code is always the runtime's.

**How it is proven:**

- `decompile.sleigh_tables` tests read patternless bytes with every processor's description, by tables and by runtime; length, text,
  flow and target must match.
- `x86prof check <32|64> <PE files>` does so for every instruction of whole programs and 3 million random ones (build it with
  `tools/Scripts/src/speed/x86prof.cmd`). On 2026-12-21: 1.39 million instructions of six Windows DLLs and 6 million random ones,
  no difference; the runtime was asked 114 times.
- `Reader::use_tables(false)` turns the tables off, to compare.

## Against Capstone

Measured 2026-12-17 against Capstone 5.0.7, over every code section of 17 binaries (16-, 32- and 64-bit, about 11 million x86
instructions), through the Capstone API:

| x86 | 16-bit | 32-bit | 64-bit |
|---|---:|---:|---:|
| Instructions | 11,794 | 3.9 million | 7.0 million |
| Same text | 99.57% | 99.96% | 99.95% |
| Same detail (operands, implicit registers, `cs_regs_access`) | 100% | 99.999% | 99.98% |

Over 22 rebuilt Windows 95 16-bit modules (620,372 instructions), the text was the same for 99.46% and the detail of those for
99.997%. The goldens that depended on the differences were updated after checking them. Differences kept on purpose:

- In 16-bit code `98` and `99` are `cbw` and `cwd`, not `cwde` and `cdq`; a `3E` prefix on a 16-bit call is `ds`, not `notrack`; a
  16-bit branch target wraps at 64K; `enter`'s operands are unsigned and its level is the whole byte.
- `lock` on an instruction that cannot take it (`lock add ax, [bx]`) is no instruction, as on the processor.
- A far indirect `call`/`jmp` is `lcall`/`ljmp`; a `cmp` predicate pseudo-op has its own id.

Other architectures, same day, of the instructions both read: PowerPC text the same for 99.99% or more of GameCube, Wii and Xbox 360
code and 99.98% of 500,000 random words; ARM and Thumb 100% (GBA test ROMs and 100,000 random words each); AArch64 100% (2.15
million instructions of two Switch programs and 100,000 random words). Ids and groups matched for all of those. What differs on
purpose:

- PowerPC: Capstone swaps the halves of `xvtstdc*`'s data-class mask, prints `cmprb`'s field as a condition bit, and accepts words
  whose reserved bits are set (about 1 random word in 100); CodeBreaker reads those as no instruction. Neither reads paired-single,
  QPX or SPE.
- ARM, Thumb, AArch64: Capstone reads some words SLEIGH does not (6% of random ARM words, 1% of Thumb and AArch64, a few in real
  code); CodeBreaker calls them no instruction. In AArch64 these are SME and SVE2 instructions Ghidra's description lacks (`za`
  tile loads and stores, `fmopa`, `psel`, `cdot`, `histcnt` ...: 0.2% of ftpd, 0.4% of NX-Shell); adding them to `AARCH64.slaspec`
  would close it. Capstone also carries a Thumb IT block's conditions to later instructions within one call; CodeBreaker reads each
  instruction alone.

`Reader::detail()` itself reports the p-code's view, which differs from Capstone's by design: a register an instruction may keep is
read (`cmovcc`'s destination, a masked AVX-512 destination), a VEX or EVEX instruction writes the whole ZMM register, and `leave`
reads only RBP.

## Against Zydis

The x86 descriptions were compared with Zydis 5.0 and Capstone 5.0.7 over about 1.6 million generated encodings and the same 17
binaries, and the gaps were closed (changes L13 to L16 in [the fork's record](decompiler-fork.md#changes-to-the-language-files)).
Final state (2026-12-22): what Zydis reads and this does not is Knights Corner's forms, register forms of reserved NOPs and
prefetches, and some prefixes on `PCOMMIT` and `RDPRU`; generated encodings this reads that Zydis and Capstone refuse, reserved NOPs
aside, are 850 in 16- and 32-bit code (548 are the 386's and 486's test-register `MOV`s, on purpose) and 282 in 64-bit code.
The x86 cases are tests in `subsystems/Decompiler/tests/sleigh_x86_test.cpp`.
