# The fast instruction decoder

How CodeBreaker reads an instruction from its SLEIGH description quickly. Built 2026-12-21, in
`Subsystems/Decompiler/src/decompile/engine/sleigh_compiled.hh` and `.cc`; the numbers are in [speed](../development/speed.md),
"The disassembler against Zydis".

## Why

SLEIGH's runtime interprets a processor's description: it walks a parse tree of constructors (`Sleigh::resolve`), prints it
through virtual calls and streams (`printAssembly`), and for a branch or call makes its p-code to find where control goes
(`oneInstruction`). That cost 3,000 to 6,000 cycles an instruction. Zydis decodes and formats one in 320 to 500.

## The design

`Compiled` turns a loaded description into two things. The tables are made once for all readers of a description in the process; a reader
gets them when another has them already, or when it has read 20,000 instructions (making them takes as long as reading 100,000 to 200,000
without them, by the runtime, so a program that reads a few never pays for them). `use_tables(true)` asks for them from the next instruction on.

1. **Tables.** The decision trees, patterns, each constructor's operands, context changes, print pieces and way out, as flat
   arrays. Reading from them allocates nothing and calls nothing virtual.
2. **Shapes.** Most instructions are ones read before with other numbers in them. Each reading from the tables notes which bytes
   decided it, and is kept as its text with a gap for every number and a recipe for each number (from which bytes, and whether from
   the address). The next instruction with the same deciding bytes is that shape with its own numbers put in. Shapes are found by
   walking a trie by those bytes, from a root per context. About 96% of the instructions of a program are answered this way.

A pattern that only asks whether a byte is zero is kept as that question, not as the byte: otherwise each displacement would make a
shape of its own. The memory is bounded (131,072 shapes); when a bound is reached they are all forgotten and made again.

`detail()` (operands, registers read and written, where the numbers sit) uses the shapes too: the runtime reads the first instruction of a
shape or two, and the details of the next are those with its own numbers put in (`sleigh_detail.hh`).

The first plan was a build step that wrote C++ from each `.sla`. The tables need no generated files and no check that they match the
description, and they serve every processor, not only x86.

## What it leaves to the runtime

`read` answers with an instruction, with "none here", or with "ask the runtime". It asks for: a delay slot, a context change for
later instructions, `inst_next2`, cross-builds, divisions, a constructor with named p-code sections or, when the way out is wanted,
one with no p-code, and an address the processor does not align to. A description whose code space is addressed in words, or with
more than eight context words, is not made into tables at all. P-code itself is always the runtime's.

## How it is proven

- `decompile.sleigh_tables` reads patternless bytes with every processor's description, by the tables and by the runtime: length,
  text, flow and target must be the same.
- `x86prof check <32|64> <PE files>` does so for every instruction of whole programs and 3 million random ones. On 2026-12-21:
  1.39 million instructions of six Windows DLLs and 6 million random ones, none different; the runtime was asked for 114.
- `Reader::use_tables(false)` turns the tables off, to compare or to look for a fault.
