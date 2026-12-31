[Documentation](../README.md) / Development

# WinCompiler

WinCompiler is CodeBreaker's own compiler for C and C++, made for programs of the 1990s. You give it the command lines that Microsoft's `cl` and `link` took
then, and it makes the same kind of program: 16-bit code as Visual C++ 1.52c does, 32-bit code as Visual C++ 2.0 does. It has the same calling
conventions, segments, record layouts and names in the object files, so its objects link with Microsoft's, and where it can it makes the same instructions.

Two things use it:

- **Old source code.** A project for Visual C++ 1.52c or 2.0 is built with its own switches and the old headers and libraries, which you must have: the repository holds nothing of Microsoft's.
- **Rebuilt programs.** CodeBreaker's module builds compile the C they made from a program with it, so that the result is close to the original.

It is part of the kernel (`Core.dll`) and starts no other program. The module builds use it unless `CB_OWN_FRONT=0` is set. The linker behind it is CodeBreaker's own too; no
Open Watcom needs to be installed ([compiler tools](../design/compiler-tools.md)).

**Jump to:** [At a glance](#at-a-glance) · [Calling it](#calling-it) · [Building a project](#building-a-project) · [Switches of cl](#switches-of-cl) · [The language](#the-language) · [Linking](#linking) · [Resources](#resources) ·
[Module builds](#module-builds) · [How it works](#how-it-works) · [Different on purpose](#different-on-purpose) · [What is missing](#what-is-missing) · [How it is checked](#how-it-is-checked)

## At a glance

| | 16 bits | 32 bits |
|---|---|---|
| Stands in for | Visual C++ 1.52c (`_MSC_VER` 800) | Visual C++ 2.0 (`_MSC_VER` 900) |
| Programs | DOS `.exe` and `.com`; Windows 3.1 programs and DLLs | Windows programs and DLLs |
| Object files | OMF | COFF (OMF with `/NF`) |
| Processors | 8086 to 80386 (`/G0` to `/G3`) | 80386 and later; the switch does not change the code of C |
| Same instructions as Microsoft's | 12,248 of 14,885 functions | 615 of 806 functions |

The last row counts our own small test functions, each once for every set of switches it is compiled with. The others are made with other instructions.
The 16-bit number is with Open Watcom's front end before our generators; with our own front end it is 12,260. Against Visual C++ 4.0 the 32-bit code agrees in 571 of 806.

## Calling it

Seven commands stand for `cl`, `link`, `lib`, `implib`, `ml`, `rc` and `nmake`. They take the arguments of Microsoft's:

```text
codebreaker cl /O2 /MT hello.c user32.lib /link /subsystem:console
codebreaker link /subsystem:console /out:hello.exe hello.obj shapes.lib
codebreaker lib /out:shapes.lib circle.obj square.obj
codebreaker rc /fo hello.res hello.rc
```

They work for 32 bits. `--target i86`, in front of everything else, chooses 16 bits:

```text
codebreaker cl --target i86 /AS /Ox hello.c
codebreaker link --target i86 hello,hello.exe,nul,slibce;
codebreaker lib --target i86 shapes.lib +circle +square;
codebreaker rc --target i86 hello.rc hello.exe
```

`codebreaker implib shapes.lib shapes.dll` makes the import library of 16-bit DLLs, from the DLLs or their definition files; it needs no `--target`. In 32 bits `lib /def:shapes.def` does that. `codebreaker ml /c /Fo draw.obj draw.asm` assembles a source in MASM's language, for 16 and 32 bits alike. With `/FPi` its 16-bit floating point instructions can also be done by the emulator's library, on a PC without a coprocessor. `/coff` makes the object that `link` for Windows NT and 95 takes beside those of `cl`; without it the object is in the older format, OMF.

`codebreaker link` also takes Open Watcom's directives (`link system dos file a.obj`), with the same C library: it looks at the first word, or at the first word of the file that `@NAME` names (`NAME.lnk` when there is no `NAME`). Import libraries go behind `library`; one named with `file` is an error. With `--target` it is always LINK's.

| What | How it works |
|---|---|
| Files | `.c` is C, `.cpp`, `.cxx` and `.cc` are C++; `.obj`, `.lib` and `.def` go to the linker, in 32 bits `.res` too. `/Tc` and `/Tp` name the language of one file. |
| `@FILE` | More arguments, from a file |
| `INCLUDE`, `LIB` | The folders of headers and libraries. The commands take these variables from where they are started. |
| `CL`, `LINK` | Switches that stand before the others |
| Without `/c` | The program is linked too. What follows `/link` goes to the linker. |
| Messages | In `cl`'s form and mostly with its numbers: `a.c(3) : error C2065: 'x' : undeclared identifier` |
| Exit code | `cl`: 0, or 2 after an error. `link` and `lib` for 32 bits: LINK's own number for the last error, where it was measured, else 2. For 16 bits: 0 or 2. `implib` and `ml`: 0 or 1. `rc`: 0, or another number after an error. |

It reads and writes files on the disk. The linker is [CodeBreaker's own](../design/compiler-tools.md#codebreakers-linker); its messages are given in LINK's words.

A program calls the same through the kernel's C interface, `kernel/Core/include/CbBuild.h`: `BdCompileSource` with `CB_COMPILER_OWN_16` or `CB_COMPILER_OWN_32` is `cl`, `BdRunOwnTool` is `link`, `lib`, `implib`, `ml` or `rc`. Only the variables given with
the call count there. Inside the kernel they are `compile_c`, `link_c`, `library_c` and `compile_resources` (`kernel/Core.BuildTools/include/build/own_compiler.hpp`).

## Building a project

`codebreaker nmake` works through a makefile as Microsoft's NMAKE does. You need the headers and libraries of the Visual C++ the project was written for.

1. Open a command line in the project's folder and name the headers and libraries:

   ```text
   set INCLUDE=C:\msvc20\include
   set LIB=C:\msvc20\lib
   ```

2. Run it, for a 16-bit project with `--target i86`:

   ```text
   codebreaker nmake /f hello.mak
   codebreaker nmake --target i86 /f hello16.mak
   ```

Where a command of the makefile begins with `cl`, `link`, `lib`, `implib`, `ml`, `rc`, `bscmake` or `nmake`, with `.exe` or without, CodeBreaker does it itself. Everything else goes to `cmd.exe`, in
other systems to `sh`. A tool that is named with its folder (`c:\msvc\bin\cl`) is started from there. `cd` and `set` hold for the commands that follow.

These parts of NMAKE work: macros and `$(NAME:from=to)`, the macros of a target (`$@`, `$*`, `$**`, `$?`, `$<`, with D, B, F and R), rules such as `{src}.c{out}.obj:`, `::`, `!IF` and the other
directives, files written in the makefile (`<<`), `TOOLS.INI` and the options of `nmake /?`. The exit code is 0, 1 when `/K` went on after an error, 2 after an error, and 255 when `/Q` found something old.
Not there: a makefile from the keyboard (`/f -`), and other tools that a makefile may call, such as `mapsym`. The makefiles that Visual C++ wrote also make a `.bsc` file for its browser.
CodeBreaker has no browser: `bscmake` says so in one line, makes no file and ends with 0. That step is therefore done again at each run; nothing else is.

With another `nmake` our commands are named by macros. Those on its command line win over those in the makefile:

```text
nmake "CC=codebreaker cl" "CPP=codebreaker cl" "LINK32=codebreaker link" "AR=codebreaker lib" "RC=codebreaker rc"
```

For a 16-bit project the values are `codebreaker cl --target i86` and so on. Look into the makefile for the macros' names: those that Visual C++ wrote have `CPP` and `LINK32` with `/nologo` or `cl.exe` in the value, and a rule may call `cl` or `link` without a macro; then change it there.
Do not give a macro the name `LINK` or `CL` when a variable of that name is set: `nmake` hands its macros on to the variables, and `cl` and `link` read these as switches.

A whole makefile for that, for 32 bits:

```make
CC     = codebreaker cl
LINK32 = codebreaker link
AR     = codebreaker lib
CFLAGS = /nologo /W3 /O2

main.exe: main.obj shapes.lib
    $(LINK32) /nologo /subsystem:console /out:$@ $**

shapes.lib: area.obj edge.obj
    $(AR) /nologo /out:$@ @<<
$**
<<

.c.obj:
    $(CC) /c $(CFLAGS) $<
```

An error ends `nmake` as it does with `cl`, by the exit code. A resource script is made with `codebreaker rc`: in 32 bits the `.res` file goes to `link`, in 16 bits `rc` puts it into the finished program.

## Switches of cl

A switch that `cl` of that version does not know gives warning D4002, as there. One that would change the program and is not done is an **error**, so a program never quietly comes
out other than you asked.

**Both**

| Switch | What it does |
|---|---|
| `/c`, `/Zs` | Compile only; check only |
| `/E`, `/EP`, `/P`, `/D`, `/U`, `/u`, `/I`, `/X`, `/FI` | The preprocessor |
| `/Fo`, `/Fe`, `/Fm` | Names of the object, the program and the map |
| `/Od`, `/O1`, `/O2`, `/Os`, `/Ot`, `/Ox`, `/Oi`, `/Ob0` to `/Ob2`, `/Oy` | Optimizing. Without any `/O` the code is not optimized. In 32 bits `/Oy-` gives EBP to the frame in every function that has something on the stack, as in 2.0. |
| `/Gd`, `/Gr` | The calling convention where none is written: `__cdecl`, `__fastcall` |
| `/Gs`, `/Ge`, `/Gy` | Checks of the stack; every function apart, so that the linker can leave it out |
| `/J`, `/Zp`, `/Za`, `/Ze`, `/Zl` | `char` without sign, packing of records, without and with Microsoft's extensions, no library names in the object |
| `/Zd`, `/Z7`, `/Zi` | Line numbers; CodeView 4 information, always inside the object |
| `/W0` to `/W4`, `/WX`, `/w` | Warnings |

**16 bits only**

| Switch | What it does |
|---|---|
| `/AT` `/AS` `/AM` `/AC` `/AL` `/AH`, and letters such as `/Alfw` | The memory model; `w` and `u`: the stack is outside the data segment |
| `/G0` to `/G3` | The processor. `/G3` joins pairs of words into 32-bit instructions. |
| `/GA`, `/GD`, `/GE...`, `/Gw`, `/GW`, `/Gq` | The entry code of Windows functions |
| `/Gc` | `_pascal` where nothing is written |
| `/Gt`, `/NT`, `/FPi`, `/FPi87`, `/FPa`, `/FPc`, `/FPc87` | Which data is far, the name of the code segment, floating point |
| `/ML`, `/MT`, `/MD` | A large model with its own stack, for DLLs |
| `/Ta FILE`, `/MA OPTION`, and files that end in `.asm` | Assembler files, and options for them ([below](#assembler-files)) |

**32 bits only**

| Switch | What it does |
|---|---|
| `/G3`, `/G4`, `/G5`, `/GB` | Set `_M_IX86` and what `__asm` takes; the code of C stays the same |
| `/Gz` | `__stdcall` where nothing is written |
| `/ML`, `/MT`, `/MD`, `/LD` (and with `d`) | Which C library, and whether a DLL is made |
| `/GX`, `/GR` | C++ exceptions; type information at run time |
| `/Op` | Floating-point numbers rounded at each step |
| `/vc11`, `/vc20`, `/vc21`, `/vc40` | Ours: the version of Visual C++, 1.10, 2.0 (the default), 2.1 or 4.0. It decides `_MSC_VER`, the words of the language, how classes lie and are named, and the tables of exceptions. 1.10 has no `/GX` and no `__int64`, and only 4.0 has `/GR`. 2.1 is 2.0 here: Microsoft's 2.1 also puts a test for the first Pentiums' faulty division around each division of floating numbers, which ours does not |

### Assembler files

In 16 bits `cl` assembles `.asm` files as that of 1.52c does, with [our own assembler](../design/compiler-tools.md#masm-the-assembler-for-files) in the place of `masm.exe`. It gets the definitions, the header folders, `/Zi` or `/Zd` and each `/MA` option of its own command line; `/Fs` makes the listing. The object is then linked with the others. For what ours does not make, such as a listing with instruction times, `cl` starts `masm.exe`, or `ml.exe`, from a folder in `PATH`; when neither is there, error A1013 says what was asked for. In 32 bits an `.asm` file is ignored with warnings D4024 and D4027, as by the `cl` of 2.0: assemble it first and name the object.

### Switches with a meaning of their own

**Our own:** `/Oh` makes the shortest code, also where Microsoft's is longer. `/NF` makes objects for a module build ([below](#module-builds)). `/NC` names the class of the code segment. `/NH` names a routine that makes every function's frame, as some programs of Windows 1.0 have it:
the function begins with a near call of the routine and two bytes, the words of its variables and of the arguments to take off. It ends in a near return, and the routine does the rest. Refused with it are functions that set DS,
have registers of their own (`_fastcall`, `_saveregs`, `_interrupt`), call `_alloca` or are `_naked`, and more than 255 words of either.

**Listings.** `/Fa` writes the code as an assembler's source, `/Fc` with its bytes and the source's lines, `/Fl` with its bytes; in 32 bits `/FA`, `/FAc`, `/FAs` and `/FAcs` choose the form and `/Fa` the name. In 16 bits `/Fs` writes the source with numbered lines, messages, and the names and places of variables. The form is that of 1.52c in 16 bits and of 2.0 in 32. The object file is the same with and without a listing. MASM 6 assembles the `/Fa` file; it may choose a shorter form of an instruction.

**Taken without effect,** because they only concern speed of compiling or listings: precompiled headers (`/Yc`, `/Yu`, `/YX`), `/Gm`, `/Gi`, `/V`, `/nologo`. `/FR` and `/Fr` make an empty `.sbr` file, so that a makefile
finds the file it asks for; there is nothing in it for a browser.

**Refused:** `/Gh`, `/GT`, `/GZ`, `/Zr`, `/Zc`, `/Zg`, `/Mq` (QuickWin), `/ND`, `/NM`, `/NQ`, `/NV`, `/vm...` but `/vmb`, `/vd0`, `/H` with a number, `/QI...`, `/Oq` (p-code), and mixed models with near code and huge data.

## The language

**C.** C as Microsoft's compilers of the time took it, with their words, with one or two underscores: `near`, `far`, `huge`, `_based`, `_segment`, `cdecl`, `pascal`, `fastcall`, `stdcall` (32 bits), `interrupt`, `export`, `loadds`,
`saveregs`, `naked`, `__declspec` (32 bits), `__int64` (32 bits), `__try`, `__except`, `__finally` and `__leave` (32 bits). A declaration that says again what a name is must mean the same distance and
convention (C2373).

**C++.** Classes with single, multiple and virtual inheritance, overloading, operators, references, templates of classes and functions, `new` and `delete`, pointers to members, nested classes and static members.
In 32 bits also exceptions with `/GX`. Object layout, tables and decorated names are Microsoft's, so objects of both compilers work together.

**`_asm`.** In 16 and in 32 bits, with C's names in it, up to the instructions the processor switch allows; `_emit` for the rest. In 32 bits the function around it is optimized: the variables it names stay in memory, and its jumps stay as they are written. A function with `loop` or `jecxz` in its assembly is not optimized. String instructions take operands (`lods word ptr es:[si]`): these say the size and the segment that is read, and the address in them is not looked at. `fadd`, `fsub`, `fsubr`, `fmul`, `fdiv` and `fdivr` without operands are those of the compiler that WinCompiler stands in for: in 16 bits both values stay on the stack, as with 1.52c (`fadd st(1), st`), and in 32 bits one is taken off, as with 2.0 and 4.0 (`faddp st(1), st`). With the operands written out they are the same everywhere.

**Pragmas**

| Done | `alloc_text`, `auto_inline`, `bss_seg`, `check_stack`, `code_seg`, `comment`, `const_seg`, `data_seg`, `function`, `init_seg`, `inline_depth`, `inline_recursion`, `intrinsic`, `message`, `optimize`, `pack`, `warning`; also Open Watcom's `aux`, which names the registers of arguments |
|---|---|
| Without effect | `component`, `hdrstop`, `linesize`, `loop_opt`, `page`, `pagesize`, `setlocale`, `skip`, `subtitle`, `title`; `same_seg` (with a warning) |
| Refused | `check_pointer(on)`; in C++ `vtordisp` and `pointers_to_members` |

**In-place expansion.** Inline functions go into their callers with `/O1`, `/O2` and `/Ox` (in 16 bits with any optimizing switch); `/Ob0` to `/Ob2` decide whatever else is said. `/Ob2` also takes small functions that are not marked
inline. A function stays a call when it calls itself, takes a variable number of arguments, uses `setjmp` or `_alloca`, or has objects to destroy when an exception passes.

**Warnings.** Among others C4018, C4100, C4127, C4135, C4201, C4244, C4514, C4700, C4701, C4705 and C4706, for C and C++. Not made: C4702, C4710, C4270, C4306, C4204, C4727, C4259, C4251.

## Linking

The command line of `link` is LINK's: for 32 bits files and options in any order, for 16 bits `objects,program,map,libraries,definitions;`. A module-definition file (`.def`) works for both. In 16 bits `/EXEPACK`, `/LINENUMBERS` and `/PMTYPE` give a warning that they are not done.

`/DEBUG` (32 bits) and `/CODEVIEW` (16 bits) put debug information into the program, and `cl /Zi`, `/Z7` and `/Zd` ask for it. It is CodeView 4 in the packed form, `NB09`: each type once, and the names of all modules in tables of their own. With 32 bits debug information changes no code. Of optimized code a debugger is told each line, the variables that have one register, and those on the stack. For each function without `EBP` as its frame, and each filter and `__finally` of a `__try`, the object has a record in `.debug$F`, with or without `/Z7`, as 2.0 writes it. A link with `/DEBUG` puts them into the program in the order of their addresses (type 3 of its debug directory, before the CodeView data; `NB09` has no part for them); without `/DEBUG` nothing of them is in the program. No `.pdb` file is written: what `/PDB` and `/DEBUGTYPE:CV` say makes no difference, and with `/DEBUGTYPE:COFF` there is a warning and no information. Object files that keep their types in a `.pdb` (Visual C++'s `/Zi`) must be compiled with `/Z7`; else a warning says so and the information stays unpacked. Code out of a header, or out of any other file that is read inside a function or named by `#line`, has the lines of that file. Classes are described as Visual C++ 1.52c, 2.0 and 4.0 describe them: their bases, members, functions and nested types.

**32 bits.** The program looks as LINK 2.50 makes it: the same sections in the same order, the same header, the same numbers of exports.

| | Options |
|---|---|
| Done | `/ALIGN`, `/BASE`, `/COMMENT`, `/DEF`, `/DEFAULTLIB`, `/DLL`, `/ENTRY`, `/EXETYPE`, `/EXPORT`, `/FIXED`, `/FORCE`, `/HEAP`, `/IMPLIB`, `/INCLUDE`, `/MAP`, `/MERGE`, `/NODEFAULTLIB`, `/NOENTRY`, `/OPT:REF` and `NOREF`, `/ORDER`, `/OUT`, `/RELEASE`, `/SECTION`, `/STACK`, `/STUB`, `/SUBSYSTEM`, `/VERSION`, `/VXD` |
| Taken, with less effect | `/INCREMENTAL` only keeps what nothing refers to: every link is a whole one |
| Refused | `/PROFILE`, those for the Macintosh, and `/MERGE` of the sections the linker makes itself (`.idata`, `.edata`, `.reloc`, `.rsrc`) |
| Not known, as to LINK 2.50 | `/DRIVER` |

A DLL, and a program with exports, gets an import library and a `.exp` file as well, which Microsoft's LINK can use; `link` says so with LINK's line `Creating library a.lib and object a.exp ...`, also behind `cl`. An export may be written with the plain name of a function or variable, C or C++.
A `.exp` file among the objects says all the exports; those of `/DEF`, `/EXPORT` and the objects are then ignored, with LINK's warning. No `.pdb` is written.

`/VXD` makes a device driver for Windows 3.x and 95 (an `LE` file). The segments of one `CLASS` in the definition file's `SEGMENTS` become one object of the file. `/EXETYPE:DYNAMIC`, or `VXD name DYNAMIC` in the definition file, makes one that can be loaded later; `/EXETYPE:DEV386` one for Windows 3.x.

**Libraries.** `lib` puts object files into a library and takes them out again: in 32 bits `/OUT`, `/LIST`, `/REMOVE`, `/EXTRACT`, and libraries among the files, in 16 bits the commands `+`, `-`, `-+`, `*` and `-*`, `/PAGESIZE` and `/NOIGNORECASE`.
In 16 bits no extended dictionary is written, and the listing leaves out sizes.

**The library of a DLL.** `lib /DEF:shapes.def shapes.obj` makes the import library `shapes.lib` and `shapes.exp`, the object with the table of exports that the DLL is linked with; `/EXPORT`, `/INCLUDE`, `/NAME` and `/OUT` go with it. Members, symbols and their order are those of LIB 2.50. `/DEF:` without a file takes the exports from the objects (`__declspec(dllexport)`); without objects every export is a function of C.
Different from LIB 2.50: files have no date, a renamed `__fastcall` function gets a symbol the compiler can ask for, and `/INCLUDE` finds what is there. `implib` writes the modules IMPLIB 1.50 writes, byte for byte; its dictionary is at times a step smaller.

**16 bits.** DOS programs of every model, `.com` files (`/TINY`), and Windows 3.1 programs and DLLs with 1.52c's libraries. Options may be shortened, as LINK allows. Overlays are not made.

## The C library

CodeBreaker has a C library of its own, for programs that bring none: headers in `config/clib/include`, C sources in `config/clib/source`. It is being written: there are the start and the end of a console
program, a program with windows and a DLL, threads (`process.h`), `__try` (`excpt.h`), the console (`conio.h`), the heap, `string.h`, `ctype.h`, `stdlib.h`, `stdio.h`, `time.h`, `math.h`, `locale.h`, `signal.h`, `setjmp.h`, `assert.h`, files by their numbers and folders (`io.h`, `sys/stat.h`),
and what the compiler calls for (whole numbers of 64 and of 32 bits, room on the stack), for 32-bit Windows, 16-bit Windows and DOS. `c_library::needed` (`subsystems/Build/include/build/c_library.hpp`)
says which sources a program's objects need and compiles them.

`cl` and `link` (32 bits) take it when an object or the command line asks for Microsoft's and none of the folders has that library: `LIBC`, `LIBCD`, `LIBCMT`, `LIBCMTD`, `MSVCRT`, `MSVCRTD` and `OLDNAMES`.
In 16 bits it is `SLIBCE`, `MLIBCE`, `CLIBCE`, `LLIBCE` for the small, medium, compact and large model, with 7 or A for E (they are the same here), and with W behind for Windows; `SDLLCEW` and its kin are for a DLL of 16-bit Windows. The huge model takes the large one's.
Every other library that is not there stays an error, and so does one of these named with its folder. The program's own library goes first; if only `OLDNAMES` is missing beside it, no more than the older names come from ours. Without `/nologo` one line says so: `CodeBreaker's C library is used`.
The library is compiled anew for each such link, only what the program needs; a small program with `printf` takes less than a second.

There is one form of it, for one thread or more, and it is always linked into the program, with `/MD` too. So a program and a DLL built with `/MD` have each a heap and files of their own:
memory that one allocates the other must not free, and a `FILE` of one is nothing to the other.

- What differs from system to system is in `source/system`: `system.h` lists the functions a system must have, and a folder for each system has them. No other source asks which system it is.
- The first line of a source names what it gives, up to the colon. By that line it is found; a test compares it with the objects.
- A program may have functions of its own by the library's names. The older names without an underscore (`open`, `read`, `strdup`), which standard C leaves to the program, are in
  `source/old_names`, one in each file; they only pass on to `_open` and so on, and nothing in the library calls them. Each function of standard C has a file to itself, too, so that a program
  may replace one and use the others.
- An older name of a variable (`environ`) is a second name for the same place, a weak external of COFF, which `c_library::needed` adds where a program asks for it.
- Functions, variables and their layout have the names and forms of Microsoft's, so that an object links with either library.

It does as Microsoft's of Visual C++ 2.0, whose results are recorded in the tests, but for these:

| | Microsoft's 2.0 | Ours |
|---|---|---|
| `atexit` functions registered while the program ends | lost | run |
| `atexit` functions after `_cexit` | run again at the end | run once |
| `_close` of a file closed already | 0 | -1, `EBADF` |
| `strtol("0x", &end, 16)` | `end` before the 0 | `end` behind the 0 |
| `_mbsinc`, `_mbsnccnt` and all others of `mbstring.h` where the text ends with half a character | some step or read past its end, some take the half for a character, `_mbslwr` gives null | the text ends before the half |
| `_mbsdec` at the second byte of the first character | the place before the text | the start |
| `_mbsncoll`, `_mbsnicoll` where a character of one text has one byte and that of the other two | compare as many bytes of both | as many characters of both |
| `_mbctolower`, `_mbctoupper` of a letter whose other form the code page has not | a question mark and a byte | the letter itself |
| `_mbsstr("", "")` | null | the text |
| `strtoul` of a negative number that is too large | 1 | `ULONG_MAX` |
| `strtod`, `atof` | some 20 digits count | all digits count: the nearest double |
| Digits of a double (`printf`, `_ecvt`, `_fcvt`) | 17, then zeros | all of them |
| `printf` of -0.0 | `0.000000` | `-0.000000` |
| `printf("%#g", 0.0)` | `0.000000` | `0.00000`, the six digits asked for |
| `scanf` of `0x` alone, of `.` as a number, of a wrong character at the end | -1 | 0: something was there, but no number |
| `scanf("%1x")` of `0x1f` | 1 | 0: one character |
| `wcsstr(L"", L"")` | null | the text, as `strstr` |
| `wcstod` of a text of some hundred characters | stops the program | the nearest double |
| `wcstod` with a character above 7Fh behind the number | sets `errno` to 42 | leaves it |
| `_wtoi`, `_wtol` of digits and blanks of East Asia (U+FF11, U+3000) | taken as those of ASCII | no number |
| A wide character above FFh written to a file of text, or put back there | the letter it looks like: U+0101 becomes `a` | `WEOF`, `EILSEQ` |
| `swscanf` at the end of the text | 0 | `EOF` |
| `swscanf` of a character above FFh to a narrow text (`%S`, `%hs`) | overwrites the one before | ends the text there, `EILSEQ` |
| `fgetwc` in a binary file from an odd place on | wrong characters where a buffer ends | right |
| `fgetwc` when half a character is left | `WEOF`, but not `feof` | `WEOF` and `feof` |
| `_itow` of 32 digits of base 2 | writes past a buffer of its own | right |
| `_wperror` of null or `""` | null stops the program, `""` writes nothing | the error alone, as `perror` |
| `_wperror` of a character above FFh | another error's words | `?` for it, and the right words |
| `_pclose` of a stream of `_wpopen` | -1 | the command's exit code |
| Variables with characters of no code page (`_wputenv`, `_wspawnle`), read by the program that is started | changed: U+0101 is `a`, U+4E2D `?` | as they were |
| `ftell` in a text with single LFs | may be wrong | the place |
| `stderr` that goes to a file | written when its buffer is full or at the end | written at once |
| `tmpfile` | in the first folder of the drive | in the folder of `TMP` or `TEMP` |
| `_fullpath` of `c:\a\\b` | null | `c:\a\b` |
| `qsort` that takes more than some 8 million comparisons | slow: up to each member with each | quick, and equal members stand otherwise; else they stand as with Microsoft's |
| `setlocale` | the countries of Windows | `"C"` alone, and `""` is the same |
| Without `TZ` | zone without a name, summer time by America's rule of 1987 | names and rule of the computer's zone |
| `localtime` of a date in 1970 or later whose year, by the zone, begins in 1969 | `tm_yday` is 365 for 31 December | 364 |
| `mktime` with a negative `tm_mon` | a wrong date | months before that year |
| `mktime` of what `localtime` or `gmtime` gave, without a copy | its own work overwrites it | right |
| `mktime` whose `tm_year` is 67 or 68, though the other parts bring it behind 1970 | -1 | the date |
| `exp`, `pow`, `acos` and others | | the same bits but for the last one, about once in 10,000 numbers. Neither is the nearer one more often: of 400,000 results of `acos` 44 of Microsoft's and 43 of ours are not the nearest double |
| `atan2` whose result is nearly 0 (below 2.2e-308) | the last bit cut | rounded |
| -0.0 as argument of `atan2`, `fmod`, `ldexp` and others | often 0.0 | keeps its sign |
| `_alloca` in 16 bits, in an argument behind more than five words of others | the call gets wrong arguments | the right ones, up to 16 words |
| `_charmax` in 16 bits | code, not a number | 255 |
| `_fpieee_flt` for `fsqrt`, `frndint`, `fprem`, and for `fcompp` and `fdiv st, st(1)` | no operation named; the operands taken for each other | the operation, and the operands in their order |
| `_fpieee_flt` with a handler that gives -1 | on a Windows of today the exception comes back for ever | the program goes on with the number of the handler |
| `ldexp` with an exponent of many millions | counts over and gives anything | 0 or infinity, `ERANGE` |
| `_putenv` | keeps the caller's own text, which must stay as it is | keeps a copy |
| `_fullpath(NULL, ...)` of a path over 260 characters | null | the path |
| `atexit` functions of a DLL whose `DllMain` refuses to begin | not run | run |
| A key that `_ungetch` or `_cscanf` put back, read by `_getche` | shown a second time (no longer by 4.0) | shown once |
| `_cgets` of a line with one character fewer than there is room for | the next call gives an empty line | the next call gives the next line |

A program that `_spawn...` or `_exec...` starts has the console, the open files and the variables of the one that starts it. The files keep their numbers, also where one of the two programs has Microsoft's library; only `_O_NOINHERIT` keeps one back. A name with a folder before it is looked for in `PATH` all the same, as with 2.0, if that folder is written with `\`.

`_heapset` only looks whether the heap is good, since Windows keeps notes of its own in what is free; `_heapadd` always gives -1; `_heapused` counts the heap of Windows, so its numbers are other ones than those of 2.0; `_getdllprocaddr` takes a name only with the number -1, as with 2.0.

The Bessel functions (`_j0`, `_y0` and their kin) are right to 13 units of the last place up to the order 100, where they cross 0 in units of their usual size; Microsoft's are up to 69 off, and `_jn` is sometimes no number there: for a negative order, and where the result is nearly 0.

Wide characters have kinds and small and large letters only where ASCII has them, as in the locale `"C"` of 2.0; there is no other. They are in 32 bits alone (`source/wide`).

In a file of text a wide character is one byte, in a binary one it is two. In the wide `printf` and `scanf` `%s` and `%c` are wide, `%S` and `%C` narrow.

Names of files, commands and variables in wide characters (`_wfopen`, `_wspawnl`, `_wgetenv`) go to the functions of Windows that take them so, and nothing is lost on the way; Windows 95 has none of these functions, so there they fail, as with 2.0. The library's own sources for names are compiled twice (`source/character.h`). A program may begin with `wmain` or `wWinMain`: then `__wargv`, `_wenviron` and `_wpgmptr` are set, and `__argv` and `_pgmptr` are null. The environment of the other kind of character is made when something first asks for it; from then on `_putenv` and `_wputenv` change both. The format of `wcsftime` is a narrow text, as in 2.0's headers.

Characters of one byte or two (`mbstring.h`, `mbctype.h`; in 32 bits alone, `source/multibyte`) follow the code page of `_setmbcp`, not `setlocale`. A program begins with the page of Windows. 932, 936, 949, 950 and 1361 are known here, 936 and 949 with first bytes from A1h on, as with 2.0; others are asked of Windows. The kinds, letters and order of characters of two bytes come from Windows, too, for the first four of them. `tchar.h` has one name for the functions of all three kinds of texts; in 16 bits it leads to those of one byte alone, as with 1.52c.

Not there: `operator new` and the exceptions of C++. A program that calls one of them gets `LNK2001`.

In 16 bits it does as Microsoft's of Visual C++ 1.52c: the texts of `strerror`, the messages of `math.h` on the error output (in DOS), `HUGE_VAL` as the largest number, `sin`, `cos` and `tan` lost from 2147483648 on. Otherwise are these, beside those of the table above:

| | Microsoft's 1.52c | Ours |
|---|---|---|
| A number that is too large, or a division by 0 | ends the program | goes on with infinity |
| `exp`, `sinh`, `cosh`, `pow` of infinity | the largest number, `ERANGE` | infinity |
| `tan` of the double nearest to half of pi | 1.63318e+016, as the processor's own `fptan` | 1.63312e+016, which is right |
| `printf` with `%Lf` of a negative number that is 0 in the digits asked for | `0.00` (a `double`: `-0.00`) | `-0.00` |
| `atoi`, `atol`, `atof` | skip blanks and tabs alone | skip all blanks of C, as `strtol` does |
| `atof("-0")` | 0.0 | -0.0 |
| `printf` of 1.25e-7 with `%.1e` | rounds the 15 digits it has: `1.3e-007` | rounds the number itself, which is a little less: `1.2e-007` |
| `localtime` of a time before 1970 | ends the program (R6003) | the date |
| `_open` with access 3, which does not exist | opens the file | -1, `EINVAL` |
| `_lseek` before the beginning | goes there | -1, `EINVAL`, and stays where it was |
| `setvbuf` with a buffer of 1 | 0 | -1 |
| `_fcloseall` | closes `stdaux` and `stdprn` too | leaves them open |
| `qsort` | an order of its own among equal members | that of 2.0 |
| `_findfirst` and its kin | not there | there |
| `signal` for `SIGFPE` and `SIGSEGV` | `SIGFPE` comes from the coprocessor or its emulator | neither comes by itself, only by `raise` |
| `sprintf` in a DLL of the small or medium model | takes the arguments from the wrong segment | right |
| `system` in Windows | not there | -1; `system(0)` is 0 |
| `_spawn...`, `_exec...`, `_cprintf`, `_cscanf` and `_cgets` in Windows | not there | not there |
| `_exec...` | the new program's `argv[0]` is the path as the caller wrote it; in the large model it ended our test program with `R6005`, not enough memory | `argv[0]` is the whole path, as DOS gives it; all of the caller's memory is free for it |
| `_mktemp` | tries 0, then the letters | the letters |

A program that does not compute with floating point needs no coprocessor. A program for DOS that does brings an emulator of the 80287, some 6.5 KB, which computes where there is none, or where the environment has `NO87=text` (the text is shown). `+ - * /`, `fsqrt`, `fprem` and the conversions give the same bits as a processor, with 24, 53 and 64 bits and every way of rounding. `fptan`, `fpatan`, `fyl2x`, `fyl2xp1` and `f2xm1` are right to 4 units of the last of 64 bits. It takes about twice as many instructions as Microsoft's to add, as many for a product or a root, and six times as many for `sin`. In `_asm`, the forms that do not wait (`fninit`, `fnstsw` and their kin) are not marked, by neither compiler, and so not emulated; `fnop` is. `fwait` is marked, too, where 1.52c writes the wait alone. A program for Windows that does uses `WIN87EM.DLL`, as Microsoft's do: Windows brings it, and it computes itself where there is no coprocessor.

Numbers of 64 bits are not known in 16 bits, as with 1.52c: `printf` writes the letters of `%I64d` and takes no argument for it. `scanf` takes a capital letter as the small one there: `%D` as `%d`, `%I` as `%i`.

A program has 20 files open at most, as with 1.52c. Its data and those of the library share 64 KB in the small and medium model; the library's take about as much of that as Microsoft's. A function that is compiled without `/Gs` ends the program with `R6000` when the stack is full.

A DLL of 16-bit Windows begins with `LibMain` and ends with `WEP`, which its `.def` file exports. `WEP` is in the segment `WEP_TEXT`; it calls the DLL's own `_WEP`, if there is one, then the functions of `atexit`, and closes the files.
Either may be left out, and a DLL may have a `WEP` of its own. The stack is that of the program that calls, not in the DLL's data segment: compile with `/ASw` and so on, and give the library's functions no
near address of a variable on the stack. `printf` and its kin take their arguments from that stack in every model. What `malloc` gets from Windows belongs to the DLL and stays when the program that called ends.

`system`, `_spawn...` and `_exec...` in DOS need version 3 or later. The words of a program that is started are joined with blanks and have 125 characters at most, the first blank counted, or `errno` is `E2BIG`. `_control87` gives the word as it was before the change, as with 1.52c; in 32 bits it is the new one, as with 2.0. In the compact and large model
`%Ns` and `%Np` take a far pointer from the arguments, as with 1.52c, and get one: the compiler makes a near pointer to data far where no parameter is declared for it.

What only 16 bits have is there in every memory model: the far and the near heap (`_fmalloc`, `_nmalloc` and their kin, `_halloc`), the `_f...` functions of `string.h`, `dos.h` with `_int86`, `_intdos` and `_dos_...`, and `bios.h`.
For DOS alone: `_dos_allocmem`, `_dos_freemem`, `_dos_setblock`, `_dos_keep` and `_chain_intr`. A `long double` has 80 bits: `printf`, `scanf`, `_strtold`, `_atold` and the functions of `math.h` with an `l` behind their names (`sinl`) work with all of them. Of its decimal digits the first 200 are exact, where 1.52c writes 21 and zeros behind them;
numbers below 3.4e-4932 are written as they are, where 1.52c writes 0; and an exact half is rounded up, as for a `double`, where 1.52c takes the even digit. `expl` and its kin are right to 4 units of the last place, `powl` loses up to 12 bits where its result is very large or very small, as with 1.52c. A `long double` that is written in
the source (`0.1L`) has them all too.

The heaps can be looked at block by block (`_heapwalk`, `_fheapwalk`, `_nheapwalk`), but the near heap of a Windows program is Windows' own: there `_nheapwalk` finds no block. `_harderr` and its kin are there for DOS alone. A DOS program keeps the whole of its data segment from the beginning,
so the near heap can grow whatever else takes memory. `mbstowcs` and `wcstombs` without a place for the result count no further than they are told, and `mblen` of no bytes is -1, as with 1.52c; in 32 bits they count everything, and it is 0.

Not there in 16 bits: the tiny model, heaps in a segment of one's own (`_bheapseg`) and overlays.

## Windows' headers and import libraries

A program that includes `windows.h` needs no SDK. When `cl` cannot find a header of Windows in any of the program's folders, CodeBreaker makes it from its lists of names, types and numbers
(`config/knowledge/windows/declarations`); `link` gets the import libraries, and in 32 bits `uuid.lib` with OLE's identifiers, the same way. A header or a library the program brings itself always goes first.

**What `windows.h` includes** follows the header of the Windows 95 SDK, with the same switches:

| Defined | What it does in 32 bits |
|---|---|
| nothing | `windows.h` has RPC and OLE too (`rpc.h`, `ole2.h`) |
| `WIN32_LEAN_AND_MEAN` | Leaves out the headers a small program seldom needs, RPC and OLE among them |
| `NOGDI` | Leaves out `commdlg.h`, `winspool.h` and OLE |
| `INC_OLE2` | Has `ole2.h` even with one of the two above |
| `INC_OLE1` | Asks for `ole.h`, the older OLE, instead. CodeBreaker does not have that header: `cl` ends with C1083, `Cannot open include file: 'ole.h'` |
| `NOSERVICE`, `NOMCX`, `NOIME` | Leave out `winsvc.h`, `mcx.h` and `imm.h` |

Older 32-bit SDKs (Windows NT 3.1, Visual C++ 1.0 and 1.10) take `ole.h` unless `INC_OLE2` is defined. The 16-bit `windows.h` includes neither.

**The lists must be whole.** The last line of each says how many lines stand before it, and their checksum. A list that is missing, empty, cut off or changed ends the command with the name of the file and of its
folder; the module builds and the decompiler read the same lists and end the same way. After a change by hand, `node tools/tests/windows_lists.cjs` makes the last line anew.

## Resources

`codebreaker rc` makes a resource script into a `.res` file: in 32 bits as the RC of Visual C++ 2.0 does, in 16 bits as RC 3.11, that of 1.52c. In 16 bits it also puts the resources into a finished program or DLL, and brings its segments
into the order that Windows 3.1 loads fast, as RC does. In 32 bits `link` takes the `.res` file.

| | Switches for 32 bits | Switches for 16 bits |
|---|---|---|
| Done | `/r`, `/fo`, `/d`, `/i`, `/x`, `/v`, `/l`, `/c` with 1252, 28591 or 65001 | `/r`, `/fo`, `/fe`, `/d`, `/i`, `/x`, `/v`, `/k`, `/t`, `/l`, `/m`, `/e`, `/p`, `/30`, `/31` |
| Refused | `/s`, other code pages, and what RC does not know | What RC does not know |

`/l` is the language of the resources in 32 bits and expanded memory in 16. The script goes through WinCompiler's preprocessor, with `RC_INVOKED` defined. A message has RC's number: `a.rc(3) : error RC2104: ...` in 32 bits, `RW` in 16.

Different from Microsoft's:

- After an error there is no `.res` file. The RC of 2.0 goes on and writes one.
- Bytes that Microsoft's RC leaves to chance are 0: the last one of `DLGINCLUDE`, the end of the directory for a very short font.
- 32 bits: the data of a control in a `DIALOG` is written where it belongs, and a control behind data of an odd size in a `DIALOGEX` is aligned. RC 2.0 does neither.
- In a text over several lines, macros behind its end in the same line are replaced too.

## Module builds

`codebreaker build FILE --module` rebuilds a Windows program or DLL from the C that CodeBreaker made of it. These variables choose the compiler ([all variables](../reference/environment.md)). WinCompiler makes everything unless `CB_OWN_FRONT=0` is set; the others are off by default.

| Variable | What it does |
|---|---|
| `CB_WINCOMPILER=1` | With `CB_OWN_FRONT=0`: Open Watcom's front end reads the C and our generators make the code. A function that ours refuse is made by Open Watcom's generator, so the build goes on. |
| `CB_OWN_FRONT` | On by default; `0` builds with Open Watcom's compilers, `wasm` and `wrc`, as before December 2026. WinCompiler does the compiling: our own front end reads the C too. The linker is CodeBreaker's own either way. Nothing stands behind it: a refused function is an error, and the build puts the original's instructions in its place. Our resource compiler makes the resources. In a 16-bit build our assembler does the rest, so no other program is started. In 32 bits the original's instructions need the module's relocation table; where a function is missing and they cannot be used, or the module's data cannot be carried, the build ends with an error that names what is missing and the reason. |
| `CB_OWN_FRONT_VC=40` | The version of Visual C++ for 32-bit code, as `/vc` says it to `cl`. The instructions of C are the same for all of them; what changes is said at `/vc` |
| `CB_WINCOMPILER_OD=1` | 16-bit code is not optimized, for a module that was made so, such as Windows 95's `TWAIN.DLL` |
| `CB_OWN_CODE_WHY=1` | Names each function that our generators refuse, and why |

Which version a Windows module was made with cannot be told from its header alone: it names the linker. The first three rows are measured by linking with each, the others are read from the 636 32-bit modules of Windows 95 and what was installed with it, by the C library they use.

| Linker in the header | Comes with | Modules |
|---|---|---|
| 2.23 | Visual C++ 1.10 | 5 |
| 2.50 | Visual C++ 2.0 | 269 |
| 2.55 | Visual C++ 2.1 | 90 |
| 2.60 | Not clear: `CRTDLL`, `MSVCRT20`, one with `MFC40` | 62 |
| 3.00 | Visual C++ 4.0 (`MSVCRT40`) | 46 |
| 3.10 | After 4.0 (`MSVCRT40`, `MFC40`) | 160 |

Whichever compiler is used, a function whose C is not proved to do what the original does keeps the original's instructions.

The build's switches are turned into those of `cl` (`subsystems/Build/src/own_front.cpp`). It adds **`/NF`**, which makes an object that fits the rebuild: OMF also in 32 bits, the functions in the order of the file, no in-place expansion,
and no request for the C library's floating point. The code is made as short as possible (`/Oh`).

The C of a rebuild is not Microsoft's C: arguments come in registers that a pragma names, and some functions read their caller's frame. WinCompiler takes that too.

**The other parts of a 16-bit rebuild.** A rebuilt Windows 3.1 module is more than C. CodeBreaker makes the other parts itself too, where `CB_OWN_FRONT=0` starts Open Watcom's programs. Each is also a command:

| Part | Made by | Command |
|---|---|---|
| Functions that keep the original's instructions, written in MASM's words | `own_assembler` of `subsystems/Toolchain`, over [x86asm](../design/compiler-tools.md#x86asm-the-assembler) | `codebreaker assemble PIECE.asm --target i86` |
| Resources, in 16-bit and 32-bit builds | WinCompiler's [resource compiler](#resources) | `codebreaker rc --target i86 --module /fo MODULE.res MODULE.rc` |
| The program or DLL | [CodeBreaker's linker](../design/compiler-tools.md#codebreakers-linker) | `codebreaker link @m.lnk` |

The assembler reads what the module builds write, not everything that MASM knows: another directive is an error with its line. No build needs anything of Open Watcom's folder (`CB_OPENWATCOM` may name an empty one): the few routines that the code calls (multiplying and dividing 4-byte integers, huge pointers and the like) are ours, and the declarations of Windows are the ones that CodeBreaker carries. Where the other builds (DOS, drivers, 32 bits) name its assembler, `wasm`, they get our own, [masm](../design/compiler-tools.md#masm-the-assembler-for-files), which runs inside CodeBreaker. In 32 bits our routines are the arithmetic of 8-byte integers, the stack of large functions, exceptions of Windows and of C++, run-time types, and the mathematics (`pow`, `fmod`, `sin` and the others, with the results of Visual C++ 2.0's library); there are none for the thread's own variables.

`--module`, the first argument of `rc`, says that CodeBreaker wrote the script: a name in quotes keeps its letters, each memory word counts as it stands, and the font of a dialog may name a character set. In 32 bits `/c 28591` or `/c 65001` says how the texts are written.
Of 1,682 resources of 78 modules of Windows 11 and Visual C++ all came back from the 32-bit script: 1,510 with the same bytes, the others with images under new numbers or other blanks. With Open Watcom's compiler 1,140 have the same bytes.

**Variables that nothing sets.** In the C of a rebuild such a variable stands for something that the original had in a register or a buffer, so that function keeps the original's instructions. With `CB_OWN_FRONT=0` a build finds them by Open Watcom's warning W200. Our front end finds them with **`/NV`**, by the same rule: it only reads the file and writes one line for each, `f0001.c : never set: in_AX`.

## How it works

```text
source -> preprocessor -> parser -> typed trees -> C++ made plain C -> in-place expansion -> generator -> object -> linker
```

All of it is in `kernel/Core.BuildTools/src/build`. A generator takes a function whole or refuses it, and says why.

| Folder | What it does |
|---|---|
| `front` | `command_line`, `link_line`: the switches. `preprocessor`, `parser`, `parse_*`, `expressions`, `types`, `layout`: C. `warnings`, `mismatches`, `pragma_form`, `ways_out`, `uninitialized`: what is said of code that looks wrong. `inline_expansion`, `unreachable`: before code is made. `lower`, `lower_whole`: a function's tree for the generators. `module`: chooses the generator and puts the object together. `omf_file`, `coff_file`, `code_view`: what is written. `assembler`: `_asm`. `link_command`, `link_command16`, `link_words`: LINK. `librarian`, `librarian16`, `archive`, `library_dictionary`: LIB. `dll_definitions`, `dll_library`, `dll_exports`, `object_writer`: the library and the exports of a DLL. `link_exports`: the exports of a link and the `.exp` file. `import_librarian16`: IMPLIB. |
| `front/cplusplus` | What only C++ has. `lookup`, `classes`, `templates`, `overloads`, `conversions`: the language. `class_layout`, `class_members`, `implicit_members`, `member_pointers`: classes. `names`, `linker_names`: decorated names. `lowering*`, `compiler_made`, `exception_tables`: C++ made plain C, so that the generators never see any. |
| `codegen16` | 16-bit code. `floats`, `simplify`, `factors`, `in_order`, `string_loops`, `step_pointers`, `repeated`: before instructions are chosen. `lower`, `switches`: instructions. `arriving`, `kept`, `in_place`, `allocate`, `spill`: registers. `tidy`, `shorter`, `shared_numbers`: afterwards. `machine`: the bytes. `quick*`: code that is not optimized. `small_steps`: any function, one value at a time, when nothing better works. |
| `codegen32` | `codegen32`: the optimizing generator, for integers and pointers. `whole`: the complete one, for `/Od`, floating point, `__int64`, records as values, `__try`, C++ unwinding and whatever the other refuses. `whole_strings`, `whole_loops`: what is done for its loops before. `shorten`: gives its code registers. |
| `rc` | The resource compiler. `preprocess`, `script_text`, `reader`: the script. `menu`, `dialog`, `images`, `version_info`, `data`: the statements. `resource_file`: `.res` files. `bind`: resources into a 16-bit program. `command_line`, `command`, `messages`: RC. |
| `link` | The linker ([compiler tools](../design/compiler-tools.md#codebreakers-linker)) |
| `masm` | The assembler for files, for `.asm` sources and what the builds write ([compiler tools](../design/compiler-tools.md#masm-the-assembler-for-files)). `reader`: lines, macros, conditions. `expressions`, `directives`, `data`, `procedures`: the language. `instructions`: over [x86asm](../design/compiler-tools.md#x86asm-the-assembler)'s encoder. `object_file`: OMF. |

The rules the generators follow to make Microsoft's instructions are on a [page of their own](own-compiler-rules.md).

## Different on purpose

**C and its code**

- Where Microsoft's code is wrong ours is right. Examples in 16 bits: `*p * *q` of two longs in memory, the value of an assignment to a signed bit field without optimization, `strcpy` between a global and a local when the stack is outside the data segment, and what `_alloca` gave, which Microsoft's frees at the next call when the function has no variables in its frame.
- One fault of Microsoft's is kept, for the sake of the same code: with `/Oe` (it is in `/Ox`, `/O1` and `/O2`) `p->q` is not read again after a store to a global, even where that store changes it. Module builds (`/Oh`, `/NF`) and code that Open Watcom's front end reads do read it again.
- A `float` result is rounded to `float` in 32 bits, also without `/Op`. Visual C++ may keep more digits, so a printed number can differ at its end.
- With `/O1` a read that nobody uses stays inside `__try`, since it may fault.
- `/Oh` code is shorter than Microsoft's.
- `L"\x83"` and the like go through the code page of Western Windows (1252) in 32 bits, on every computer. Visual C++ takes the page of the Windows it runs on. In 16 bits a byte is
  widened as it is, as 1.52c does.
- `L"a\0b"` has all its characters in 16 bits, too. 1.52c ends the text at the first 0.

**C++**

- Objects made for one expression live as long as the C++ standard says; Visual C++ 2.0 destroys some earlier.
- Calling a destructor by hand never frees the object.
- `f(const int)` overrides a virtual `f(int)`, as the C++ standard says: `const` of a parameter itself is not part of the function's type. To Visual C++ 1.52c, 2.0 and 4.0 it is another function.
- In 16 bits a pointer to a member of 4 bytes or more comes back as with 1.52c: in DX:AX, in a static place, or in a near place of the caller. For `_pascal` functions and usual member functions 1.52c does not agree with itself: its callers hand over that place, its functions do not know of it and read their arguments wrong. Ours takes the place, so 1.52c's code can call our functions there, but ours cannot call 1.52c's.

**Linker**

- Options that are not done are errors where LINK would do them, never silence.
- An import table's names have the numbers 1, 2, 3 beside them, where LINK writes their places in the DLL. Windows searches when the number does not fit.
- `/VXD` writes no `.exp` file. When exports are missing no `.lib` and `.exp` are left behind.
- `/MERGE:.bss=.data` leaves the data without a value out of the file; LINK writes zeros.

## What is missing

- **16 bits:** bit fields of 8-byte integers. P-code, overlays, huge arrays of far classes.
- **32 bits:** `__try` in a function that also destroys C++ objects, `_alloca` in a `catch`, thread variables with `/NF`, far pointers.
- **C++:** `using` directives and overloads joined by `using` are simple only. After some errors only the first is said.
- **Debugging:** no `.pdb`; with optimization a variable's place is told only when it has a single one.
- **Browse files and precompiled headers** are not written.

## How it is checked

Nothing here needs Microsoft's compiler: what it made of our test programs is recorded beside them.

```powershell
.\Build.cmd msvc Release cb_compiler_compare
build\msvc\Migrated\bin\Release\cb_compiler_compare.exe subsystems\Build\tests\testdata\compiler16 --front
```

| Check | What it does |
|---|---|
| `cb_compiler_compare FOLDER` | Compares each function's bytes with Microsoft's. `--front`: with our own front end. `--32 vc20` or `--32 vc40`: 32 bits. `--record FOLDER`: records again, with a Microsoft compiler in that folder. `agreed.txt` lists what must stay the same. |
| `cb_compiler_compare --programs FOLDER` | Runs whole small programs in the emulator and compares their results with the recorded ones |
| `cb_compiler_compare --run FIRST COUNT` | Makes random C programs and compares what they do with Open Watcom's compiler, or with Microsoft's (`--judge FOLDER`) |
| `cb_compiler_compare --run FIRST COUNT --kind KIND` | Random programs that work out their own results, so no other compiler is needed. `KIND` is `inline`, `chains`, `huge`, `records`, `conventions`, `bitfields`, `wide`, `floats`, `switches`, `alloca`, `unreachable`, `endings`, `jumps` (gotos and cases into the middle of loops and switches), `longs` (4-byte integers that are stored, compared at once and then wanted by halves) or `all`. Works with `--32`, `--level`, `--front`, `--switches` and `--whole`; with `--judge`, Microsoft's compiler is checked too. |
| Tests `front_*`, `compiler_compare.`, `compiler_run.`, `program_run16.` | The front end, the linker's options and messages, and the checks above, small |

**What has run**

- 215 samples that come with Visual C++ 2.0, built and linked: their section tables are the same as LINK's. They were not run. Of 80 samples of 1.52c, 76 programs have the relocations that LINK writes; the other four differ in the number of marks for the coprocessor. (Five DOS programs were only linked: their lengths differ.)
- MFC 3.0: 145 of 148 sources compile as a static library, and all 111 as a DLL.
- The headers of 1.52c (153) and 2.0 (294) are read without an error.
- Resource scripts, against Microsoft's RC: of 165 of 1.52c's samples 159 give the same `.res` file, of 267 of 2.0's 245 (five differ in the byte of `DLGINCLUDE`); the rest are refused by both. Of 194 bindings of small 16-bit programs 193 are the same, byte for byte.
- Two small projects with a library, one for 32 bits and one for DOS, are built by the `nmake` of Visual C++ 2.0 and run.

**What has not been tested**

- 16-bit programs outside CodeBreaker's emulator: Windows 3.1, Windows 95 and real DOS.
- Debug information in a debugger, the speed of the code, exceptions that pass through `_pascal` functions, MFC with Unicode or in debug form.
- Resource scripts in Japanese, Chinese or Korean code pages, and `/c 65001` against Microsoft's.
- How GCC and Clang build it, beyond checking the syntax.
