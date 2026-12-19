# A decoder generated from the SLEIGH description

Status: designed 2026-12-18, not yet built. Why it is next: [speed](../development/speed.md), "The disassembler against Zydis".

## Why

The SLEIGH reader answers an instruction it has read before (by the bytes its reading looked at) in about 450 cycles. An
instruction it has not read costs 3,000 to 6,000 cycles: the SLEIGH runtime interprets the description for it, walking a parse
tree of constructors (`Sleigh::resolve`), printing it piece by piece through virtual calls and streams (`printAssembly`), and
for a branch or call making its p-code to find where control goes (`oneInstruction`). Zydis decodes and formats any instruction
in 320 to 500 cycles. A quarter to a third of real code is instructions not read before, so that interpretation is the gap: with
it near Zydis's cost, the reader is as fast as Zydis on new code and faster on code it has seen.

Measured on the way (cycle counters in `Reader::at`, 64-bit, 2 MB of ntdll, ucrtbase and D3DCompiler_47, cold):

| path | instructions | cycles each | share |
|---|---:|---:|---:|
| answered from what was kept | 68% | 445 | 19% |
| read, then kept | 11% | 5,900 (`keep` 1,100 of it) | 40% |
| read, depends on its address (branch, call, RIP-relative) | 21% | 3,100 | 40% |

Tried and not kept, because they measured no faster: the decision trees as flat tables (the interpretation is not in the tree
walk but around it), a trie whose busy nodes are tables, a cached context lookup, reading into a caller's `Instruction`, and
keeping address-dependent instructions as templates (their numbers recomputed; slower, as the template cost more than the read).

## What is generated

A build step reads each compiled `.sla` the reader uses for speed (x86, x86-64 first) and writes C++:

1. **Resolve.** Per table, a function that is its decision tree as nested `switch`es on constant bit ranges, its leaves as
   inline mask compares, returning the constructor's number. Per constructor, its operands' offsets and lengths as constants
   where the description makes them constant (most of them), its context changes as straight-line code on the context words.
   The result is a small fixed-size parse record (constructor per node, offsets, lengths, context), not the runtime's
   `ConstructState` tree.
2. **Text.** Per constructor, its print pieces as appends to one output buffer, its operands' values (token fields, context
   fields, the few expressions: plus, shifts, and, or, `inst_next`) as inline arithmetic, register names from tables.
3. **Flow.** Per constructor, from its p-code template: whether it can branch, call or return, and where the target comes from
   (an operand's export, `inst_start`, `inst_next`), so the flow and target come from the parse record without making p-code.

The runtime stays for everything else (p-code for the decompiler and emulator, every other processor) and as the reference:
the generated decoder is used only for a description whose `.sla` it was generated from (checked by a hash).

## How it is proven

- Every instruction of the corpus (`x86prof dump`, 1.39 million of them) and of the generated sweep (`Compare3 --sweep`,
  1.56 million encodings per mode) reads the same through the generated decoder and the runtime: length, text, flow, target,
  and the bytes the reading looked at (which the reader keeps answers under).
- `x86prof` A/B against HEAD; `Compare3 --bench` against Zydis and Capstone.

## Order

Resolve first (the parse record checked against the runtime's tree for every corpus instruction), then text, then flow; each
step lands when it reads the corpus the same and is measured faster.
