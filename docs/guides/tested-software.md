[Documentation](../README.md) / Guides

# Tested software

Every real program put through a CodeBreaker lane: where it came from, its licence, and what came out. Hand-written test programs
(`tests/`) are not listed. [Platforms](platforms.md) says what each platform is.

Numbers are from the day each program was downloaded or last checked (2026-10-23 to 2026-11-30, unless a section gives a later
date). Unless a row says otherwise, a console program was written back as assembly source and built again with CodeBreaker's own
assembler; nothing downloaded was run directly on the PC.

| Result word | Meaning |
|---|---|
| identical | The assembly source CodeBreaker writes assembles back to the original's bytes. It shows the disassembly is complete; it is not the author's source |
| verified | `check` judged every function equivalent. For an identical rebuild this is true by definition; the "diverge" figures show the judge can see a change |
| diverge | A copy with a function's first instruction changed differed from the original when run ("11 of 12 diverge": 11 of 12 judged functions) |
| runs equal | The original's and the rebuild's functions, run from the same states in the platform's interpreter, showed the same |

**Jump to:** [Z80 and Game Boy](#z80-machines-and-the-game-boy) · [6502](#6502-family) · [68000](#68000-machines) ·
[Other 8/16-bit](#other-8-bit-and-16-bit-consoles) · [MIPS](#mips-consoles) · [ARM](#arm-consoles) · [SuperH and PowerPC](#superh-and-powerpc-consoles) ·
[x86-64](#x86-64-consoles) · [Windows and DOS](#windows-and-dos) · [Xbox 360](#xbox-360-titles) ·
[.NET, XNA, Java, translator](#net-xna-java-and-the-translator) · [How to add an entry](#how-to-add-an-entry)

## How to add an entry

1. Use only open-source programs with published source and a licence that allows it. Never add a retail game or other copyrighted
   binary to the repository.
2. Keep the file outside the repository, in a `homebrew-samples` folder beside the checkout (one folder per platform or program) or
   in the folder `CB_HOMEBREW_SAMPLES` names. A test that cannot find its sample skips it; only
   `source.writers.homebrew.samples_are_here` fails for a missing folder (not on GitHub's CI or with `CB_HOMEBREW_SAMPLES=none`).
3. Put it through its lane (`codebreaker check FILE`; `codebreaker corpus reach FOLDER --judge` for a folder).
4. Add a row: program and version, author's repository (and release or folder), licence as stated there ("none stated" if none),
   functions, result. Keep the file name a test reads: tests cite this page for URLs, versions and names.

## Z80 machines and the Game Boy

Downloaded 2026-10-23 from the authors' repositories.

| Program | Platform | Source and licence | Functions | Result |
|---|---|---|---:|---|
| HelloWorld | Master System | PeterLemon/SMS (VDP/HelloWorld); none stated | 3 | Identical, verified |
| Sprite | Master System | PeterLemon/SMS (VDP/Sprite); none stated | 3 | Identical |
| SMSAudio | Master System | PeterLemon/SMS (PSG/SMSAudio); none stated | 3 | Identical, verified |
| 240p Test Suite (suitesg.rom, 32 KB) | SG-1000 | nanochess/240pTestSuite_colecovision; GPL-2.0 | 63 | Identical, verified (no mapper) |
| 240p Test Suite (suitecv.rom, 32 KB) | ColecoVision | nanochess/240pTestSuite_colecovision; GPL-2.0 | 74 | Identical, verified |
| µCity 1.3 | Game Boy Color | AntonioND/ucity; GPL-3.0 | 25 | Identical, verified |
| World Rally (demo, 48 KB) | MSX | theNestruo/msx-wrally; GPL-3.0 | 358 | Identical, verified |
| nohzdyve v1.0 (8 KB) | MSX | plainspooky/nohzdyve; see its repository | 99 | Identical, verified |
| 8K Copier (8KLEVELC.BIN, the best binary on 8KCopier.dsk) | Amstrad CPC (.dsk, extended) | muckypaws/AmstradCPC; LGPL-3.0 | 18 | Identical, verified |
| ROMDump (ROMDUMP.BIN on ROMDump.dsk) | Amstrad CPC (.dsk, standard) | llopis/amstrad-diagnostics; MIT | 1 | Identical, verified |
| Icarus (tape) | ZX Spectrum | MmmPT/icarus-zx-spectrum; see its ASSET-LICENSE | 95 | Identical, verified |
| Mezz-Estate audio driver 1.1.1b (driver.m1, 24 KB M-ROM) | Neo Geo sound Z80 | neogeo-mzs/Mezz-Estate-NeoGeo-Audio-Driver (release); MIT | 56 | Identical; not judged |

- **ROMDump:** load address $0000.
- **Mezz-Estate:** the YM2610 and 68000-link ports are named; it is not judged because there is no Neo Geo sound model.

## 6502 family

The NES lane has no real program in this list; it is tested on cartridges the tests build.

| Program | Platform | Source and licence | Functions | Result |
|---|---|---|---|---|
| Kibalchish (NTSC, PAL, PAL60) | Atari 2600 (4 KB) | ivanivorontsov-sudo/atari-kibalchish (build/); MIT | 16 each | Identical, verified (12 of 12 diverge) |
| Legendary Spear (NTSC, v1.1 release) | Atari 2600 (2 KB) | DChristianson/legendary-spear; MIT | 1 | Identical, verified |
| FlappyBoot (boot.bin) | Atari 2600 (4 KB) | cleak/FlappyBoot; Unlicense | In the test output | Identical, verified |
| Pipes 2600 (pipe2600.bin, F8, batari Basic) | Atari 2600 (8 KB) | albf/pipes-2600; MIT | 2 (one reset per bank) | Identical, verified |
| None yet | Atari 7800 | None found | — | Tested with synthetic A78 files built in the tests |
| Curse of the Lost Miner (culomin5200.a52, `bin/main.c.rom`, 16 KB, cc65 C) | Atari 5200 | 8bitworkshop/culomin5200; CC0-1.0 | 100 | Identical; 100 of 100 verified |
| brk, demo01, demo02, irq_test, raw (BLL demos, BS93 objects) | Atari Lynx | 42Bastian/new_bll (demos/); Apache-2.0 | 2, 3, 11, 2, 19 | Identical, verified |
| boing, fire, 256col, drawtest, mines2 (BLL demos, BS93 objects) | Atari Lynx | 42Bastian/new_bll (demos/); Apache-2.0 | 17, 22, 16, 14, 27 | Identical, verified |
| overlay.lnx (Overlay Test) | Atari Lynx | 42Bastian/new_bll (demos/overlay); Apache-2.0 | 16 | Identical, verified |
| new_bll.lnx (uBLL loader, 256 KB) | Atari Lynx | 42Bastian/new_bll (uBLL); Apache-2.0 | 1 | Identical, verified |
| loader.lnx (256 KB) | Atari Lynx | 42Bastian/new_bll; Apache-2.0 | 0 | Identical, as data |
| pce_mouse.pce (PCE Mouse Test, 6 banks, 512-byte header) | PC Engine | dshadoff/PCE_Mouse_Test (src/); MIT | 66 | Identical, verified (11 of 12 diverge) |
| BALL, GAMELIFE, MML, SAMPLE1 (demo projects, 3 banks, 512-byte header) | PC Engine | langel/pce-dev-kit (demo projects/); Unlicense | 25, 34, 24, 25 | Identical, verified (11 of 12 diverge in each) |
| gothicvania.sfc (512 KB), hello-world-region.sfc (256 KB) | Super Nintendo (LoROM, PVSnesLib C) | donth77/snes-homebrew (release v1.0.0); MIT | 80, 41 | Identical, verified (12 of 12 diverge in each) |
| The 65 example cartridges of OpenSNES 0.55.0 | Super Nintendo (OpenSNES C) | k0b3n4irb/opensnes (release v0.55.0, opensnes-examples zip); MIT | 2,220 in all | All 65 identical; 9 judged: 100 of 105 diverge |

- **Atari 2600, Legendary Spear:** the window is at $F800, mirrors folded.
- **Atari 2600, Pipes 2600:** bank-2 code is reached only through bank-switch trampolines, so most of it is data.
- **Atari 7800:** no program was found with a permissive licence and a published binary. Drone Patrol, Side Bounce and Black Forest state no
  licence; hotdog and cc7800 are GPL source only. The synthetic files are a 16 KB linear ROM and a 128 KB SuperGame: identical, judged.
- **Atari Lynx, the BLL demos:** 65SC02 instructions; Suzy and Mikey registers named. In overlay.lnx the first stage is decrypted and the
  loaders run to find the 3 segments they copy.
- **Atari Lynx, loader.lnx:** its loaders end in the boot ROM at $FE4A, which is not modelled.
- **OpenSNES:** aim_target ... world_sprites are 256 KB LoROM; hirom_demo is 512 KB HiROM; some use SuperFX, SA-1, DSP-1 or the Super Scope.
  In all 283,879 of 17,301,504 bytes are code. Coprocessor and SPC700 code is data.
- **OpenSNES, the 9 judged:** simple_sprite 19, controller 9, blocks 75, breakout 31, hirom_demo 24, mode7_racing 31, rpg 63, shmup 31 and
  hdma_wave 33 functions.

Not done: the Atari 5200's 40 KB banked cartridges are not modelled.

## 68000 machines

| Program | Platform | Source and licence | Functions | Result |
|---|---|---|---:|---|
| 2048 | Genesis | atamurad/sega-2048; MIT | 38 | Identical, verified |
| Retail Clerk '89 v1.0.1 | Genesis | huguesjohnson/RetailClerk89; see its LICENSE | 82 | Identical, verified |
| Refrain 0.0.2.43 (202-p1.p1, 1 MB P-ROM, GCC, words swapped) | Neo Geo | defalt45/refrain (builds/); GPL-3.0 | 13 | Identical, verified |
| DATlib demo (dev_p1.rom, 398 KB) | Neo Geo | kl3mousse/seafighter (include/DATlib/sample/DATdemo); GPL-3.0 | 11 | Identical, verified |
| minimalcd.iso (96 KB) | Sega CD | LukeUsher/ProjectCD (release minimal-cd); BSD-2-Clause | 5 | Identical, verified |
| bootsect.bin (32 KB system area) | Sega CD | LukeUsher/ProjectCD; BSD-2-Clause | 8 | Identical, verified |
| jag_ball.cof (4 KB) and jag_ball.j64 (1 MB) | Atari Jaguar | 42Bastian/JaguarDemos (jag_ball/); Unlicense | 20 each | Identical, verified (12 and 10 of 12 diverge) |
| yarc.cof (128 KB) and yarc.j64 (1 MB) | Atari Jaguar | 42Bastian/JaguarDemos (yarc/); Unlicense | 8 each | Identical, verified (8 and 7 of 8 diverge) |
| CDI_FROG (the game's CD-RTOS module, 20,642 bytes) | Philips CD-i (module) | gameblabla/superquartet-cdi (src/Disk/); MIT | 4 | Identical, verified (4 of 4 diverge) |

- **Refrain:** each function diverges when its first instruction changes. Most of the game is reached through function pointers
  (`JSR (A3)`), which flow does not follow: 5.4 KB of 1 MB is code.
- **minimalcd.iso:** a system area with the EUR security code, the IP that starts the sub CPU, and an SP with an empty jump table.
- **Atari Jaguar:** GPU code is data.
- **CDI_FROG:** built from the C and assembly in `src/`; `TRAP #0` system calls are named and logged.

Not done: the Jaguar's GPU and DSP RISC code stays data, and its 6 MB banked cartridges are not modelled.

## Other 8-bit and 16-bit consoles

| Program | Platform | Source and licence | Functions | Result |
|---|---|---|---|---|
| E-SRG 1.1.1 (e-srg-1.1.1e.bin, e-srg-1.1.1v.bin; 32 KB each) | Vectrex | emmulator/vectrex-e-srg (v1.1.1 release); GPL-3.0 | 45 each | Identical, verified (12 of 12 diverge in each) |
| bouncer6.bin, dt2.bin (tutorial cartridges) | Vectrex | JoakimLarsson/VectrexTutorial (bin/); GPL-3.0 | 7, 1 | Identical, verified (all judged diverge) |
| Four VUEngine demos (.vb, see below) | Virtual Boy | VUEngine release builds as downloaded to homebrew-samples/vb; MIT (checked when downloaded) | 167, 130, 121, 104 | Identical, verified (12 of 12 diverge in each) |
| spaceversus.rom (32 KB, three segments) | Intellivision | marcomarrero/SpaceVersus-IntyBASIC; MIT | 54 | Identical, verified (12 of 12 diverge) |
| asteroids-neo.ngp (26 KB) | Neo Geo Pocket Color | underscore42/ngpc-asteroids-neo; MIT | 60 | Identical, verified (12 of 12 diverge) |
| Hand-made test cartridges (in `tests/`) | Odyssey 2, Channel F | Written for the tests | 2, 2 | Identical, verified |
| None | WonderSwan, WonderSwan Color | None found | — | Tested with cartridges built in the tests |
| None | 3DO (Opera disc, AIF LaunchMe) | None found | — | Tested with discs and AIF executables built in the tests |

- **Vectrex, E-SRG:** BIOS calls and VIA registers named.
- **Virtual Boy:** Capitan Sevilla 3D Public Demo.vb (2 MB), SPONG Demo (2019-06-20).vb (2 MB), Flash.Cart.Test.Program.HyperBoy.vb (512 KB) and
  Multi Color Demo.vb (512 KB). VIP, VSU and hardware registers are named. The repository URLs are still to be filled in.
- **Intellivision:** the segment CRCs are the computed ones.
- **Neo Geo Pocket Color:** 4,434 instructions, none undecodable.
- **Odyssey 2, Channel F:** no open-source homebrew ROM for either console was found.
- **WonderSwan:** no program was found with a stated licence and a published binary. Wondersnake (tslanina/Retro-WonderSwanColor-Wondersnake,
  GPL-3.0) is source only and needs Borland TASM; the Wonderful toolchain's examples (CC0) ship no ROMs.
- **WonderSwan, tests:** the footer layout was checked against what Wondersnake's `com2ws` writes; the rebuilt source needs NASM.
- **3DO:** no program was found with a stated licence and a published binary. trapexit/3do-devkit states none; the ISOs of
  gameblabla/exp3DOsdk link the 3DO SDK's libraries, which are not under its MIT licence. The AIF header layout was checked against the first 384
  bytes of a published LaunchMe, read and not kept.

## MIPS consoles

### PlayStation (the ps1 lane)

58 programs, 6,107 functions, 100% verified by `corpus reach --judge`; every program rebuilds identical. Downloaded 2026-11-14:

- **JaCzekanski/ps1-tests:** MIT; `tests.zip` of release build-158, C++ built with GCC and PSn00bSDK.
- **PeterLemon/PSX:** no licence stated; hand-written MIPS assembly.

On a disc (2026-11-26): CPUADD.exe was put on a PlayStation disc as SLUS_000.01 with a SYSTEM.CNF that boots it, as a cooked `.iso`, a raw
mode 2 `.bin` and its `.cue`.

- `inspect` says "PlayStation disc, boots SLUS_000.01".
- `convert` of the `.cue` writes SLUS_000.01.s, the same source as CPUADD.exe's own.
- `check` of the `.bin` verifies 50 of 50.
- No PlayStation disc with published source was found, so the disc was made around a program that has one.

<details>
<summary>The 58 programs, with function counts (2 repositories, 25 table rows)</summary>

A name in brackets is the program's own subfolder.

PeterLemon/PSX (none stated):

| Folder | Programs and functions |
|---|---|
| CPUTest/CPU | CPUADD.exe (ADD) 50, CPUDIV.exe (DIV) 71, CPUMULT.exe (MULT) 71 |
| CPUTest/CPU/LOADSTORE | CPULW.exe (LW) 116 |
| - | Cube.exe 1 |
| CPUTest/GTE | GTEAVSZ.exe (AVSZ) 31, GTENCLIP.exe (NCLIP) 31 |
| Compress/LZ77 | LZ77Decode.exe 3 |
| Demo | PRINTGPU.exe (printgpu) 23, VBLANK.exe (vblank) 8 |

JaCzekanski/ps1-tests (MIT):

| Folder | Programs and functions |
|---|---|
| cdrom | disc-swap.exe 101, getloc.exe 129, terminal.exe 435, timing.exe 102 |
| cpu | access-time.exe 88, code-in-io.exe 107, cop.exe 92, io-access-bitwidth.exe 178 |
| dma | chain-looping.exe 87, chopping.exe 88, dpcr.exe 103, otc-test.exe 145 |
| gpu | animated-triangle.exe 114, bandwidth.exe 94, benchmark.exe 309, clipping.exe 74, clut-cache.exe 86, gp0-e1.exe 94 |
| gpu | lines.exe 71, mask-bit.exe 87, quad.exe 69, rectangles.exe 75, texture-flip.exe 71, texture-overflow.exe 72 |
| gpu | transparency.exe 69, triangle.exe 68, uv-interpolation.exe 71, version-detect.exe 65, vram-to-vram-overlap.exe 280 |
| - | gte-fuzz.exe 305, timer-dump.exe 76, timers.exe 89 |
| gte | test-all.exe 203 |
| input | pad.exe 64 |
| mdec | 4bit.exe 88, 8bit.exe 88, frame-15bit-dma.exe (frame) 85, frame-15bit.exe (frame) 86, frame-24bit-dma.exe (frame) 85 |
| mdec | frame-24bit.exe (frame) 86, movie-15bit.exe (movie) 90, movie-24bit.exe (movie) 90, step-by-step-log.exe 95 |
| spu | memory-transfer.exe 188, ram-sandbox.exe 125, stereo.exe 72, test.exe 69, toolbox.exe 294 |

</details>

### Nintendo 64 (the n64 lane)

79 ROMs, 8,114 functions: 78 ROMs of PeterLemon/N64 (4,669 functions) and sblobber64. Downloaded 2026-11-15:

- **PeterLemon/N64:** Unlicense; hand-written R4300i assembly, 1 MB programs under the CIC-NUS-6102 boot code; 78 of the repository's 408 ROMs,
  taken across its groups.
- **vrgl117-games/sblobber64:** MIT; a libdragon game in C built with GCC, release `n64brew-jam-1`.

`engine.machine_n64.homebrew` runs every function of original and rebuild from two states, and the whole program from its entry for three
million instructions. Since 2026-11-26:

- A function that starts the RSP has its microcode run to its BREAK.
- Each display list handed to the RDP is compared as commands. The RDP is not run, so there are no pixels.
- RSP DCT FastDCTBlockDecode runs and still rebuilds identical; RDP AlphaCompare: 3,696 RDP commands read; the microcode of the three RSP DCT
  ROMs reads back word for word.

| Programs | Source | Functions | Result |
|---|---|---:|---|
| CPUTest/CPU: 22 ROMs | PeterLemon/N64 (CPUTest/CPU) | 2,600 | Identical, verified |
| CPUTest/CP1: 12 ROMs | PeterLemon/N64 (CPUTest/CP1) | 1,294 | Identical, verified |
| CPUTest/CP0 (2), CPUTest/Exceptions (8: Compare, Syscall, TLB) | PeterLemon/N64 (CPUTest) | 113, 383 | Identical, verified |
| HelloWorld (4), FrameBuffer (2), SetScreen NTSC / PAL, Initialize, Input (3), Interrupt (3) | PeterLemon/N64 | 1 to 6 each | Identical, verified |
| Compress: HUFFMAN (3), LZ77 (3) | PeterLemon/N64 (Compress) | 2 to 3 each | Identical, verified |
| RCP (2), RDP (AlphaCompare, AlphaCoverage, RDPModeInput), RDRAMTest, RSP DCT (3), CP1 Fractal (4) | PeterLemon/N64 | 1 to 169 each | Identical, verified |
| sblobber64.z64 (5.8 MB; code ends before the first megabyte) | vrgl117-games/sblobber64 | 3,445 | Identical, verified |

- **CPUTest/CPU ROMs:** ADDU, DADD, DDIV, DIV, DMULT, DSUB, DSLL32, DSRA, DSRAV, DSRL32, SLL, SRA, SRL, LB, LH, LW, SD, SW, MULTU, OR, SUB, TIMINGNTSC ...
- **CPUTest/CP1 ROMs:** ABS, ADD, CEIL, CVT, DIV, FLOOR, MUL, NEG, ROUND, SQRT, SUB, TRUNC.
- **sblobber64:** from its entry it runs three million instructions of libdragon's start-up (stack from the memory size the boot code leaves,
  code copied from the cartridge, PI DMA of its data, PI_STATUS polled).
- **Checksums:** every ROM's header checksums are those the CIC-NUS-6102 algorithm computes
  (`formats.n64.the_checksums_of_real_roms_are_the_ones_the_boot_code_computes`).

### PlayStation 2 and PSP (the ps2 and psp lanes)

Downloaded 2026-11-15. The first 150 functions of each (or `CB_PS2_PSP_FUNCTIONS`) are run in original and rebuild
(`cb_tests --filter machine_ps2.homebrew`, `machine_psp.homebrew`).

The ps2-packer builds of Open PS2 Loader and wLaunchELF (AFL-3.0, AFL-2.0) are not listed: a packed ELF is a decompression stub and a
compressed payload, so nothing of the program is code to read.

| Program | Platform | Source and licence | Functions | Result |
|---|---|---|---|---|
| NTPS2-UNC.ELF (NTP client, 2.1 MB, symbols) | PS2 | ShyavanS/NTPS2 (v1.2.1); GPL-3.0 | 1,033 | Identical; 300 of 300 runs equal |
| quake.elf (Quake port, 1.4 MB) | PS2 | glampert/quake-ps2 (v1.1.0); GPL-2.0 | 2,783 | Identical; first 129 functions equal |
| ee_core.elf (neutrino's EE core, 25 KB) | PS2 | rickgaiser/neutrino (v1.8.0); AFL-3.0 | 124 | Identical; 248 of 248 equal |
| The nine unencrypted PRX files of psplink (see below) | PSP | pspdev/psplinkusb (v3.2.1); BSD-3-Clause | 556, 86, 81, 53, 39, 15, 13, 14, 6 | Identical; every run equal |
| EBOOT.PBP (psplink) | PSP | pspdev/psplinkusb (v3.2.1); BSD-3-Clause | 322 | Identical (the whole package); 120 of 120 equal |
| EBOOT.PBP (llama2psp 1.0) | PSP | sixf0ur/llama2psp; MIT | 528 | Identical; 120 of 120 equal |
| EBOOT.PBP (DOSBox 0.72 for the PSP, 3 MB) | PSP | PSP-Archive/dosbox_psp (0.72-psp-0.0.5); GPL-2.0 | Not finished | Skipped unless `CB_PS2_PSP_ALL` is set |

- **psplink PRX files:** psplink.prx, usbhostfs.prx, usbgdb.prx, remotejoy.prx, debugmenu.prx, scrkprintf.prx, siokprintf.prx, usbkprintf.prx and
  psplink_user.prx. Imports are named by NID.
- **DOSBox for the PSP:** the writer's analysis of this stripped module takes over 25 minutes (the function search re-reads every
  pointer-like word).

## ARM consoles

### Game Boy Advance (the gba lane)

41 programs, 4,075 functions (the starts the writer found, ARM and Thumb), 100% verified by `corpus reach --judge --per-platform 100`; every
program rebuilds identical. Written with the ARM and Thumb assembler. Downloaded 2026-11-15:

- **jsmolka/gba-tests:** MIT; hand-written ARM and Thumb conformance suites.
- **nba-emu/hw-test:** BSD-3-Clause; hardware tests.
- **ZeroDayArcade/Pong-Homebrew-GBA:** MIT; C.
- **djedditt/gba-rumble-example:** MIT; C.
- **HorstBaerbel/GBA-mem:** MIT; C, a memory test.

<details>
<summary>The 41 programs, with function counts (5 repositories)</summary>

HorstBaerbel/GBA-mem (MIT):

| Folder | Programs and functions |
|---|---|
| - | MemTestGBA.gba 37 |

ZeroDayArcade/Pong-Homebrew-GBA (MIT):

| Folder | Programs and functions |
|---|---|
| - | Pong-Homebrew-GBA.gba 45 |

nba-emu/hw-test (BSD-3-Clause):

| Folder | Programs and functions |
|---|---|
| archive | archive-irq-cancel-irq-ie-cancel-irq-ie.gba 176, archive-irq-cancel-irq-if-cancel-irq-if.gba 176 |
| archive | archive-irq-cancel-irq-ime-cancel-irq-ime.gba 176, archive-ppu-basic-timing-basic-timing.gba 177 |
| archive | archive-ppu-exact-timing-exact-timing.gba 170, archive-ppu-mode2-mode2.gba 14 |
| archive | archive-ppu-mode3-mode3.gba 14, archive-ppu-mode4-mode4.gba 14 |
| - | bus-128kb-boundary-128kb-boundary.gba 252, dma-burst-into-tears-burst-into-tears.gba 253 |
| - | dma-force-nseq-access-force-nseq-access.gba 257, dma-latch-latch.gba 256 |
| - | dma-start-delay-start-delay.gba 253, haltcnt-haltcnt.gba 183, irq-irq-delay-irq-delay.gba 183 |
| - | ppu-bgpd-bgpd.gba 15, ppu-bgx-bgx.gba 15, ppu-dispcnt-latch-dispcnt-latch.gba 103, ppu-greenswap-greenswap.gba 22 |
| - | ppu-ram-access-timing-ram-access-timing.gba 187, ppu-sprite-hmosaic-sprite-hmosaic.gba 24 |
| - | ppu-status-irq-dma-status-irq-dma.gba 193, ppu-vram-mirror-vram-mirror.gba 171 |
| - | timer-reload-reload.gba 163, timer-start-stop-start-stop.gba 172 |

jsmolka/gba-tests (MIT):

| Folder | Programs and functions |
|---|---|
| - | arm-arm.gba 11, bios-bios.gba 7, memory-memory.gba 7, nes-nes.gba 2, ppu-hello.gba 7, ppu-shades.gba 2, ppu-stripes.gba 2 |
| - | save-flash128.gba 7, save-flash64.gba 7, save-none.gba 7, save-sram.gba 7, thumb-thumb.gba 10, unsafe-unsafe.gba 8 |

djedditt/gba-rumble-example (MIT):

| Folder | Programs and functions |
|---|---|
| - | gba-rumble-example.gba 290 |

</details>

### Nintendo DS (the nds lane)

Downloaded 2026-11-15 from the authors' release pages. Both processors are written as one source. Every function is run in its own
processor's interpreter in original and rebuild (`cb_tests --filter machine_nds.homebrew`).

| Program | Source and licence | Functions | Result |
|---|---|---|---|
| DinoDS.nds | BotRandomness/DinoDS v1.0.0 (C, libnds); MIT | 794 (ARM9 585, ARM7 209; 753 Thumb) | Identical; 3,176 of 3,176 runs (4 states) the same |
| dldi_benchmark_blocksds.nds | asiekierka/dldi-driver-benchmark v0.4.3 (BlocksDS); MIT | Not recorded | Run did not finish in the session: not verified |
| dldi_benchmark_dkA.nds | asiekierka/dldi-driver-benchmark v0.4.3 (devkitARM); MIT | Not recorded | Run did not finish in the session: not verified |
| ButtonBoot.nds | FlameKat53/ButtonBoot v3.0.0; MIT | — | Refused: its header has no DS logo checksum |

- **DinoDS runs:** 1,692 return, 906 reach the step limit, 526 stop at a bus error (hardware not modelled), and 52 stop at bytes that are
  no instruction.
- **ButtonBoot:** the checksum ($CF56 at $15C) is missing, so it is not read as a DS ROM.

### Nintendo 3DS (the n3ds lane)

Binaries only, in `homebrew-samples/3ds/`. The first 400 functions are run in original and rebuild
(`cb_tests --filter machine_n3ds.homebrew`). `corpus reach --judge` on the folder: 14,249 functions of the three `.3dsx` files, all verified.

| Program | Source and licence | Functions | Result |
|---|---|---:|---|
| FBI.3dsx (1.2 MB) | Steveice10/FBI (2.6.1); MIT | 4,221 | Identical (21 s); 800 of 800 runs equal |
| Anemone3DS.3dsx (1.7 MB) | astronautlevel2/Anemone3DS (v3.0.1); GPL-3.0 | 4,399 | Identical (32 s); 800 of 800 equal |
| Anemone3DS.elf (5.3 MB, with debug information) | astronautlevel2/Anemone3DS (v3.0.1); GPL-3.0 | 3,686 | Identical (57 s); 800 of 800 equal |
| Universal-Updater.3dsx (3 MB) | Universal-Team/Universal-Updater (v3.4.1); GPL-3.0 | 5,629 | Identical (136 s); 800 of 800 equal |

### PlayStation Vita (the vita lane)

SELF files with unencrypted, zlib-compressed segments from VitaSDK's tools, in `homebrew-samples/vita/`. The first 400 functions are run
in original and rebuild (`cb_tests --filter machine_vita.homebrew`).

| Program | Source and licence | Functions | Result |
|---|---|---:|---|
| eboot_safe.bin (lpp-vita, 3.7 MB, fixed-address SELF) | Rinnegatamante/lpp-vita; GPL-3.0 | 84 | Identical; 168 of 168 runs equal |
| eboot.bin of VitaShell.vpk (1.8 MB, relocatable) | TheOfficialFloW/VitaShell; GPL-3.0 | 439 | Identical; 800 of 800 equal |

- Only functions flow reaches by calls are found (callbacks and functions called through pointers are data for now).
- Many runs end at a 32-bit Thumb-2 instruction the interpreter does not run (ldrd, strd, pld, tbb, NEON).

### Nintendo Switch (the switch lane)

GitHub releases, in `homebrew-samples/switch/`. The first 300 functions are run in original and rebuild
(`cb_tests --filter machine_switch.homebrew`); `corpus reach --judge` verifies them all.

| Program | Source and licence | Functions | Result |
|---|---|---:|---|
| ftpd-classic.nro (v3.2.1, 519 KB) | https://github.com/mtheall/ftpd; GPL-3.0 | 956 | Identical; 956 verified; 600 of 600 runs equal |
| ftpd.nro (v3.2.1, 1.5 MB) | https://github.com/mtheall/ftpd; GPL-3.0 | 2,357 | Identical; 2,357 verified; 600 of 600 equal |
| NX-Shell.nro (4.01, 8.4 MB) | https://github.com/joel16/NX-Shell; GPL-2.0 | 14,580 | Identical (36 s); 14,580 verified; 600 of 600 equal |

- Only what flow reaches is code (calls, branches, relocation targets, stretches that begin with a function prologue); jump tables are not
  followed.
- Most sampled runs end at a data abort, because a function is called with made-up pointers.

## SuperH and PowerPC consoles

### Sega 32X and Saturn (the sega32x and saturn lanes)

Downloaded 2026-11-15. `corpus reach --judge`: 3 programs, 1,460 functions, 100% verified. A copy with each of 12 functions' first
instruction changed diverges in the SH-2 interpreter (`source.sega32x.homebrew`, `source.saturn.homebrew`).

| Program | Platform | Source and licence | Functions | Result |
|---|---|---|---|---|
| 240p Test Suite 1.0 (`240pSuite_32X_1.0.32x`, 1.9 MB; GCC SH-2 code) | Sega 32X | Dasutin/32X240pTestSuite (release v1.0); GPL-2.0 | 85 SH-2 + 4 68000 | Identical, verified (12 of 12 diverge) |
| RoQ Player 2.0 (`roq32X.32x`, 3.5 MB; hand-written SH-2 assembly) | Sega 32X | viciious/roq32x; MIT | 63 SH-2 + 4 68000 | Identical, verified (11 of 12 diverge) |
| Save Game Copier 3.7.1, 3.7.0, 3.6.18 (`game.iso`, 824 KB; Jo Engine, GCC) | Sega Saturn | slinga-homebrew/Save-Game-Copier (releases); GPL-3.0 | 1,304 / 1,304 / 1,222 | Identical, verified (11 of 12 diverge in each) |

- **240p Test Suite:** the SH-2 program is 126,704 bytes at ROM offset $1BE4B0, 9.5 KB of it code.
- **Save Game Copier:** IP.BIN is 6,144 bytes; the first program, 0.BIN, is 203,856 bytes at $06004000, 94 KB of it code.

Not done: no other open-source Saturn or 32X program with a published binary and a permissive licence was found (Jo Engine's samples and
libyaul's examples are source only; building them needs a downloaded toolchain).

### Sega Dreamcast (the dreamcast lane)

| Program | Source and licence | Functions | Result |
|---|---|---:|---|
| openMenu 1.3.0 (`1ST_READ.BIN`, 311,220 bytes; KallistiOS, GCC SH-4 with FPU) | sbstnc/openmenu (release v1.3.0); BSD-3-Clause | 1,497 | Identical; 9 of 12 diverge |

The release ships `1ST_READ.BIN` without a disc, so `source.dreamcast.homebrew` puts it in a disc of its own (the test IP.BIN of
`source/dreamcast_test_programs.hpp`, program at $8C010000).

Not done: no open-source program shipped as `.cdi` or `.gdi` with a permissive licence was found. Those and a scrambled `1ST_READ.BIN`
are tested on discs the tests build, and `corpus reach --judge` was not run on a real disc.

### GameCube, Wii and Wii U (the gamecube, wii and wiiu lanes)

GitHub releases, downloaded 2026-11-15, in `homebrew-samples/{gamecube,wii,wiiu}/`. "Runs equal" counts the first 60 functions, each
from two states. Larger programs run only with `CB_GEKKO_ALL=1`.

| Program | Console | Source and licence | Functions | Result |
|---|---|---|---|---|
| Wii-donut.c (`Wii-donut.c-gc.dol`, r9) | GameCube | AndrewPiroli/Wii-donut.c; Unlicense | 385 | Identical, verified |
| BEANZ GameCube Monitor v1.1 (`.dol` and `.elf` with symbols) | GameCube | nxs8739/BEANZ-GameCube-Monitor; MIT | 354 each | Both identical, verified |
| SuDokuL v1.5 (gamecube) | GameCube | Mode8fx/SuDokuL; MIT | 4,703 | Identical, verified |
| GCMM-EX v1.0.1 (`gcmm_ex_GC.dol`, `.elf`), gcradio v3.2.0 (`.dol`, `-gui.dol`), cubemenu v0.3.0 | GameCube | alexishida/gcmm-ex, RyoSaeba89/gcradio, hudsonbrendon/cubemenu; MIT | Not counted | Larger; not in the unit test |
| Wii-donut.c (Wii `boot.dol`, r9) | Wii | AndrewPiroli/Wii-donut.c; Unlicense | 738 | Identical, verified |
| doodle-jump-wii v1.0.0 (`doodle-wii.dol`) | Wii | TechAlberto/doodle-jump-wii; MIT | 838 | Identical, verified |
| Scuffedcraft 0.0.1 (`.dol`, `.elf`), GCMM-EX (Wii build), SuDokuL v1.5 (wii) | Wii | pnyaa/Scuffedcraft, alexishida/gcmm-ex, Mode8fx/SuDokuL; MIT | Not counted | Larger; not in the unit test |
| MultiDRCSpaceDemo v0.1 (`.rpx`, compressed sections) | Wii U | GaryOderNichts/MultiDRCSpaceDemo; MIT | 1,979 | Identical (the decompressed file), verified |
| gamepadtopro 1.1.1 (`.wps`, a plugin: an RPL) | Wii U | capitalistspz/gamepadtopro; MIT | 488 | Identical (decompressed), verified |
| SuDokuL v1.5 (wiiu `.rpx`) | Wii U | Mode8fx/SuDokuL; MIT | Not counted | Larger; not in the unit test |

### PlayStation 3 (the ps3 lane)

No open-source PS3 binary with readable segments was found. Nothing is claimed for real programs yet.

- The releases looked at (bucanero/ps3loadx v1.1 `EBOOT.BIN`, MIT; jjolano/openps3ftp `openps3ftp.sprx`, GPL-3.0) are SELF files whose
  segments are compressed and encrypted, which CodeBreaker refuses (it does not decrypt). Projects that publish PSL1GHT output publish it
  signed.
- The lane is proved on PowerPC64 ELF files that `engine/machine_ps3_test` builds word by word: they rebuild identical, a descriptor finds its
  function, an unedited copy judges equal and an edited one diverges.
- A plain `.elf` from PSL1GHT's `make`, or an unencrypted SELF, put in `homebrew-samples/ps3/` is taken by the same writer and lane.

## x86-64 consoles

PlayStation 4, PlayStation 5 and Xbox One / Series (the ps4, ps5 and xboxone lanes). GitHub releases, binaries only, in
`homebrew-samples/{ps4,ps5,xboxone}/`. Each is written as NASM source and built again with NASM; functions are run in Unicorn's x86-64
engine in the original and in a copy with its first byte turned over (`cb_tests --filter engine.x64.homebrew`).

No retail game, firmware, key or decrypted file is used: encrypted formats are recognised and refused.

| Program | Console | Source and licence | Functions | Result |
|---|---|---|---:|---|
| hello_world.elf (OpenOrbis sample, 1.7 MB, named imports) | PS4 | OpenOrbis/OpenOrbis-PS4-Toolchain (release v0.5.3, samples-elf-llvm-18); GPL-3.0 | 4,916 | Identical; 10 judged agree, 8 diverge |
| hello_world-eboot.bin (the same through `create-fself`, 1.2 MB) | PS4 | OpenOrbis/create-fself (built from source) over the sample above; GPL-3.0 | 2,949 | Identical (the ELF the SELF holds); 10 judged, 8 diverge |
| ftpsrv-ps4.elf (v0.22, 147 KB payload) | PS4 | ps5-payload-dev/ftpsrv; GPL-3.0 | 185 | Identical; 10 judged, 10 diverge |
| ftpsrv-ps5.elf (v0.22, 192 KB payload) | PS5 | ps5-payload-dev/ftpsrv; GPL-3.0 | 488 | Identical; 10 judged, 9 diverge |
| klogsrv-ps5.elf (v0.9, 136 KB payload) | PS5 | ps5-payload-dev/klogsrv; GPL-3.0 | 387 | Identical; 10 judged, 9 diverge |
| elfldr-ps5.elf (v0.27, 395 KB payload) | PS5 | ps5-payload-dev/elfldr; GPL-3.0 | 78 | Identical; 10 judged, 10 diverge |
| moonlight-xbox-dx.exe (3.2 MB PE32+, from the x64 package of moonlight-xbox-dx_1.19.0.0_x64.msixbundle) | Xbox One / Series | TheElixZammuto/moonlight-xbox (release 1.19.0); GPL-3.0 | 8,771 | Identical (1 min 40 s); 10 judged, 8 diverge |
| brotlidec.dll (51 KB PE32+, from the same package) | Xbox One / Series | TheElixZammuto/moonlight-xbox (package; Brotli is MIT); GPL-3.0 package, MIT library | 140 | Identical; 10 judged, 10 diverge |

- **hello_world-eboot.bin:** OpenOrbis's `create-fself` puts the imports by NID in a fake SELF.
- **Judging a folder:** `codebreaker corpus reach FOLDER --judge` over the same files (`--max-size 20000` for the 13 MB package): every
  function is identical by construction; the judge runs the copy with its first byte turned over only to show it can see a change.
- **Counts:** PS4: 12,029 functions of five programs and OELFs in `ps4/fself`, 185 of ftpsrv-ps4; PS5: 953 of three payloads; Xbox One /
  Series: 8,771 of the package's executable, 1 min 16 s.
- **Console by file name:** a plain payload ELF does not say which console it is for (one ELF serves both), so the console is told by the
  file name; both lanes are the same model.
- **Fake SELFs:** made with OpenOrbis's own `create-fself`; no signed or retail SELF is read.
- **Code:** only what flow reaches is code; vtables are `db` rows, not labels.

## Windows and DOS

### Windows 95 corpus

The Windows 95 files are the user's own and kept outside the repository. What is rebuilt, how far each part is checked and what
stays assembly are in [Windows 95](../windows95/README.md).

- **The 15 MINI.CAB modules** (KRNL386, USER, GDI ...): rebuilt, boot to Setup's License page (2026-12-24, 4.0.0).
- **All 22 with Setup's seven programs:** installed Windows to the desktop (2026-12-23, one run, before 4.0.0's final build).
- **Drivers:** all 222 re-assemble byte for byte (audit of 2026-11-27). VMM32.VXD, DOSMGR, IFSMGR, SHELL, VDMAD, VFAT, VMPOLL, VPICD,
  VTD, VTDAPI and VXDLDR, rebuilt, boot an installed Windows 95 to the desktop (2026-10-28); DRVSPACX and VDHCP were rebuilt too but
  not loaded on that machine. The other 209 never booted rebuilt.

### Windows 1.01

The user's own copy. Its boot modules and applications (WRITE, CARDFILE, CALENDAR, NOTEPAD, CLOCK and more) rebuild from C or from
their instructions and boot or run as the originals (release 3.1.0, 2026-12-10).

### Open-source C (ground truth for the C lanes)

Compiled with OpenWatcom and taken back to C by the open-source benchmark, their own source the answer: cJSON, zlib, sds, tiny-AES-c,
inih, Lua, miniz.

### Windows NT 4.0

The Intel files of the Workstation CD (build 1381), the user's own, kept outside the repository. Function names come from Microsoft's `.DBG` symbol files, which CodeBreaker reads.

- **All 1,357 programs, DLLs and drivers** convert and are rebuilt byte for byte (2026-12-30). That is the rebuilt assembly; the C is checked program by program:
- **58 keyboard layouts (`KBD*.DLL`)**, compiled from their C with Visual C++ 4.0, hold the original's data.
- **WSHNETBS.DLL, USERINIT.EXE and SPOOLSS.DLL**, compiled from their C with Visual C++ 4.0, answer as the originals do, function by function, in a program that stands in for Windows
  (SPOOLSS: 16,440 questions to 274 functions; two C runtime helpers cannot be asked that way).
- **Running in Windows NT 4.0 itself**, in a virtual machine, in place of Microsoft's (2027-01-01): the US keyboard layout, Solitaire, Winver, Character Map and Task Manager, each compiled from
  its C. Task Manager shows the same numbers as the original beside it.

### Windows x64 (64-bit PE32+)

Programs from Windows 11's `System32` (build 26300), read in place and never copied into the repository.

As NASM source (2026-11-26, `codebreaker convert FILE --asm`), assembled again by x86asm, every one rebuilds identical. The functions are
those flow reaches from the entry, the exports and `.pdata`.

| Program | Functions | Time |
|---|---:|---:|
| notepad.exe | 466 | 8 s |
| calc.exe | 31 | 1 s |
| cmd.exe | 883 | 9 s |
| kernel32.dll | 3,233 | 26 s |
| user32.dll | Not counted | 39 s |
| ntdll.dll | 6,313 | 2 min 13 s |

As C, built with Visual C++ x64 and judged by the win64 lane (`codebreaker check`, 2026-11-26 and 2026-11-27):

1. The Microsoft runtime's functions are identified by x64 signatures (Visual C++ 14.16 to 14.51, the Universal CRT) and left to the original.
2. Every other function is decompiled, compiled on its own with Visual C++ 14.51's `cl`, and linked into one DLL beside the original.
3. It is run beside the original's in Unicorn's x64, one function at a time.

Weak means equivalent with a limit (low coverage, a stand-in callee, or only ever faulting alike). Latest results (2026-11-27,
lane revision 8, still the current revision; calc.exe was last run at revision 6):

| Program | Functions | Runtime library | Verified | Weak | Unverified | Does not compile | No source |
|---|---:|---:|---:|---:|---:|---:|---:|
| notepad.exe | 386 | 24 | 166 | 77 | 122 | 0 | 13 |
| cmd.exe | 665 | 23 | 249 | 174 | 200 | 0 | 20 |
| kernel32.dll | 2,414 | 4 | 750 | 383 | 1,255 | 0 | 22 |
| user32.dll | 3,033 | 7 | 1,166 | 1,186 | 598 | 0 | 76 |
| ntdll.dll | 4,355 | 23 | 1,216 | 2,344 | 751 | 15 | 6 |
| calc.exe | 22 | 4 | 5 | 5 | 5 | 2 | 1 |

- **Teeth** (`check --teeth`, deliberately broken functions the judge caught; last measured at revision 7): notepad 110 of 139 (79%;
  86 of 105 verified, 24 of 34 weak), cmd 79 of 118 (67%; 61 of 86, 18 of 32).
- ntdll's 509 system-call stubs are written as what they do, and all 509 verify.
- **Still not compiling in ntdll:** SSE4.2 and AVX string routines (pcmpistri, pshuflw, vpcmpeq*_avx2, an AVX-512 move: 10),
  KiUserApcDispatcher (it moves the stack pointer), two unnamed fields of an indexed cast, two structures compared or cast as numbers,
  and a 16-byte value shifted as one.

As C++, its classes from run-time type information (2026-11-26): `symbols/cpp_classes` reads Visual C++'s x64 RTTI and virtual function
tables.

- The program's own classes are declared with their virtual functions in table order and their data members where methods read them through
  `this`.
- Methods are compiled as C++ (`/TP`), the other functions stay C, and the win64 lane judges both.
- `decompile` writes such a program as one `.cpp` file.

| Program | Functions | Classes | Methods | Methods verified |
|---|---:|---:|---:|---|
| shapes.exe (test program, `subsystems/Symbols/tests/testdata/x64_classes`) | 46 | 5 | 20 | 18 |
| SecurityHealthHost.exe (130 KB) | 295 | 6 | 13 | 10 (8, 2 weak) |

| Program | Verified | Weak | Unverified | Does not compile |
|---|---:|---:|---:|---:|
| shapes.exe | 14 | 21 | 4 | 0 |
| SecurityHealthHost.exe | 131 | 75 | 60 | 24 |

No source: 2 functions in shapes.exe and 7 in SecurityHealthHost.exe.

SecurityHealthHost's classes: CClassFactory, CSurrogate (each on WRL's RuntimeClass, which is not declared), IRefCounted, ILockable,
CommonUtil::CHResultException and CError. Of its 13 methods one diverges (deps-differ) and two do not compile (one a decompiler error its
C has too, one a pointer conversion C allows and C++ does not).

A retail game (2026-11-29, `convert`):

| Program | Result |
|---|---|
| SeaOfThieves.exe (the launcher, 3,975,920 bytes, Visual C++ x64) | 6,009 functions judged in the win64 lane |
| SoTGame.exe (the game, 62,503,240 bytes) | Refused in 0 s: its code is packed |

- **The launcher:** from the 3.0.0 notes, 1,119 verified, 3,168 weak, 1,217 unverified, 67 do not compile. It comes back as C++, which has
  been compiled but never linked or run; some functions are missing ([C++ output](cpp-output.md#limits)).
- **The game:** it starts in an 11 MB `.boot` loader (an aPLib-style depacker), and its 116 MB code section holds 35 MB of 7.98-bit-entropy
  bytes on disk. `convert --asm` rebuilds the file identical (362 s), but flow finds only the loader's 448 functions (11,839 bytes of code).

### Packed Windows programs (UPX)

Unpacked by `codebreaker extract FILE --unpack`, which `convert` does first (2026-11-29). The bar is UPX's own unpacker: the program
that comes back is `upx -d`'s, byte for byte.

| Program | Packed as | Result |
|---|---|---|
| Elgato Game Capture HD's uninstall.exe (542,612 bytes) | win32/pe, NRV2E (method 8), filter 0x26 (cto 0x02) | Identical to `upx -d` |

- It is the only UPX-packed program found in 70,566 executables.
- The result is the 36,352-byte program, then its 517,524-byte installer data as it was.
- `convert` (63 s): unpacked, its 84 functions as C (seven files and a header), and its NASM source, which rebuilds the unpacked program
  identical.

### UEFI firmware

`inspect`, `list` and `extract` (2027-01-01). None of it is in the repository; the tests use firmware made for them.

| Image | What is in it | Result |
|---|---|---|
| ASRock B850I Lightning WiFi, version 4.70 (32 MB, AMI Aptio, AMD) | 12 volumes, 1,108 files, 688 programs (531 different), 32 settings, 14 directories of the security processor | All read in 1 second, nothing damaged |
| QEMU's EDK2 images for x86, x64, ARM, ARM64, RISC-V and LoongArch (12 files) | 1 to 4 volumes, up to 141 programs each | All read, nothing damaged |
| QEMU's UEFI option ROMs (8 files, EFI compression) | One network driver each | All unpacked |

- 372 programs of the ASRock image were compared with what a separate unpacker written for the check takes out: the same bytes.
- Intel's flash regions, update capsules, the x86 filter and EDK2's settings store were only tried on data made for the tests.

### Dell BIOS updates

`inspect`, `extract` and `convert` on a BIOS update as Dell offers it for download (2026-12-31). The file is Dell's own, so it is not in the
repository; the tests use one made for them.

| Program | What is in it | Result |
|---|---|---|
| D3000A03.EXE (Dimension 3000, version A03, 550,783 bytes) | The Windows updater and a 448 KB BIOS in 25 blocks: 3 option ROMs and 8 pictures among them | All unpacked; 5 programs converted in 4.5 minutes |

| Part | Functions as C | Assembly source |
|---|---:|---|
| Main BIOS (segment F000h, a Phoenix ROM BIOS PLUS) | 491 of 494 | Identical |
| Option ROM 03 (Intel's video BIOS) | 483 of 484 | Identical |
| Option ROM 08 (Intel's network boot) | 491 of 511 | Identical |
| Option ROM 16 | 48 of 49 | Identical |

- The C was not compiled or judged. "Identical" is the part as `extract` writes it, a DOS program made around the code so that it can be read.
- The other blocks (setup screens, diagnostics, tables) are unpacked but not decompiled. The code that starts the computer, at the end of
  the chip, is in `bios.rom` as it is.
- `build` on the extracted folder (2027-01-01) writes the 448 KB chip image again, byte for byte. With seven parts changed and one added, the BIOS's own
  unpacking routine reads all 23 packed parts back correctly, and its Setup program runs from the image with new settings. That was tried in a
  small emulator of parts of the computer, not on a Dimension 3000.

### Picasso PC

A 64-bit operating system for PCs in the manner of the Apple IIGS, from its live disc (PicassoPC.iso, 2026-12-24; tried 2027-01-01). Its EFI loader and its
kernel have no exception table, and its system volume is HFS Plus behind 9 KB of boot code.

| Program | Functions as C | Verified | Weak | Unverified | Does not compile | No source |
|---|---:|---:|---:|---:|---:|---:|
| KERNEL.X64 (480,256 bytes) | 271 | 84 | 138 | 24 | 21 | 4 |
| BOOTX64.EFI (8,704 bytes) | 2 | 0 | 1 | 0 | 1 | 0 |

- `convert --asm` rebuilds both byte for byte.
- Its programs are in a format of its own (OMF 3.0, code for several processors in one file), which CodeBreaker does not read. Taken out by a script and put in
  a PE file each, the 32-bit x86 code of all 35 programs that have it came back as C and as assembly source that rebuilds that PE file byte for byte.
- The 64-bit code of 40 of its programs came back in the language each was written in: 34 as C with a header and its system calls as assembly, and the tools as816, c816,
  dis816, ld816, lib816 and omfdump as C++. Of their 6,610 functions, 1,521 are verified, 3,441 weak, 1,110 unverified, 492 do not compile and 46 have no source. 14 of the 40,
  the six C++ tools among them, compile whole with Visual C++; in the others, functions that use 128-bit vectors do not.
- Nine of those programs were checked again on 2027-01-02, after what the unverified ones had shown was repaired (verified, weak, unverified, does not compile, of all): as816 170, 57, 4, 1
  of 232; ld816 196, 64, 4, 2 of 267 (one has no source); dis816 78, 12, 2, 0 of 92; lib816 94, 33, 1, 1 of 129; omfdump 95, 16, 2, 0 of 113; echod 55, 8, 0, 0 of 63; pcsound 67, 10, 1, 0
  of 78; classic 54, 6, 0, 0 of 60; clock 173, 59, 0, 0 of 233 (one has no source). The other programs, and the two written in Rust, have the numbers of 2027-01-01 here.
- PicassoOffice was written in Rust: 3,619 of its 3,743 functions came back as Rust, in 117 files at the paths its panics name (`crates/calc/src/parser.rs`), which `rustc` takes
  without an error. So was PicassoWeb (16 MB, no exception table): 12,538 of 12,896 functions, in 639 files, which `rustc` takes without an error either. That the Rust does what
  the original does has not been tested. What is judged is the decompiler's C of each function: of PicassoOffice's 3,771, 189 are verified, 2,184 weak, 681 unverified, 651 do not
  compile and 66 have no source; of PicassoWeb's 13,745, 172 are verified, 8,296 weak, 1,979 unverified, 2,208 do not compile and 1,090 have no source.

## Xbox 360 titles

The titles, what each did and what it needed are in [Xbox 360 games](../xbox360/games.md#how-titles-run). The last sweep of every
title (2026-11-18) used XenonRecomp, retired 2026-12-06. Minecraft and Up ran headless on the p-code translator (2026-11-28).
Pacific Rim was converted, built and run headless on 2026-12-24 (2,400 frames in 60 seconds), and MS.PAC-MAN on 2026-12-29, where
scripted buttons started a game and played it (4,200 frames at 59 to 60 a second). Minecraft: Story Mode, Episode 1, was run headless on 2026-12-30: scripted buttons took it into the episode, whose opening plays; the others have not run since the
translator's output changed (2026-12-05 and 12-06).

## .NET, XNA, Java and the translator

### .NET (since 2026-11-27)

The .NET lane's decompiler is CodeBreaker's C++ port of ILSpy 11 (`subsystems/DotNet/src/decompiler`, with ilspycmd's command line); no ilspycmd and
no .NET are needed. Its C# is ilspycmd 11.0's, byte for byte, on what follows. That shows the port is faithful; the C# is the decompiler's reading, not the author's source.

| Program | Platform | Result |
|---|---|---|
| ILSpy's own test suite (TestCases/Pretty: 112 programs built with Roslyn 4, .NET 9) | .NET 9 (C# 1-13) | Same C# as ilspycmd 11 on all 112 (the port is faithful) |
| System.Linq, System.Text.Json, System.Private.Xml (.NET 9, ReadyToRun x64); System.Core, Microsoft.VisualBasic (.NET Framework 4) | .NET 9, .NET Framework 4 | C# identical to ilspycmd 11 |
| System.Private.CoreLib 9, mscorlib 2.0 and 4.0, System.Windows.Forms 4, Microsoft.Xna.Framework 3.1 | .NET 9, .NET Framework 2 and 4, XNA 3.1 | Metadata, IL text, type system and ILAst identical to ILSpy's |
| ISymWrapper, CustomMarshalers (.NET Framework 4, C++/CLI mixed mode, x64); an ARM64 build | .NET Framework 4, .NET 9 | C# identical to ilspycmd 11 |

- **ILSpy's test suite:** the ILAst after each of ILSpy's 39 IL transforms is identical too.
- **System.Private.Xml:** 6.8 MB of C#.
- **System.Private.CoreLib:** 958,000 ILAst lines, 2.4 s against ILSpy's 4.5 s.
- **Microsoft.Xna.Framework 3.1:** its C# differs from ilspycmd's in the order of two `using` lines (not checked again).
- **J-Runner with Extras 3.4.0 r8** (Octal450/J-Runner-with-Extras; WinForms, .NET Framework 4.5.2, its libraries packed by Costura.Fody):
  `codebreaker convert JRunner.exe --check` from the program alone: 6 packed assemblies unpacked and given to the decompiler, 263 C# files,
  its WAV resources written as files, the project built with the .NET SDK, 262 of the original's 262 types defined again (2026-12-06).

### XNA games (Xbox 360 Indie Games)

| Program | Assemblies | Result |
|---|---:|---|
| Arcadecraft (Firebase Industries, 2011; XNA 4.0) | 6 | `xna` to C#; `xna port` with its overlay builds and runs to the title screen |
| Block World (Hazzah Games; XNA 4.0) | 16 | `xna` to C#; `xna port` builds and plays its menus |

Arcadecraft:

- **C#:** `xna`: 6 assemblies to C# (583 files, 125,000 lines: the game, its two own libraries, SunBurn, DPSF, EasyStorage).
- **Content:** 610 content files, of which 434 textures and 6 fonts as PNG, pixel for pixel as Arcadecraft's own pipeline made them, and 170
  other types catalogued; all 106 XACT cues resolved to their waves.
- **With the overlay:** `xna port` with its overlay (the deobfuscated SunBurn, the reconstructed shaders, its port runtime) builds and runs to
  the title screen through the real SunBurn renderer.
- **Without the overlay:** the generic lane deobfuscates SunBurn (de4dot finds Spices.Net) and the port compiles with nothing written by
  hand. It runs until SunBurn's own licence check ("Product not activated"), which CodeBreaker does not bypass.
- **Shaders:** they exist only as Xbox microcode.

Block World:

- **C#:** `xna`: 16 assemblies to C# (the game and its Hazzah engine).
- **Content:** 210 textures, 3 fonts, 150 sound effects and the XACT sounds (XMA2 decoded), 6 songs, and all 20 effects recovered as HLSL from
  their Xbox microcode. 105 files of the package are empty (an earlier extraction filled them with the next file's blocks: fixed).
- **Port:** `xna port`, nothing written by hand: builds and plays its menus (title, loading, main menu, world customizer), with the 3D block
  world rendering behind them through the recovered shaders and byte-swapped models.
- **Content check:** `--check-content`: 461 of 463 .xnb load; the 2 left are models whose textures the game never shipped.
- **Not done:** entering a world not yet driven by a scripted run (its menu needs a person).

### Java

Minecraft Alpha (PC): its classes as C++03 through the Java lane, built and running.

Its NoiseGenerator, NoiseGeneratorPerlin, NoiseGeneratorOctaves and MathHelper (decompiled source) as C#, through the javac front end and the
C# back end, judged beside the JVM with a driver of seeded world-generation calls. The output is the same, `java.util.Random` and Java's text
for doubles included (the C# kit's tests under `tools/tests/translate`).

### The universal translator (C# and Python inputs)

| Input | Licence | Result |
|---|---|---|
| `tools/tests/translate/corpus/csharp` (10), `csharp_cpp` (2), `csharp_features` (11) | Written for the kit | C# to C++17: 23 of 23 lower, write, compile and agree with g++, clang and MSVC |
| CPython standard library: bisect, heapq, colorsys, keyword, operator, fnmatch, genericpath, posixpath, shlex, textwrap, reprlib | PSF-2.0 | Python front-end census: 11 modules, 184 functions, 2 translate, 182 refused |
| C# from Reko (Win16-Research/reko) and ExtremeLauncher | GPL | Not used: not permissive |

- **C# corpus:** the 11 feature programs also round-trip through the C# back end.
- **CPython modules:** read in place from the installed Python's `Lib`, not copied.
- **Census (`translate.python.package.the_standard_library_census`):** the 182 refusals are untyped 91, stdlib 36, dynamic 30, conflict 8,
  unresolved 6, syntax 4. The reasons are the next work.

The full record, as of 3.0.0: [TESTED_SOFTWARE.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/TESTED_SOFTWARE.md).
