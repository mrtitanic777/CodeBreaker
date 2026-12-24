[Documentation](../README.md) / Guides

# Supported platforms

What CodeBreaker takes in, what source it writes back, how far each platform is checked, and the main limits. A platform is what a
program was made for. Each platform with a **lane** (the path from a file to judged source) is listed here; a new one plugs into the
shared pipeline ([Adding a platform](../development/adding-a-platform.md)).

![Platforms and lanes](../images/architecture/06-platforms-and-lanes.svg)

## At a glance

| Family | Reads | Source written | Checked on |
|---|---|---|---|
| Windows, DOS, drivers, Xbox | MZ, COM, SYS, NE, LE, PE, PE32+, XBE, XEX | C, C++, assembly | Windows 95 modules; Xbox 360 games ran on the older translator (see below) |
| Java and .NET | Source folders, jars, CIL assemblies | C++, C#, C and more | The JVM; ILSpy's 112 test programs |
| 8-bit and 16-bit machines | Cartridge and disc images | The period assembler | Real programs on most lanes |
| 32-bit and 64-bit consoles | ELF, EXE, disc images, ROMs | GNU as or NASM | Real programs on most lanes |

- Lane counts and what is not supported are in [Status](#status).
- The biggest limit: a judge cannot catch a difference in a place it cannot see (a device, a memory region).

**Jump to:** [How a platform is checked](#how-a-platform-is-checked) · [Windows, DOS and the Xbox family](#windows-dos-and-the-xbox-family) · [Bytecode: Java and .NET](#bytecode-java-and-net) · [Z80 machines and the Game Boy](#z80-machines-and-the-game-boy) · [6502 family](#6502-family) · [68000 machines](#68000-machines) · [32-bit and 64-bit consoles](#32-bit-and-64-bit-consoles) · [Status](#status)

## How a platform is checked

Everything after the CPU front end is shared: the platform adds a file reader, the processor's description, a source writer, and a
model of the machine. What comes back depends on the platform:

- **Windows, DOS and driver programs:** C where the compiler's work can be read back, and assembly where it cannot or where the code
  was written by hand.
- **Consoles:** assembly source for the period assembler, whatever language the program was written in.
- **Bytecode (Java, .NET):** source.

Every console lane is judged the same way. The source written from a program is built again with CodeBreaker's own assembler.

- **Identical:** the assembly source CodeBreaker writes assembles back to the original's bytes. It shows the disassembly is complete;
  it is not the author's source. Every function is then equivalent, because the rebuild is the original.
- **Edited source:** each function runs in the original and in the rebuild on a model of the machine, from several starting states. The first
  difference found names the place (a register, RAM, a hardware access).

A judge that cannot see a place (a device, a memory region) cannot catch a difference there. "Real programs" below counts the programs in
[Tested software](tested-software.md); "none" means the lane is tested only on cartridges and discs the tests build.

## Windows, DOS and the Xbox family

| Platform | Reads | Source written | Checked on | Main limits |
|---|---|---|---|---|
| DOS programs | MZ, COM, SYS | C for compiled programs, or assembly that rebuilds byte for byte | Windows 95's DOS modules; counts in [Windows 95](../windows95/README.md) | real-mode code |
| 16-bit Windows | NE | C or assembly | Windows 95's NE modules; rebuilt ones boot Setup and Windows (counts and dates in [Windows 95](../windows95/README.md)) | most Win16 code stays assembly; see [Windows 95 lessons](../windows95/lessons.md) |
| Drivers (VxD) | LE, and VMM32 bundles | assembly (MASM) | Windows 95's drivers: all 222 re-assemble byte for byte (audit of 2026-11-27); 13 booted rebuilt (2026-10-28); see [drivers](../windows95/vxd.md) | the other drivers never booted rebuilt |
| 32-bit Windows | PE (x86) | C, or NASM assembly of the whole file | Windows 95's PE modules (counts in [Windows 95](../windows95/README.md)); Unicorn judges function by function | see [Exact rebuilds](exact-rebuilds.md) for byte-exact |
| 64-bit Windows | PE32+ (x86-64) | C, C++ (classes from run-time type information), or NASM of the whole file | notepad, cmd, kernel32, user32, ntdll and others; a retail launcher | weak and unverified functions remain; packed code is refused (UPX is unpacked first) |
| Original Xbox | XBE, read as a PE image with kernel imports named | as 32-bit Windows (it has no lane of its own) | the XBE reader's tests on a test-built file; no real title | not tried on a real game; no rebuild or judge |
| Xbox 360 | XEX, STFS, discs, GoD, FATX | C for single functions; a whole game as a C++ project that keeps the original's behaviour and is not meant to be read (building it needs a separate runtime) | Games that ran (2026-11-18, [results](../xbox360/games.md#how-titles-run)) used XenonRecomp, retired 2026-12-06; no game has been run from the p-code translator's output yet. Single functions are judged by CodeBreaker's own PowerPC interpreter | see [Xbox 360](../xbox360/README.md) |

## Bytecode: Java and .NET

| Platform | Reads | Source written | Checked on | Main limits |
|---|---|---|---|---|
| Java | source folder, jar | Java from a jar by CodeBreaker's C++ port of Fernflower; C++03, C++17, C, C#, Go, Rust and more ([Languages](../design/languages.md)) | run beside the JVM; Minecraft Alpha | see [Java](java.md) |
| .NET | CIL assemblies; XNA games (Xbox 360 Indie and Arcade, PC): STFS, folders, XNB content, XACT banks | C# by CodeBreaker's C++ port of ILSpy 11 (same output as ilspycmd 11); `xna port` makes a MonoGame project | ILSpy's 112 test programs and large framework assemblies; 2 XNA games | no per-function judge for XNA: the port builds and runs |

## Z80 machines and the Game Boy

| Platform | Reads | Source written | Real programs | Main limits |
|---|---|---|---|---|
| Master System, Game Gear, SG-1000, SC-3000 | `.sms` `.gg` `.sg` `.sc`; the Sega mapper (none on SG-1000 and SC-3000) | WLA-DX | 4 | |
| Game Boy, Game Boy Color | `.gb` `.gbc`; header, MBC | RGBDS | 1 | |
| ZX Spectrum | `.sna` `.z80` `.tap` | sjasmplus or pasmo | 1 | one flat block |
| MSX | `.rom`, up to 48 KB | sjasmplus or pasmo | 2 | one flat block |
| ColecoVision | `.col`, or `.rom` / `.bin` with the $AA55 header; up to 32 KB | sjasmplus or pasmo | 1 | larger mappers refused; the BIOS is stubbed and its calls logged by name |
| Amstrad CPC | `.dsk` (standard and extended: the best binary), `.sna` 64 KB, `.bin` with an AMSDOS header | sjasmplus or pasmo | 2 | tapes not read; firmware stubbed, calls logged |

## 6502 family

| Platform | Reads | Source written | Real programs | Main limits |
|---|---|---|---|---|
| NES | iNES, NES 2.0 | ca65, with an ld65 configuration | none | |
| Atari 2600 | raw `.a26` / `.bin`: 2 KB, 4 KB, and 8, 16, 32 KB with F8, F6, F4 bank switching | dasm | 6 | |
| Atari 5200 | `.a52` or raw `.bin` of 4 to 32 KB | dasm | 1 | 40 KB banked cartridges not modelled |
| Atari 7800 | `.a78` header v1 to v4; linear ROMs of 4 to 48 KB, SuperGame banks | dasm | none | Activision, absolute, banked-RAM, POKEY and YM2151 boards and the 2600 mode not modelled; HALT stalls not modelled |
| Atari Lynx | `.lnx` (the encrypted first stage is decrypted and the loaders run), BS93 `.o` objects | ca65, with an ld65 configuration | 13 | the boot ROM is not modelled |
| PC Engine, TurboGrafx-16 | `.pce` `.tg16` `.sgx` HuCards in 8 KB banks, with or without a copier header | ca65 (`.setcpu "HuC6280"`), one segment per bank | 5 | US bit-reversed dumps, the largest cards' mappers and the CD-ROM system not modelled |
| Super Nintendo | `.sfc` `.smc`, LoROM or HiROM found from the internal header | ca65 (`.p816`, with `.a8` `.a16` `.i8` `.i16` where a width changes) | 67 | ExHiROM and the coprocessors not modelled; the SPC700 program stays data |

## 68000 machines

| Platform | Reads | Source written | Real programs | Main limits |
|---|---|---|---|---|
| Genesis, Mega Drive | `.md` `.bin` `.gen` `.smd`; header and vectors | Motorola syntax (vasm) | 2 | |
| Neo Geo (AES, MVS) | the P-ROM (plain, word-swapped, or halves joined), `.neo` containers | Motorola syntax; the Z80 sound ROM as Z80 source | 2 (and a sound driver) | BIOS stubbed, its calls logged; the sound program is not judged |
| Sega CD, Mega-CD | `.iso` (2048) and `.bin` (2352 bytes a sector); the 32 KB system area | Motorola syntax, one file holding both CPUs' programs | 2 | only the system area |
| Atari Jaguar | `.j64` `.jag` `.rom` cartridges; COFF `.cof` `.abs` | Motorola syntax | 2 (4 files) | the GPU and DSP RISC code stays data; 6 MB banked cartridges not modelled |
| Philips CD-i | a disc image found by its Disc Label, CD-RTOS modules, or a module file | Motorola syntax | 1 module | the filesystem is not read |

## Other 8-bit and 16-bit consoles

| Platform | Reads | Source written | Real programs | Main limits |
|---|---|---|---|---|
| Vectrex | `.vec` `.bin` `.gam` up to 32 KB | 6809 source (own assembler or lwasm) | 4 | banked cartridges not read |
| Mattel Intellivision | Intellicart / jzIntv `.rom`, raw `.int` | as1600-style source | 1 | |
| Magnavox Odyssey 2 | `.o2`, up to 3 KB at $0400 (no header) | 8048 source | none | banked cartridges not read |
| Fairchild Channel F | `.chf`, or `.bin` starting $55 $2B | F8 source | none | |
| Neo Geo Pocket, Color | `.ngp` `.ngc` `.npc` at $200000 | Toshiba TLCS-900/H source | 1 | timers, interrupts and DMA as behaviour not modelled |
| Nintendo Virtual Boy | `.vb` `.vboy`, 16 KB to 16 MB | V810 source (`hi()` / `lo()` for ROM data and registers) | 4 | |
| WonderSwan, Color | `.ws` `.wsc` | NASM source, found out in rounds against NASM | none | bank registers and ROMs over 896 KB not modelled |
| 3DO | Opera-filesystem `.iso` (its LaunchMe), a bare AIF executable | GNU as source (big-endian words reversed) | none | 26-bit mode not modelled |

## 32-bit and 64-bit consoles

| Platform | Reads | Source written | Real programs | Main limits |
|---|---|---|---|---|
| PlayStation | PS-X EXE; a disc whose SYSTEM.CNF boots one | GNU as | 58 | eight of the GTE's commands run (those that need no division); the rest do not |
| Nintendo 64 | `.z64` `.v64` `.n64`; the boot code (IPL3) stays data | GNU as, big-endian | 79 | RSP microcode and RDP display lists are read, but the RDP does not draw |
| PlayStation 2 | an EE `.elf`, or an `.iso` whose SYSTEM.CNF names one | GNU as | 3 | packed ELFs refused; VU and IOP code stays data; MMI multiplies and VU0 arithmetic not run |
| PSP | unencrypted `.elf` `.prx` `EBOOT.PBP` | GNU as | 11 (one more unfinished) | `~PSP` encrypted modules recorded and refused; VFPU and GE not run |
| Game Boy Advance | `.gba` | GNU as (`.syntax unified`) | 41 | |
| Nintendo DS | `.nds`, both programs | GNU as, one file with a part for each processor | 1 judged (4 listed) | a header with no logo checksum is refused |
| Nintendo 3DS | `.3dsx`, the ARM ELF | GNU as | 3 programs (4 files) | encrypted `.cia` / `.3ds` refused; Thumb for the ARM11 and the SVC IPC not done |
| PlayStation Vita | unencrypted SELF, the ELF | GNU as (Thumb) | 2 | encrypted segments refused; functions called through pointers are data |
| Nintendo Switch | `.nro`, `.nso`, an AArch64 ELF | GNU as (AArch64), rebuilt by CodeBreaker's assembler | 3 | NSP, XCI and NCA recognised and refused |
| Sega 32X | `.32x`: the Genesis header and the SH-2 programs | GNU as for the SH-2 side, Motorola syntax for the 68000 | 2 | |
| Sega Saturn | `.iso`, raw `.bin`, `.cue` | GNU as, one file for IP.BIN and the program | 1 (3 versions) | |
| Sega Dreamcast | `.gdi`, `.cdi`, `.iso`, `.bin`; scrambled programs descrambled | GNU as | 1 | no real `.cdi` or `.gdi` tested; the MMU and caches are not modelled |
| GameCube, Wii, Wii U | DOL, PowerPC ELF, RPX / RPL (decompressed) | GNU as | 14 (7 verified, 7 larger) | hardware registers are named, not emulated |
| PlayStation 3 | a PSL1GHT ELF64, an unencrypted SELF | GNU as | none | encrypted SELFs refused; SPU code is data; proved on test-built ELFs |
| PlayStation 4, PlayStation 5 | an x86-64 ELF, OpenOrbis's fake SELF | NASM | 6 | `.pkg` and PS5 SELFs refused; every import returns 0 |
| Xbox One, Series (dev mode) | the PE32+ of an `.appx` / `.msix` / `.msixbundle` | NASM | 2 | encrypted `.xvc` / `.msixvc` refused |

## Status

- 45 console and home-computer lanes are registered (`Subsystems/Engine/src/lane_list.cpp`), plus the Windows, DOS, driver, Xbox 360, Java and
  win64 lanes.
- Real programs are checked on 38 of the 45; the other 7 (NES, Atari 7800, Odyssey 2, Channel F, WonderSwan, 3DO, PlayStation 3) are
  tested on cartridges, discs and ELF files the tests build.
- **Not supported yet:** the 8-bit Atari computers, Commodore 64, Apple II, arcade ROM sets, Android and iOS, firmware (8051, AVR,
  PIC, Cortex-M, Xtensa) and BIOS / UEFI images. `codebreaker disassemble --list` lists the processors CodeBreaker can read; a
  processor with no lane is read, but its programs are not rebuilt or judged.
- **Credits:** C# by CodeBreaker's C++ port of ILSpy; Java by its C++ port of Fernflower; the native decompiler is a fork of Ghidra's
  decompiler core.
- Results are those in [Tested software](tested-software.md), with their dates.