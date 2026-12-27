# Porting an old C program

`codebreaker port` takes the C source of a DOS program of 1982-1990 and makes of it C that gcc, clang or Visual C++ of today builds, for Windows and Linux.
The source can be the author's own, or C that CodeBreaker recovered.

```
codebreaker port OLD NEW
```

`OLD` is only read. `NEW` gets the source as today's C, a layer that stands in for DOS and the old C library (`dosrt.c`, `dosrt.h`), a build script
(`build.sh`), the program built, and `PORT.md`: every change made and why, and what is left to look at.

`codebreaker convert OLD NEW --port` is the same. In the window it is *Tools*, *Old DOS source to today's C*: drop the folder and press Run; the port goes
in a folder beside it, named like it with `-today` behind.

## What it needs

- The program's `*.c` and `*.h`, in the folder or its `src`; its `*.asm`, if any, in the folder, `asm` or `src`. Names in capitals, as DOS kept them, are fine.
- gcc, clang or Visual C++. With clang there as well, more is found: arithmetic that relied on 16-bit `int`, and records read as bytes.

## Options

| Option | What it does |
|---|---|
| `--compiler gcc`, `clang` or `msvc` | The compiler; without it, the first of them this computer has |
| `--runtime NAME` | The C library the program was written for: `dos_c_early` (the default), `dos_lattice`, `dos_msc2`, `dos_msc3` |
| `--cases FILE` | Runs the port on each case with AddressSanitizer, and mends what it finds (an array the original wrote past the end of) |
| `--types FILE` | Members the source declares otherwise than the program uses them |
| `--asm16 FILE` | The DOS assembler the program was made with: its listing places the tables of the program's assembly language |

`dos_msc3` writes `\r\n` for `\n` in text files, as Microsoft C 3 did; the older libraries did not.

## Checking the port against the original

With the original program at hand, list what to run in a file:

```json
{"original": "HELLO.EXE", "port": "NEW/program",
 "inputs": {"DATA.TXT": "inputs/DATA.TXT"},
 "cases": [{"name": "plain", "cmd": ""},
           {"name": "with a file", "cmd": "DATA.TXT", "files": ["DATA.TXT"]}]}
```

```
codebreaker port-check cases.json
```

The original runs in CodeBreaker's DOS emulator, the port as it is, and what both show, write and end with is compared. On Windows the port is `NEW/program.exe`.

## On Linux

The layer does what DOS did and Linux does not: it finds `SUB\DATA.TXT` whatever the case of its letters, leaves out drive letters, and keeps DOS's line ends
in text files (that last with glibc, the C library of nearly every distribution).

## Limits

- Small programs usually build and run. A large one can need hand work: `PORT.md` says what the compiler still complains of.
- A program that draws on the screen itself, or talks to the hardware, needs those parts written anew.
