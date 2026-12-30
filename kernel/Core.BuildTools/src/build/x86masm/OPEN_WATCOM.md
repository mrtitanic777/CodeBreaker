# Open Watcom notice (x86masm)

This folder holds Open Watcom's assembler (wasm), built as a library of CodeBreaker's programs. It is Covered Code under the Sybase
Open Watcom Public License version 1.0 (`LICENSE.txt` in this folder). The files that came from Open Watcom keep their Exhibit A notice
(the "Copyright (c) 2002-... The Open Watcom Contributors / Portions Copyright (c) 1983-2002 Sybase, Inc." header).

**Where the source is.** The complete source of this assembler, with every change CodeBreaker made, is this folder and the files
of `../x86cc` named below: it is in the repository (https://github.com/mrtitanic777/CodeBreaker,
`kernel/Core.BuildTools/src/build/x86masm`) and in every CodeBreaker download (`kernel\Core.BuildTools\src\build\x86masm`). The Open
Watcom tree it came from (`bld/wasm`) is the fork https://github.com/mrtitanic777/open-watcom-v2 (branch `codebreaker`), itself from
https://github.com/open-watcom/open-watcom-v2. `Core.dll` contains this code in object form.

**What was changed, and when.** On 2026-12-29 CodeBreaker made typed C++ of the C source, without the files wasm does not need for
assembling:

- What was in globals is in one object (`run.h`), and what a file kept in statics is a part of that object, so that several runs can go
  in one process, one after another or at once on threads of their own. `setjmp` and `longjmp` became an exception.
- The memory, the files, the messages, the options and the run itself are CodeBreaker's own (`base.h`, `memory.cpp`, `files.*`,
  `messages.*`, `run.*`, `assembler.*`; `asmerr.cpp` is for the most part new). The object is made in memory and written at the end.
- Files of options (`@file`) are not read, and neither is the variable `WASM`; `-?` gives one line. The banner says that the assembler is a part
  of CodeBreaker.
- The table of the instructions (`asm/asminsd.h`), the operands (`asm/asmopnds.h`), the first part of the messages (`asm/wasmc.msg`)
  and the kinds of floating-point fixups (`support/fppatch.h`, `support/fppatche.h`, `support/pcobj.h`) are those of `../x86cc`.

**Why there are two.** `../x86cc/asm` is the assembler inside the C compilers, made from the same source with other conditions: its
tokens have other numbers, its symbols and instructions are other structures, it works on the compiler's state, and it has none
of the directives, macros and segments. What is the same in both is shared, as listed above; about half of the lines of the rest differ.

Every individual change, with its date and author, is in the Git history of this folder
(`git log -- kernel/Core.BuildTools/src/build/x86masm`) and of the fork.

Open Watcom's licence applies to the Open Watcom files and to the changes made to them; CodeBreaker's licence
statements do not alter or restrict it (section 2.1(b) of the licence).
