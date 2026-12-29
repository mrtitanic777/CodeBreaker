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
**Faults of the generator itself, corrected here** (each in a commit of its own, with a test; from 2026-12-28 on):
`codegen/tree/treefold.cpp` (`FoldMod`): the rest of two constants without a sign was worked out with 64 bits, so that `(unsigned)-1 % 11` was that of a longer number.
`codegen/optimize/peepopt.cpp` (`KeepsValue`): a `signed char` or `short` made a wider `unsigned` and then a longer one still was sign-extended all the way, as if the
step between were not there (`(unsigned long)(unsigned)c` with a negative `c`).
`codegen/select/verify.cpp` (`IsUnsignedDiv`): an unsigned division whose divisor turned out to be a power of two only after constants were carried on
(`unsigned b = 16; return a / b;`) was made with an arithmetic shift, wrong for the upper half of the numbers.
The same in `FoldMod` for numbers with a sign: each constant is taken as a number of the type first (`unsigned a = 65280; return (int)a % b;`).
`codegen/tree/foldins.cpp` (`ConstOfClass`), `codegen/x86/i86/i86conv.cpp`, `codegen/x86/386/386conv.cpp`: a constant that was made wider late kept the sign of its first type,
so that `int a = -1; unsigned b = 3; return a / b;` divided 0xFFFFFFFF by 3 and stopped with a divide error (seen with 16 bits only).
`codegen/tree/treefold.cpp` (`FindBase`): `==` and `!=` left out conversions that change the sign also below one that makes the number wider
(`a == (signed char)b` with two `unsigned char` was `a == b`).
`front/expr/cfold.cpp` (`UnsignedOperand`): with a 16-bit `int` a negative constant beside an unsigned one was taken with 32 bits (`65520U == -16` was 0,
`-16 / 1000U` was 35127).
`front/expr/cfold.cpp` and `codegen/tree/treefold.cpp`: `(-2147483647L - 1) / -1L` stopped the compiler itself with a divide error.
`codegen/ir/temps.cpp` (`ResultUnused`): a comparison of a `volatile` local whose result nobody reads stopped the compiler with internal error 30, for the 386 with
16 and 32 bits (`if (g) p = (v < a[1]);`): it was made to do nothing, and its SETcc was still to be written to a place that was not there.
Every individual change, with its date and author, is in the Git history of this folder
(`git log -- kernel/Core.BuildTools/src/build/x86cc`) and of the fork.

Open Watcom's licence applies to the Open Watcom files and to the changes made to them; CodeBreaker's licence
statements do not alter or restrict it (section 2.1(b) of the licence).
