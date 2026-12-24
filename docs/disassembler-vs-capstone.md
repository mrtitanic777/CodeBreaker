# CB's x86 disassembler (SLEIGH) against Capstone 5.0.7

`src/` here is the first CodeBreaker repository's, where this was measured ([where it went](MIGRATION.md)).

2026-12-17. Can CB's own disassembler (the SLEIGH reader, `Subsystems/Decompiler/src/decompile/engine/sleigh_reader.*` with
`languages/x86.sla` and `x86-64.sla`) do everything Capstone does, so that Capstone can go?

**Answer, first run: not yet.** It decoded almost all real code identically and was right in places where Capstone
is wrong, but it had confirmed bugs and no equivalent of the Capstone detail API that 35 `src/` files use.

**Update, later the same day: the gaps are closed.**
- **The 11 bugs, plus 4 more found while fixing them, are fixed in the descriptions:** L13 in
  `docs/design/decompiler-fork.md`, tests in `Subsystems/Decompiler/tests/sleigh_x86_test.cpp`.
  - Instructions Capstone reads and SLEIGH did not: 32-bit 1,485 to 1,472 (nearly all now `LOCK` on a register destination,
    which the processor refuses); 64-bit 592 to 37.
- **The reader has the detail API**, `sl::Reader::detail()`: operands, registers read and written, and the immediate and
  displacement places in the bytes.
- **Checked against Capstone's detail on the same 11 million instructions:** 98.8% agree in everything (operands, offsets,
  registers read and written). The differences that are left are listed under "Detail: what still differs".
- Not done yet: `source/processors.cpp` and the 35 files still use Capstone.

![CB's disassembler against Capstone](images/disassembler-vs-capstone.svg)

## How it was checked

The comparison program and its raw output are kept in the CodeBreaker repository's working folder
(`work/system-rewrite/disasm-compare/`:
`Compare.cpp`, `build.cmd`, `coverage.py`, `results*.txt`), which Git does not keep.

- `Compare.exe <files>`: opens each file through CodeBreakerV2 (Core.dll with Formats.NE / Formats.PE), decodes every
  code section with both decoders in lockstep, and compares length, mnemonic (Intel synonyms such as je/jz are
  treated as the same), flow and branch target.
- `Compare.exe --hex <bits> <bytes>...`: one chosen encoding through both decoders. Every bug below was confirmed
  this way.
- `coverage.py`: Capstone's own instruction list (`x86.h`, its source) against every mnemonic the SLEIGH x86
  description defines (`languages/src/x86/*.sinc`).

17 binaries, about 11 million instructions: 16-bit NE (lzexpand, ver, comm.drv, charmap), 32-bit (msvcrt, ntdll,
D3DCompiler_47, mfc42, jscript9) and 64-bit (ntdll, ucrtbase, D3DCompiler_47, msmpeg2vdec, DirectML, onnxruntime,
mfcore, numpy's AVX-512 build). Full output: `results.txt`.

| | 16-bit | 32-bit | 64-bit |
|---|---|---|---|
| instructions compared | 11,794 | 3,938,997 | 7,029,027 |
| length differs | 0 | 118 | 8 |
| SLEIGH fails, Capstone reads | 0 | 1,485 | 592 |
| Capstone fails, SLEIGH reads | 0 | 686 | 1,139 |
| branch target differs | 0 | 0 | 2 |

Most of the failures on either side are data inside code sections. The patterns behind them are listed below.

## SLEIGH bugs to fix (ours: the description and the reader)

| # | Bytes | Capstone (right) | SLEIGH (wrong) |
|---|---|---|---|
| 1 | `8E C0` (16-bit) | `mov es, ax` | `MOV AX,ES`: a segment-register move printed backwards |
| 2 | `66 66 69 C0 12 34` | `imul ax, ax, 0x3412` | fails; with two 66 prefixes the operand size is wrong (`66 66 69 ...` reads a 32-bit immediate) |
| 3 | `40 41 42 B0 43`, `44 F0 00 00`, `46 2E 09 00` | `mov al, 0x43` ... | fails: a REX that is not the last prefix before the opcode (the CPU ignores it) breaks decoding |
| 4 | `0F 18 /0-/3` | `prefetchnta/t0/t1/t2` | `NOP` |
| 5 | `48 A7` | `cmpsq` | `CMPSD` |
| 6 | `F3 0F 09` | `wbnoinvd` | `WBINVD` |
| 7 | `FF 3A`, `FE 92 ...`, `EA ...` in 64-bit | invalid (#UD) | decoded as INC / INC / JMPF |
| 8 | `0F 05` in 32-bit | `syscall` | fails |
| 9 | `D9 D8+i` | `fstpnce` (undocumented FSTP alias) | fails |
| 10 | `62 F1 74 D9 58 00` | `... dword ptr [rax]{1to16}` | the `{1to16}` broadcast is not printed |
| 11 | `3E FF D0`, `F2 FF D0` | `notrack call`, `bnd call` | the prefix is not printed |

Not in SLEIGH at all when this was written (all added on 2026-12-22, L15 of the fork's record): AMD's XOP, FMA4, TBM and LWP (`vpcmov`, 4-operand
`vfmaddps`, `blcfill`, `lwpins`; AMD dropped them with Zen) and Knights Mill's AVX512_4FMAPS / 4VNNIW (`v4fmaddps`, `vp4dpwssd`).

## Where SLEIGH is right and Capstone is wrong

| Bytes | Capstone | SLEIGH (right) |
|---|---|---|
| `99`, `98` in 16-bit | `cdq`, `cwde` | `CWD`, `CBW` |
| `63 40 03` in 64-bit | fails | `MOVSXD EAX, ...` (valid without REX.W) |
| `0F B9 C0` | `ud1`, 2 bytes | `UD1 EAX,EAX`, 3 bytes (UD1 has a ModRM) |
| `F0 12 0A` | `lock adc cl, [edx]` | refused: LOCK with a register destination is #UD |
| `62 F5 74 48 58 C2` | fails | `VADDPH` (AVX512-FP16): Capstone lacks about 150 newer instructions SLEIGH has |

Different by design, not wrong: SLEIGH treats `int3` and `hlt` as ending the flow and `loop` / `rep` as branches;
it reads `WAIT; FNSTSW` as one `FSTSW`; and it names `pclmulqdq` by its immediate (`PCLMULLQLQDQ`).

## Beyond decoding: what `src/` uses from Capstone that the SLEIGH reader does not give yet

The reader gives text, length, flow, target, register names and full p-code. `src/` also uses Capstone's detail:
- structured operands (type, register, memory base/index/scale/displacement, size): 25 files;
- registers read and written (`cs_regs_access`, `.access`): 52 files;
- byte positions of the immediate and the displacement (`imm_offset`, `disp_offset`): 14 files;
- flags read and written (`eflags`): 7 files;
- instruction groups (`CS_GRP_*`): 5 files.

The p-code holds the registers and flags. The operand structure and the encoding offsets need new reader API
(SLEIGH knows them internally: its operand handles and token positions).

## Detail: what still differs (final run)

| bits | instructions checked | differ in anything |
|---|---:|---:|
| 16 | 11,794 | 1,504 |
| 32 | 3,937,972 | 66,551 |
| 64 | 7,030,033 | 68,239 |

What the differences are, largest first:

**Capstone is wrong (SLEIGH's p-code is the processor's):**
- Registers it leaves out:
  - RSP for `push`/`pop` of a segment register and for `retf`;
  - AX for `aaa`, `aas`, `daa`, `das`, `aam`;
  - RDI read by `test ..., dil`;
  - the destination read by `adox`;
  - RAX written by `lock cmpxchg`.
- RAX wrongly listed as written by `test`, `cdq`, `cqo` and `bound`.
- A displacement after a `66` prefix sized as 2 bytes when it is 4 (`66 89 83 14 01 00 00`).
- ENTER's level sign-extended (`-0x7d`): the processor uses its low 5 bits, as SLEIGH says.

**Different on purpose (the p-code's view):**
- A register an instruction may keep is read: `cmovcc`'s destination; a masked AVX-512 destination, which keeps the elements its
  mask leaves.
- A VEX or EVEX instruction writes the whole ZMM register, because it zeroes the rest.
- `leave` reads RBP only: it writes RSP before reading it.

**Display only:**
- `xchg`'s and the string instructions' operand order.
- String instructions do not print their implicit `AL`/`EAX` (`STOSD ES:EDI`).
- A far pointer is one operand.
- The `is4` register of `vblendv*` is a register operand, not an immediate.

**Left:** `nop` with a memory operand reads nothing; an EVEX instruction with no mask reads its destination, because the
description merges through it even when k0 masks nothing.

## To retire Capstone

1. ~~Fix bugs 1-11 in `languages/src/x86/*.sinc` and recompile the `.sla` files.~~ Done, with 4 more (L13).
2. Add the missing instructions, or decide not to: XOP/FMA4/TBM/LWP and Knights Mill are dead hardware.
3. ~~Give the reader the detail API: operands, registers read and written, flags, encoding offsets.~~ Done
   (`Reader::detail`; flags are registers: CF, ZF ...).
4. Switch `source/processors.cpp`'s x86 rows and the 35 files to the reader, proving each on its tests, and run
   `Compare.exe` again until only "different by design" remains.
5. Delete Capstone.
