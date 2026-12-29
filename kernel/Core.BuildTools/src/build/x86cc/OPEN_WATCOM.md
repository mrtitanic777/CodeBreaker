# Open Watcom notice (x86cc)

This folder holds Open Watcom's C compilers (wcc for 16-bit x86, wcc386 for 32-bit x86), built as libraries of
CodeBreaker's programs. They are Covered Code under the Sybase Open Watcom Public License version 1.0
(`LICENSE.txt` in this folder). The original files keep their Exhibit A notice (the "Copyright (c) 2002-... The Open
Watcom Contributors / Portions Copyright (c) 1983-2002 Sybase, Inc." header).

**Where the source is.** The complete source of these compilers, with every change CodeBreaker made, is this folder:
it is in the repository (https://github.com/mrtitanic777/CodeBreaker, `kernel/Core.BuildTools/src/build/x86cc`) and in every CodeBreaker
download (`kernel\Core.BuildTools\src\build\x86cc`). The Open Watcom tree they came from is the fork
https://github.com/mrtitanic777/open-watcom-v2 (branch `codebreaker`), itself from
https://github.com/open-watcom/open-watcom-v2. `Core.dll` contains this code in object form.

**What was changed, and when.** Changes made by CodeBreaker from 2026-11-20 on: the compilers are built in-process
as libraries instead of as separate programs; every global is renamed per target (`cbnames.h`, written at configure time from `generated/common/cbnames.txt`)
so wcc, wcc386 and the linker can live in one program; the host (`../tools/compilers.cpp`) drives the compiler the way `wcc.exe`'s
driver does; and the files CodeBreaker added (`x86cc.*`, `l2body.hpp`, `generated/`, the CMake files, and the replay tools in `subsystems/Build/src/build/replay`)
are CodeBreaker's own. From 2026-12-27 on `front/output/own_code.*` (reads a function's tree) and `codegen/object/own_object.cpp` (writes its code to the object file)
hand functions compiled with `-zmsc` to CodeBreaker's own code generator, `../codegen16`, which holds nothing of Open Watcom's; from 2026-12-28 on
`front/output/own_code_386.cpp` and `codegen/object/own_object_386.cpp` do the same for 32-bit functions (`-zmsc`, `-zmss`) with `../codegen32`.
On 2026-12-28 a fault of the generator itself was corrected in `codegen/optimize/peepopt.cpp` (both targets): a `signed char` or `short` made an
`unsigned short` and then an `int` was sign-extended all the way, as if the step in between were not there (`unsigned short v = *p; return v + 128;` with a
negative `*p`); `KeepsValue` now says which two conversions may be made one.
The same day in `codegen/select/verify.cpp` (both targets): an unsigned division whose divisor turned out to be a power of two only after
constants were carried on (`unsigned b = 16; return a / b;`) was made with an arithmetic shift, wrong for the upper half of the numbers.
Every individual change, with its date and author, is in the Git history of this folder
(`git log -- kernel/Core.BuildTools/src/build/x86cc`) and of the fork.

Open Watcom's licence applies to the Open Watcom files and to the changes made to them; CodeBreaker's licence
statements do not alter or restrict it (section 2.1(b) of the licence).
