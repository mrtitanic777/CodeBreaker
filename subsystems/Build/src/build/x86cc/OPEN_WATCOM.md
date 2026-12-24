# Open Watcom notice (x86cc)

This folder holds Open Watcom's C compilers (wcc for 16-bit x86, wcc386 for 32-bit x86), built as libraries of
CodeBreaker's programs. They are Covered Code under the Sybase Open Watcom Public License version 1.0
(`LICENSE.txt` in this folder). The original files keep their Exhibit A notice (the "Copyright (c) 2002-... The Open
Watcom Contributors / Portions Copyright (c) 1983-2002 Sybase, Inc." header).

**Where the source is.** The complete source of these compilers, with every change CodeBreaker made, is this folder:
it is in the repository (https://github.com/mrtitanic777/CodeBreaker, `subsystems/Build/src/build/x86cc`) and in every CodeBreaker
download (`subsystems\Build\src\build\x86cc`). The Open Watcom tree they came from is the fork
https://github.com/mrtitanic777/open-watcom-v2 (branch `codebreaker`), itself from
https://github.com/open-watcom/open-watcom-v2. The executables `codebreaker.exe`, `cb_lane_worker.exe`,
`cb_observe_worker.exe` and `cbsdk.dll` contain this code in object form.

**What was changed, and when.** Changes made by CodeBreaker from 2026-11-20 on: the compilers are built in-process
as libraries instead of as separate programs; every global is renamed per target (`cbnames.h`, written at configure time from `generated/common/cbnames.txt`)
so wcc, wcc386 and the linker can live in one program; the host `x86cc.cpp` drives the compiler the way `wcc.exe`'s
driver does; and the files CodeBreaker added (`x86cc.*`, `l2body.hpp`, `generated/`, the CMake files, and the replay tools in `subsystems/Build/src/build/replay`)
are CodeBreaker's own. Every individual change, with its date and author, is in the Git history of this folder
(`git log -- subsystems/Build/src/build/x86cc`) and of the fork.

Open Watcom's licence applies to the Open Watcom files and to the changes made to them; CodeBreaker's licence
statements do not alter or restrict it (section 2.1(b) of the licence).
