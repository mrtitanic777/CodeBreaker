# Open Watcom notice (x86link)

This folder holds Open Watcom's linker (wlink) and the parts of its support libraries it uses (orl, wres, dwarf,
rc, lib_misc, watcom), built as a library of CodeBreaker's programs. They are Covered Code under the Sybase Open
Watcom Public License version 1.0 (`LICENSE.txt` in this folder). The original files keep their Exhibit A notice
(the "Copyright (c) 2002-... The Open Watcom Contributors / Portions Copyright (c) 1983-2002 Sybase, Inc." header).

**Where the source is.** The complete source of this linker, with every change CodeBreaker made, is this folder: it
is in the repository (https://github.com/mrtitanic777/CodeBreaker, `kernel/Core.BuildTools/src/build/x86link`) and in the
"Source code" of every release. The Open Watcom tree it came from is the fork
https://github.com/mrtitanic777/open-watcom-v2 (branch `codebreaker`), itself from
https://github.com/open-watcom/open-watcom-v2. `Core.dll` contains this code in object form.

**What was changed, and when.** Changes made by CodeBreaker from 2026-11-20 on: the linker was rewritten into typed
C++ in module folders (`base`, `directives`, `fixups`, `formats`, `layout`, `link`, `map`, `messages`, `objects` and the
others), its state passed as one object instead of globals, and it runs in-process instead of as `wlink.exe`; the
replay tools (`subsystems/Build/src/build/replay`) and the CMake files are CodeBreaker's own. On 2026-12-29 the linker
learned to place the COMDATs of an OMF object that name no segment (`symbols/wcomdef.cpp`, `symbols/wcomdef.h`,
`driver/wlink.cpp`): it makes the segments COMDAT_SEG1, COMDAT_SEG2 and so on for them. On the same day a fixup of a segment alone
stopped adding the displacement of its target to the segment (`objects/omfreloc.cpp`). And CodeView lines name the source an object
says it was compiled from, and those of Microsoft's COFF objects are counted from the function's beginning; the list of segments
there leaves out the empty ones it does not count. With OPTION LIKELINK, OPTION UNUSEDCOMDATS works for 16 bits too: a COMDAT
that no object names as an external one is left out; and a named backpatch record may name a static function, or one left out (`debuginfo/dbgall.cpp`,
`debuginfo/dbgcv.cpp`, `directives/common.cpp`, `objects/objomf.cpp`, `objects/objorl.cpp`, `objects/objstrip.cpp`, `support/orl/coff/c/cofflwlv.cpp`, `support/orl/coff/c/coffentr.cpp`). A 32-bit program with CodeView information got a table of the frames that have no EBP, from the `.debug$F` sections of its objects (`objects/objorl.cpp`, `formats/pe.cpp`,
`debuginfo/dbgall.cpp`, `link/link.hpp`). On the same day the linker
learned the options MERGESECTION, FIRSTCOMDAT, HEADERCOMMENT and NOOBJECTEXPORTS; and with OPTION LIKELINK32 it takes exports that are passed on to another
DLL, the marks DATA and CONSTANT, a stub as it is and VxDs in the form of Microsoft's LINK 2.50, lists the exports in a form of its own, and leaves
out communal variables that nothing refers to (`directives/common.cpp`, `directives/os2.cpp`, `formats/flat.cpp`, `formats/os2.cpp`, `formats/output.cpp`, `formats/output.h`,
`formats/pe.cpp`, `layout/autogrp.cpp`, `layout/distrib.cpp`, `layout/objcalc.cpp`, `link/link.hpp`, `messages/lnkerror.msg`, `messages/wlmsgs.rh`, `objects/objorl.cpp`,
`symbols/impexp.cpp`, `symbols/impexp.h`, `symbols/objpass1.cpp`).
CodeView's list of lines
names every source file that a module's code comes from, each with its runs of code, for all segments of the module (`debuginfo/dbgcv.cpp`,
`debuginfo/dbgcv.h`, `debuginfo/dbgcomm.h`, `debuginfo/dbgall.cpp`, `link/objstruc.h`, `objects/objorl.cpp`, `support/orl/coff/c/cofflwlv.cpp`), and an element asked for
empty is cleared whole, whatever its size (`base/carve.cpp`). The names of the jumps to functions of DLLs stand in the place that is
counted for them, not over the names of the modules after it (`debuginfo/dbgcv.cpp`, `formats/pe.cpp`). On 2026-12-30 the table of a library's pages
got memory of its own, as OPTION ELIMINATE gives the blocks of the first pass back while libraries are still read (`base/mixcache.cpp`; `base/cache_check.cpp` and
`base/cache_check.hpp` are CodeBreaker's own, for the test of it). Every individual change, with its date and author,
is in the Git history of this folder (`git log -- kernel/Core.BuildTools/src/build/x86link`) and of the fork.

Open Watcom's licence applies to the Open Watcom files and to the changes made to them; CodeBreaker's licence
statements do not alter or restrict it (section 2.1(b) of the licence).
