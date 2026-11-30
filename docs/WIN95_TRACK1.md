# Track 1: Windows 95 from authored source, the CodeBreaker side (plan)

Plan of 2026-11-28, from the audit (docs/WIN95_AUDIT.md, section 9). The Windows95 tree is not changed by this work: CodeBreaker
is changed so that what `codebreaker build` writes for a boot module is source worth keeping, and section 4 lists what would then
go into the tree (a proposal for Logan, not done here).

## What is CodeBreaker's to fix, in the audit's order

| gap | what CodeBreaker changes | how it is proved |
|---|---|---|
| A1 + C3: the boot form is not kept, the recipes are Microsoft C with dead paths | `build` writes, beside its working files, the module's **source form**: one folder that holds only the module's sources (C per function, the assembly pieces, the data, the header, the definition and resource files) and a recipe for OpenWatcom's own `wmake` (wcc, wasm, wlink, every flag the build used, no absolute path) | the source form, copied alone to another folder and made there with `wmake`, links an image byte-identical to the build's (so it is the image `regress` boots) |
| C1: KERNEL and other imports called by ordinal (`KERNEL_18`) | the source form calls each import by the name its exporting module gives it, spelled as the SDK headers spell it (`GlobalLock`); the import directive keeps the ordinal | the same byte-identical rebuild (a name changes no code) |
| C1: 83% of the C functions are `sub_<seg>_<off>` | the source form names a function by the name the corpus symbol store, the module's own tables or another module with the same body give it (`symbols::names::Namer`, docs/NAMING.md), where the name is free | the same rebuild; the share of named functions on the boot set |
| C1: every parameter is `a<N>`, locals in `codebreaker_frame`, types `xunknown` | the decompiler is given the SDK's prototype of a 16-bit export (the 16-bit headers' declaration: types and names) where its argument bytes agree with the function's own `retf N`, so the body reads typed, named parameters | the module compiles (OpenWatcom), the gate and `regress all15` pass, the share of `a<N>` parameters falls |
| C2: undeclared decompiler temporaries, SDK types not declared | for the boot set the build's own header already declares everything (its C compiles); the measure counts the source form's files that compile alone. The 1,574 failing files of the tree are the old pipeline's output: replacing them is A2 (the current engine's output), not a fix to that output | compile of every C file of the source form alone, with OpenWatcom |

Not CodeBreaker's to fix here, or not this track's first step: B1 (Setup's seven programs in C), B2 (packing and register
contracts), B3 (the hand-assembly classification), C4 (VxD names), D, E. The source form carries what B2 leaves as
assembly as assembly, with its recorded reason as the piece's first comment, as the build writes it now.

## The measure

`work/win95-track1/measure.py` (a working script, not part of CodeBreaker) reads a module's source form, or the build folder
when there is none, and counts, per module and for the boot set (the 15 MINI.CAB modules):

* C functions, and those named (not `sub_<seg>_<off>`)
* parameters, and those that are `a<N>` / `param_<N>`
* calls of an import by number (`KERNEL_18(`, `LZEXPAND_2(`)
* functions with a `codebreaker_frame`, and uses of an `xunknown` type
* C files, and those that compile alone with OpenWatcom (wcc, the build's flags)
* a recipe that names OpenWatcom and no absolute path; the image it makes is byte-identical to the build's

Baseline: the build folders of 2026-11-23 (the audit's numbers) and this checkout's build before the change.

## Steps (each committed when proven)

1. This plan and the measure's baseline.
2. The source form and its wmake recipe (the build records each object's tool and flags as it makes it).
3. Imports by name and recovered function names in the source form.
4. SDK prototypes for 16-bit exports in the decompiler (typed, named parameters).

Results and the proposal for the tree: section 4 below, filled in as each step lands.

## 4. Results and the proposal for the Windows95 tree

### Steps 2 and 3 (2026-11-28): the source form, imports by name, SDK parameter names

`build` now writes `<build folder>/source/` for every 16-bit module it links (build/source_form.cpp): the sources of every object
the link uses, each as it was when that object was made (FunctionBuilder and the assembler note the tool, options and text of
each object they make), one `m.h`, the `.def`, the public header, the resource script and its files, the DOS stub, an `m.lnk`
without absolute paths and a `makefile` for OpenWatcom's `wmake`. A C piece holding one function is named after it
(`s03/GETFILERESOURCESIZE.c`, not `s03/f0000.c`). In it:

* an import called by number is called by the name its exporting module gives it, spelled as the SDK spells it
  (`KERNEL_18(h)` -> `GlobalLock(h)`, `LZEXPAND_2` -> `LZOpenFile`); the import directive keeps the number
  (`import _GlobalLock KERNEL.18`);
* a `sub_<seg>_<off>` function takes the name `codebreaker names` gives it (the symbol store, symbol files, runtime-library
  signatures, the same body elsewhere), where the name is free;
* an export's `a<N>` parameters take the SDK header's names where the words line up (Pascal order: the last parameter is
  `a1`); a far pointer the decompiler split in two is `<name>_off` / `<name>_seg`.

`codebreaker build <module> --check-source` makes the form with `wmake` in a copy and compares the image byte for byte.

Proof, on the 15 MINI.CAB modules (this checkout's own state; work/win95-track1/):

* `regress all15 --runs 1`: PASS before the change (t1base, 16m19s) and after it (t1form, 11m38s);
* the source form of all 15, copied alone and made with stock `wmake`/`wcc`/`wasm`/`wlink`/`wrc` from PATH: the image is
  byte-identical to the build's `m.dll` for all 15 (KRNL386's delivered file then has the build's whole-file length patch on top,
  3 bytes of the MZ header: a CodeBreaker step, not a tool's);
* cb_tests_build `build.source_form.*` 4/4.
* `tools\gate.cmd` (a full run: this worktree had no passing gate on record): cb_tests 6,806 passed, 0 failed in 16 shards
  (shard 0 hit the gate's time limit under the 8-job load; alone it passes, 454/454 in 16 minutes); command cases 152 passed,
  15 known, 1 failed: `settings`, which fails the same way with this checkout's unchanged exe (the order of the settings this
  worktree's settings.json gives), so it is not this change's.

Measure (work/win95-track1/measure.py; the build folders before, the source forms after):

| | before (2026-11-23 and HEAD alike) | after |
|---|---:|---:|
| imports called by number (distinct) | 450 | 18 |
| call sites of an import by number | 967 | 1 |
| C functions named (not `sub_`) | 138 of 808 (17%) | 138 of 808: the 14 functions the symbol store names (GDI 5, COMM 4, LZEXPAND 4, VER 1: runtime-library helpers such as `_aFlshl`) are assembly pieces; their callers in C now call them by those names |
| parameters `a<N>` | 2,268 of 2,268 (100%) | 2,219 (97.8%): 52 of the exports' parameters named from the 16-bit SDK headers (VER 38, KRNL386 5, GDI 3, USER 3; the rest: headers without parameter names, words that do not line up, or not Pascal) |
| a recipe that names OpenWatcom, no absolute path, rebuilds the image | 0 of 15 | 15 of 15 |
| `codebreaker_frame` functions / `xunknown` uses | 54 / 2,140 | unchanged (decompiler) |

### Not done, and why

* Step 4 (the decompiler typing a 16-bit export's parameters from the SDK prototype, `P` lines for NE descriptions) is not done:
  it changes the code every boot module is compiled from, so it needs the gate and `regress all15` again, and the 16-bit text
  passes (decompile/c_text_win16.cpp and others) read parameters by their `a<N>` names (word slots). The source form's renaming
  gives the names now without changing a byte; the types (`int2` halves of a far pointer, `codebreaker_frame`, `xunknown`) are the
  decompiler's and stay until that step.
* Internal function names: the symbol store names few of the boot modules' `sub_` functions (VER: its runtime-library helper
  only). That is data (`codebreaker names --set`, accepted proposals), not code: every name given there now reaches the source form.
* The 1,574 tree files that do not compile (C2) are the September pipeline's output; the fix is to replace them with this
  output (A2), not to patch them.

### Proposal for the Windows95 tree (for Logan; nothing of it is done here)

1. For each of the 15 MINI.CAB modules, replace the shell folder (`core/kernel`, `core/gdi`, `core/user`, `drivers/...`, `base/ver`,
   `base/lzexpand`, ...) with the module's source form from `codebreaker build <module> --check-source`: the C pieces, the asm
   pieces, `m.h`, `m.lnk`, `makefile`, the `.def`, the public header, the `.rc` and `res/`, `stub.exe`. Commit only after
   `--check-source` says "wmake makes the same image" and `regress all15` passes on the same build.
2. Delete each replaced folder's `build.mk` (Microsoft C flags, paths into a folder that no longer exists) and its generated
   `STATUS.md`; the `makefile` is the recipe. lz32 and lzexpand keep their `RECOVERY.md` and `owbuild.json` until the source form
   replaces their curated C (lzexpand's form is the build's, not the curated text).
3. Add a `RECOVERY.md` per module generated from the build's report and `module.l2.json` (what is C, what is assembly and why,
   what is named from where), as the Reconstruction Standard asks.
4. Then the Setup programs (`regress setup` builds them all assembly) the same way, and the rest of the tree as the engine's
   output (A2), module by module.

### Done in the tree (2026-11-28, Logan approved steps 1 to 3)

Windows95 commit 32c1b125: 14 of the 15 MINI.CAB modules in their source form with a generated RECOVERY.md, build.mk and
STATUS.md removed (core/kernel/KRNL386, core/gdi, core/user, drivers/keyboard (new), vga, system, msmous31, nomouse, lmouse31,
sound, comm, unsorted/MINIKBD, base/ver, base/math/WIN87EM). Proof: regress all15 PASS on the same build, --check-source "same
image" for all 15, each tree folder made alone with wmake links the build's image. LZEXPAND is left as it is: its curated C is the
readable bar the build's form does not reach yet; replacing it is Logan's call (2026-11-28: keep it; it is the standard).

## 5. The curated C as the standard: the gap, measured (2026-11-28)

Logan: the hand-written files are the quality standard the decompiler's output is held to. `codebreaker source-score <curated
folder> <source form>` (build/source_score.cpp, tests build.source_score.*) pairs each function of the curated C with the source
form's function of the same place -- by name (an export), by address (a curated function still named FUN_<seg base>_<offset>), else in
order within the segment the curated folder's DECOMPILE_MANIFEST.json gives its file -- and counts, on both sides of every pair, what
makes the difference. A kind's gap is the sum of its metrics' gaps (generated over curated where lower is better, curated over
generated where higher is better, the difference where the curated count is the target). Rerun:

    codebreaker source-score <Windows95>/base/lzexpand <state>/build/lzexpand.dll/source --pairs

LZEXPAND is the only boot module with curated C. LZ32 (curated too) is a 32-bit module the boot set does not build, so it has no
source form to score yet. The curated LZEXPAND is of a fuller build than MINI.CAB's (its segments 10 and 11 lay out differently):
20 of its 31 functions pair (12 by name, 8 by order); the score lists the rest as unpaired.

### Before (the source form of master 2c435b2e5)

| kind | gap |
|---|---:|
| names | 1,280 |
| types | 992 |
| expressions | 832 |
| constants | 448 |
| comments | 168 |
| files | 21 |
| control | 4 |

| metric | curated | generated |
|---|---:|---:|
| **names** | | |
| a local named by the decompiler (iVar1, axStack_1c, unaff_SS) | 0 | 735 |
| a global read or written by its address (`*(int2 *)0x30`) | 10 | 315 |
| a parameter `a<N>` | 0 | 204 |
| a function by its placeholder (`sub_8_00AA`) | 0 | 36 |
| a global named by its address (`g_0030`) | 0 | 0 |
| **types** | | |
| the decompiler's type names (int2, xunknown4, uint1, code) | 0 | 774 |
| the SDK's and C's types (WORD, HFILE, LPSTR, struct, int) | 200 | 18 |
| a field read as a byte offset (`(uint1 *)p + 0x16`) | 0 | 27 |
| locals packed in a codebreaker_frame | 0 | 9 |
| **control** | | |
| goto | 0 | 3 |
| while / for / do | 10 | 18 |
| return | 67 | 68 |
| **constants** | | |
| numbers in hex | 28 | 408 |
| named constants (LZERROR_GLOBALLOC) | 68 | 0 |
| **expressions** | | |
| casts | 110 | 632 |
| values taken apart or put together by words (MK_FP, `>> 0x10`, CONCAT22) | 4 | 90 |
| statements | 374 | 598 |
| **comments and files** | | |
| comments | 168 | 0 |
| C files | 11 | 32 |

Read: control flow is already the curated shape (loops and returns match; 3 gotos). The gap is names first, then types, then
expressions and constants, which are partly the same thing seen twice: every global written as a cast address is a cast and a hex
number, and every far pointer kept as two words is word-splitting and casts.

### Worked examples

**LZClose** -- control flow the same, everything else not:

    curated                                              generated (before)
    void FAR PASCAL LZClose(HFILE hf)                    xunknown2 __stdcall16far __export LZCLOSE(a1)
    {                                                    int2 a1;
        struct LZI FAR *p;                               {
        WORD handle;                                       int2 a1_00;
        if (hf < 0 || hf >= LZ_LAST_HANDLE)                int2 __far *piVar1;
            return;                                        if ((-1 < a1) && (a1 < 0x410)) {
        if (hf < LZ_FIRST_HANDLE) {                          if (a1 < 0x400) {
            _lclose(hf);                                       _lclose(a1);
            return;                                          }
        }                                                    else {
        handle = g_ahlz[hf - LZ_FIRST_HANDLE];                 a1_00 = *(int2 *)(a1 * 2 + -0x7f0);
        g_ahlz[hf - LZ_FIRST_HANDLE] = 0;                      *(xunknown2 *)(a1 * 2 + -0x7f0) = 0;
        p = (struct LZI FAR *)GlobalLock(handle);              piVar1 = (int2 __far *)GlobalLock(a1_00);
        if (p == (struct LZI FAR *)0) return;                  if (piVar1 != 0) {
        _lclose(p->hf);                                          _lclose(*piVar1);

Gaps: names (hf, handle, p against a1, a1_00, piVar1), constants (LZ_LAST_HANDLE against 0x410), the handle table
`g_ahlz[hf - 0x400]` written as an address computed by hand (`a1 * 2 + -0x7f0`: the table at 0x10, indexed by the handle less
0x400), the structure (`p->hf` against `*piVar1`).

**AllocLZBuffers** (sub_1_0000) -- globals by address:

    curated                                  generated (before)                     generated (after fix 1)
    if (g_htable != 0 || g_ring != 0)        if (*(int2 *)0x46 != 0 ||              if (g_0046 != 0 ||
        return 1;                                *(int2 *)0x44 != 0) {                  *(int2 *)0x44 != 0) {
    g_htable = GlobalAlloc(0x2040, 0x1080L); iVar2 = GlobalAlloc(0x1080,0,0x2040);  iVar2 = GlobalAlloc(0x1080,0,0x2040);
    g_getlen  = 0x8000;                      *(xunknown2 *)0x27c = 0x8000;          *(xunknown2 *)0x27c = 0x8000;
    g_putspan = (WORD)-0x8000;               *(xunknown2 *)0x276 = 0x8000;          g_0276 = 0x8000;

Gaps: globals (fix 1 names the ones every function reads alike; 0x44 is a far pointer whose halves are read as words and as one
long, so it stays an address until far pointers are recovered), the call's argument order (Pascal: the generated call lists the
words as pushed, last argument first, a DWORD as two words: `GlobalAlloc(0x1080,0,0x2040)` is `GlobalAlloc(0x2040, 0x1080L)`).

**LZSeek** -- a far pointer to a structure:

    curated                                  generated (before)
    p = (struct LZI FAR *)GlobalLock(handle);psVar3 = (s_LZSEEK_iVar5 __far *)GlobalLock(iVar2);
    if (p == (struct LZI FAR *)0)            (*(uint2 *)((char *)&psVar3 + 2)) = (xunknown2)((uint4)psVar3 >> 0x10);
        return (LONG)LZERROR_GLOBLOCK;       if (psVar3 == 0) return -6;
    else if (iOrigin == 1)                   else if (a1 == 1) {
        newpos = (LONG)p->pos;                 uStack_8 = *((uint1 __far *)MK_FP((*(uint2 *)((char *)&psVar3 + 2)),
                                                            &((s_LZSEEK_iVar5 __far *)psVar3)->f_d));

Gaps: a structure the decompiler recovers per function (`s_LZSEEK_iVar5`, fields f_d) instead of once per module (struct LZI),
the far pointer rebuilt from its halves on every use (word-splitting, casts), the parameters in Pascal order (a1 is iOrigin, a4
is hf).

### Fix 1: the data segment's globals by name

`decompile/globals16` (a pass on each function's L2 before the C back end writes it): every offset of the automatic data segment
that the module's functions read and write as one type (a store of the same width as bytes, `xunknown<n>`, counts as that type;
so does a load as bytes of an unsigned global) is a variable `g_<offset>` of that type, declared in m.h as the place it is
(`#define g_0030 (*(int2 *)0x30)`), so the compiled code is the same code. An offset read at two widths (a far pointer's halves)
stays an address.

| kind | before | after fix 1 |
|---|---:|---:|
| names | 1,280 | 1,281 |
| types | 992 | 842 |
| expressions | 832 | 682 |
| constants | 448 | 298 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Globals by address 315 -> 166; globals named by their offset 0 -> 150. The names gap does not move: the binary gives no names, so
`g_0030` is still a placeholder (a person or the symbol store names it once, later; the score counts it as one). The casts, hex
numbers and decompiler type names each address carried go with it (-150 each).

Proof: `build --check-source` says "wmake makes the same image" for all 15; 14 of the 15 images are byte-identical to the ones
regress booted before the fix (LZEXPAND among them); USER's differs (1,154 bytes: functions placed differently in their segments,
the same 40 gated), so `regress all15 --runs 1` was run on this build: PASS (4m00s, Setup to the License page). decompile area
tests 381/381 (globals16 2 new), the engine's win16 goldens 15/15, build.source_* 7/7.

### Next, by size (not done)

1. Locals (735) and parameters (204): name a local by what it holds or is passed as (the handle GlobalAlloc returns, the pointer
   GlobalLock returns, a loop's counter), and a parameter by its SDK prototype; needs the 16-bit calls in the SDK's argument order.
2. Types (774): far pointers and structures recovered once per module (struct LZI) instead of per function; the decompiler's type
   names in the period's (WORD, BYTE, DWORD) where the build's own passes no longer read them by name.
3. Calls in the SDK's order (Pascal): `GlobalAlloc(0x2040, 0x1080L)`, then constants by the SDK's names (GMEM_*), as the 32-bit
   readable pass does.
4. Tables in the data segment: `*(int2 *)(i * 2 + 0x10)` as `g_0010[i]`.

### Fix 2: the period's spelling (decompile/period16)

The decompiler's own spellings broke the no-Ghidra-syntax rule. The 16-bit build now compiles, and writes into the source form,
its C in the period's spelling: int2 -> int, uint2 / xunknown2 -> WORD, int4 -> LONG, uint4 / xunknown4 -> DWORD, uint1 /
xunknown1 -> BYTE, int1 -> char (wcc -j: signed), CONCAT22(hi, lo) -> MAKELONG(lo, hi), CONCAT11 -> MAKEWORD; m.h defines the
period's names and drops its typedefs of the decompiler's. Each is the same C type (the same expression, for MAKELONG) on the
16-bit target, so the code is the same code. The build's own passes run before the spelling and read the decompiler's; the source
form's parameter naming reads both.

| kind | after fix 1 | after fix 2 |
|---|---:|---:|
| names | 1,281 | 1,281 |
| types | 842 | 36 |
| expressions | 682 | 677 |
| constants | 298 | 298 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

The decompiler's type names in the paired functions: 774 -> 0; the SDK's and C's types 18 -> 642 (the curated has 200: its own
are fewer and wider, struct LZI and the like). Proof: `build --check-source` "wmake makes the same image" for 14 modules, and
those 14 images are byte-identical to fix 1's, which regress booted; VER's build stopped on a file another process held (its
module.l2.json) and is rebuilt in the next fix's run. decompile.period16.* 3/3 new, build.source_* 7/7, decompile area 385/385.
(That run, fix 3's below: VER's form "same image" too, and the 15 images of fix 1 to 3 byte-identical to fix 1's.)

### Fix 3: locals named for what they hold (decompile/locals16)

The decompiler plans, from each function's L2, a name for a placeholder local where its code says what it is: every value
assigned to it comes from Windows functions of one kind (the handle GlobalAlloc returns: hMem; the pointer GlobalLock returns:
lpMem; the file OpenFile or _lopen returns: hf; hwnd, hdc, hModule, hRsrc, cch, cb ...), or it steps by one in a loop whose
condition reads it (i, j, k). The import's real name comes from the exporting module's own tables (KERNEL's from KRNL386.EXE:
describe's new `export_name`, the corpus's ordinals). The registers on entry (in_AX, unaff_DS) keep their names. The 16-bit build
compiles the decompiler's names -- its text passes read some by name (a name's first letter is its type to some of them: naming
the locals before them changed USER's and GDI's code) -- and the source form writes the planned names, where the image wmake
links from the form is checked to be the build's.

| kind | after fix 2 | after fix 3 |
|---|---:|---:|
| names | 1,281 | 1,137 |
| types | 36 | 36 |
| expressions | 677 | 677 |
| constants | 298 | 298 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Placeholder locals 735 -> 591 (LZEXPAND: 24 locals named: i, j, hMem, lpMem ...; the 15 modules: 161). Proof: `build
--check-source` "same image" for all 15; the 15 images byte-identical to fix 1's; `regress all15 --runs 1` PASS on fix 2 with
the locals planned in L2 (7m57s) and on this build (4m53s); decompile.locals16.* 1/1, decompile.describe.* 20/20, engine win16 goldens
15/15, build.source_* 7/7.

### After fixes 1 to 3

| kind | before | after |
|---|---:|---:|
| names | 1,280 | 1,137 |
| types | 992 | 36 |
| expressions | 832 | 677 |
| constants | 448 | 298 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Next: calls in the SDK's order (Pascal; `GlobalAlloc(0x2040, 0x1080L)`), which the parameters' names and the SDK's constants
(GMEM_*) wait on; then far pointers and structures once per module; then the data segment's tables.

### Fix 4: calls in the SDK's order, and its constants by name (decompile/calls16)

Windows' functions are Pascal: the caller pushes the arguments first to last. The decompiler lists a call's arguments as they lie on
the stack (the last first, a DWORD or a far pointer as two words, low first), and the build declared each import `__stdcall` with an
open argument list, which pushes them again in that order. Now each import the 16-bit SDK headers declare as a Pascal (WINAPI)
function (describe's `import_declared`, the knowledge base's win16 prototypes) is, where every call of the module fits its prototype
(as many words, no parameter's words split), declared `__pascal` with the prototype's sizes (`extern DWORD __far __pascal
GlobalAlloc(WORD, DWORD);`) and called in the header's order: its two words made one (a number of both, `(DWORD)x + c` for a word and
its carry, the word alone where the high one is 0 -- the prototype widens it -- `MAKELONG(lo, hi)`, `MK_FP(seg, off)` for a far
pointer). A far pointer's two numbers stay two words (`MK_FP(0, 0x6283)`), but for the null pointer, and so do a DWORD's whose high
word is not 0 or FFFF: a number written as a pointer is a near one, which Watcom makes far with DS (MAKEINTRESOURCE's 0:6283 became
DS:6283, and a selector the back end writes as the data segment was lost in the number -- the gate caught four of USER's functions
calling FindResource, GetProfileString and an atom function so, in the first build). Two shapes keep a call as it was (the import
then stays `__stdcall` in that module): a far pointer whose segment is the number 0 and its offset not (MAKEINTRESOURCE(n): Watcom
folds `MK_FP(0, n)` to n, a near pointer, which it makes far with DS -- the gate's second find), and one that is two of the caller's
own parameters (pushed on as they came; made one it is built in registers first, longer code that no longer fit USER's fixed segment
1 for REGISTERWINDOWMESSAGE) -- those wait for far-pointer parameters (gap 2). The same words are pushed in the same order. A call the tree no longer fits when it is written (a misfit) makes the module
write that import as before, every function again. Watcom's `__pascal` symbol is the name in capitals (KERNEL_15, the form's
GLOBALALLOC): the link imports it so (module_build16, the function builder, the source form), `_name` too where assembly calls it;
data.c leaves out its own declaration of one m.h declares so.

Then the numbers: an argument where the SDK names the parameter's values (the readable pass's families, by the Win32 prototype's
parameter at the same place: GMEM_, OF_, MB_ ...) is written by its name (`GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 0x18a5)`),
and a number an export returns where its header names its results (lzexpand.h's LZERROR_: `return LZERROR_GLOBLOCK;`); m.h defines
each name it uses as its value, so the code is the same code. (0x2040 stays a number: GMEM_SHARE and GMEM_DDESHARE are both 0x2000,
and which was meant is not in the number.) The C back end writes such a far pointer, as an argument to nothing in particular, without
its cast to bytes (`lstrcmp(MK_FP(seg, off), ...)`). In LZEXPAND 13 of its 21 imports are called so; OpenFile, _lopen, _lread,
lstrcpy and the others it calls with its own parameters' words stay as they were.

    before                                         after
    hMem = GlobalAlloc(0x1080,0,0x2040);           hMem = GlobalAlloc(0x2040,0x1080);
    GlobalAlloc(*(WORD *)0x27c + 1,                GlobalAlloc(0x2040,(DWORD)*(WORD *)0x27c + 1);
      (WORD)(0xfffe < *(WORD *)0x27c),0x2040);
    lPos = _llseek(2,0,0,*param_4);                lPos = _llseek(*param_4,0,2);
    iVar2 = GlobalAlloc(0x18a5,0,0x42);            iVar2 = GlobalAlloc(GMEM_ZEROINIT | GMEM_MOVEABLE,0x18a5);
    return -6;                                     return LZERROR_GLOBLOCK;

| kind | after fix 3 | after fix 4 |
|---|---:|---:|
| names | 1,137 | 1,136 |
| types | 36 | 36 |
| expressions | 677 | 679 |
| constants | 298 | 279 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Named constants 0 -> 16, hex numbers 258 -> 255. Expressions rise by 2: a far pointer passed to Windows as two words of anything but
the caller's parameters is now one pointer put together (MK_FP 85 -> 87); the casts stay 482. The parameters' a<N> do not move:
lzexpand.h declares its functions without parameter names (the source form's export naming now looks the export up by the headers'
spelling, LZSEEK as LZSeek, which names VER's, whose header names them).

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 11 images byte-identical to fix 3's, GDI's,
USER's, VER's and LZEXPAND's differ (the calls), so `regress all15 --runs 1` on this build: PASS (5m36s; USER C 576 / gated 40, GDI 132 / 16, as fix 3); decompile.calls16.* 4/4, decompile area
389/389, build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 5: a global read as a number of either sign is one global (decompile/globals16)

The first piece of gap 2. Fix 1 named an offset of the data segment only where every function read and wrote it as one type; most of
the 166 left by address were words one function reads as int and another as WORD (0x27c: WORD 8 times, int 6). Now an offset read
and written only as numbers of one size, of either sign or as bytes, is one global of the type most of its uses have; a use of the
other sign reads it by a cast to the type it was read as (`(int)g_027c`: the same bits, the same expression), a plain store stores
into it (C converts the value), and anything that would change with the sign -- its address, ++ or --, a compound assignment -- keeps
the place. What is left by address is mostly far pointers (0x44 read as a WORD, as an int and as a DWORD: an offset and its segment
beside it at 0x46), which wait for the far pointers themselves.

| kind | after fix 4 | after fix 5 |
|---|---:|---:|
| names | 1,136 | 1,136 |
| types | 36 | 36 |
| expressions | 679 | 644 |
| constants | 279 | 210 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Globals by address 165 -> 96, globals named by offset 150 -> 219 (still placeholders: the names gap does not move), hex numbers
255 -> 186, casts 482 -> 447.

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 14 images byte-identical to fix 4's, USER's
differs, so `regress all15 --runs 1` on this build: PASS (5m13s; USER C 576 / gated 40, GDI 132 / 16, as fix 4); decompile.globals16.* 2/2, decompile area 389/389, build.source_* 7/7,
engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 6: a long and its low word are one global (decompile/globals16)

Item 1 of gap 2 begins where the code does not change. What fix 5 left by address is mostly far pointers kept as numbers: LZEXPAND's
0x44, 0x48, 0x50 and 0x5c are read as four bytes (`*(DWORD *)0x44`, the decompiler's xunknown4) and as their low word (the offset,
`*(int *)0x44`), the segment beside them a global of its own (g_0046). An offset read and written only as numbers of two and four
bytes is now the long (its real type, else its bytes: DWORD), its low word read by a cast to the word (`(int)g_0044`: the same load);
a store of the word alone keeps the place, as does anything else of the word. The next steps -- the long as the far pointer it is
(`BYTE __far *`), its two half-stores one store, `MK_FP(seg, off + n)` pointer arithmetic -- change the code and come with the boot.

| kind | after fix 5 | after fix 6 |
|---|---:|---:|
| names | 1,136 | 1,136 |
| types | 36 | 36 |
| expressions | 644 | 626 |
| constants | 210 | 150 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Globals by address 96 -> 36 (the curated C has 10), hex numbers 186 -> 126, casts 447 -> 429.

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules, and the 15 images byte-identical to fix 5's
(which regress booted); decompile.globals16.* 3/3, decompile area 390/390; the default unity cb_tests builds.

### Fix 7: a far pointer put together from its own words is the pointer (decompile/farptr16), and is written far

The decompiler reads a far pointer kept in four bytes as its two words and builds the address again from them:
`MK_FP((int)((DWORD)g_0044 >> 0x10), (int)g_0044 + i)`. That is the pointer plus i bytes, and farptr16 (a pass on L2 after
globals16 and calls16) writes it so: `(BYTE __far *)g_0044 + i` (Watcom's far pointer arithmetic changes the offset alone, as MK_FP's
does), the pointer itself where the offset is the low word alone, of the type the MK_FP was read as.

Writing it found a bug of the C back end: a cast L2 types as a far pointer of a four-byte number was written without `__far`
(`*(BYTE *)g_0050`, before fix 5 `*(BYTE *)*(DWORD *)0x50`) -- in the medium model a near pointer, the long's offset alone through
DS, where the original reads through the long's segment (LZEXPAND's decoder sub_9_0000, its byte readers sub_6_0000 and sub_6_00A4:
C the build kept, which the zero-argument runs do not reach). Such a cast, and a cast of far pointer arithmetic, is now written far
(passes2 far_concat_casts): `*(BYTE __far *)g_0050`.

| kind | after fix 6 | after fix 7 |
|---|---:|---:|
| names | 1,136 | 1,132 |
| types | 36 | 36 |
| expressions | 626 | 607 |
| constants | 150 | 146 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Word-splitting 87 -> 79 (MK_FP and `>> 0x10`), casts 429 -> 418, names 1,136 -> 1,132.

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 12 images byte-identical to fix 6's, GDI's, USER's and LZEXPAND's differ, so `regress all15 --runs 1` on this build: PASS (5m00s; USER C 576 / gated 40, GDI 132 / 16, LZEXPAND 32 / 0); decompile.farptr16.* 1/1, decompile area 391/391, build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 8: a far pointer passed as two words is one parameter (decompile/farptr16), and the calls it held back

Item 2 of gap 2. A function's parameters aN (the offset) and aN+1 (the segment), a word each beside each other on the stack, that it
uses together as a far pointer -- `MK_FP(aN+1, aN + n)`, or as the two words of a pointer it passes on to a Windows function the SDK
declares -- and never stores into or takes the address of, are one far pointer parameter aN of four bytes in their place
(`BYTE __far *a4;`: the same stack, the same callers). A use of one word alone reads it from the pointer, and is written by the
period's names: `FP_SEG(a4)`, `FP_OFF(a4)` (m.h defines them as the very expressions); both words compared with 0, the pointer
(`a4 == 0`). The decision of which imports are called the SDK's way (fix 4) sees the functions as they are then written, so the calls
fix 4 held back -- a far pointer that was two of the caller's own parameters -- are now the pointer: of LZEXPAND's 21 imports all but
DOS3CALL (registers) are called the SDK's way (`OpenFile(MK_FP(unaff_DS, 0x1e0), a2, a1)`, `lstrcpy(MK_FP(unaff_DS, 0x1e0), a4)`).
(A far cast of far pointer arithmetic is written far, fix 7; not a far cast of any operand L2 types far -- it types some near addresses so, and writing those far lengthened USER's sub_1_06BC past its fixed segment.) A function the module's own code calls keeps its two words: its callers pass them as two (USER's sub_2_0A1D calls itself so).

| kind | after fix 7 | after fix 8 |
|---|---:|---:|
| names | 1,132 | 1,115 |
| types | 36 | 36 |
| expressions | 607 | 613 |
| constants | 146 | 143 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Parameters a<N> fewer by the merged ones' words. Expressions rise by 6: the calls now in the SDK's order show the far pointers they
are passed to a stack local or a data-segment string, `MK_FP(unaff_SS, (int)axStack_a0)`, `MK_FP(unaff_DS, 0x1e0)`, which the stack
order had hidden as two words -- they go with the frame's locals and the data segment's strings by name (gap 3).

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 11 images byte-identical to fix 7's, GDI's, USER's, VER's and LZEXPAND's differ, so `regress all15 --runs 1` on this build: PASS (4m45s; USER C 576 / gated 40, GDI 132 / 16, VER 24 / 0, LZEXPAND 32 / 0); every USER function's outcome the same as fix 7's (the first build of this fix lost sub_2_0A1D and sub_1_06BC to the two cases above); decompile.farptr16.* 2/2, decompile area 392/392, build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 9: a far pointer's words kept in locals (decompile/farptr16)

The first step of item 3. LZEXPAND's functions lock their state (`lpMem = GlobalLock(h)`) and keep its two words in locals --
`iVar5 = FP_SEG(lpMem); piVar3 = lpMem;` -- and reach every field through them: `*(WORD __far *)MK_FP(iVar5, (int)piVar3 + 5)`.
Where the segment's local and the offset's local are each assigned once in the function, from one far pointer that is itself a
parameter or a local assigned once (none of them stepped or its address taken), they hold nothing else: inside an MK_FP the segment
local is that pointer's segment and `(int)` of the offset local its offset, so the MK_FP is the pointer's own words and fix 7 writes
it as the pointer: `*(WORD __far *)((BYTE __far *)lpMem + 5)`. (The offset local used as a typed pointer, `piVar3 + 1`, scales by
its type, and stays.)

| kind | after fix 8 | after fix 9 |
|---|---:|---:|
| names | 1,115 | 1,005 |
| types | 36 | 74 |
| expressions | 613 | 555 |
| constants | 143 | 143 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Word-splitting 82 -> 27, placeholder locals fewer by the halves' uses. Types rise by 38: the fields are now written as what they are
-- byte offsets into the locked block (`(BYTE __far *)lpMem + 5`, fields by offset 27 -> 65) -- which the module's structure (struct
LZI, the next step) names.

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 11 images byte-identical to fix 8's, GDI's, USER's, VER's and LZEXPAND's differ, so `regress all15 --runs 1` on this build: PASS (4m58s; USER C 576 / gated 40 with every function's outcome as fix 8's, GDI C 132 -> 133 / gated 16); decompile.farptr16.* 3/3, decompile area 393/393, build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 10: the data segment's tables as arrays (decompile/globals16)

Gap 3. A place `*(T near DS *)(E * n + B)`, n the size of T, is an array of the data segment the code indexes. Each base B inside the
segment indexed as one type is an array g_<B> (`#define g_0010 ((int *)0x10)`: the place it starts, so the address is the same
address), its uses g_0010[E]. A base outside the segment is the same array indexed from a bias -- LZEXPAND indexes its handle table
by the handle, which starts at 0x400, and the decompiler wrote `*(int *)(hf * 2 + -0x7f0)` -- where exactly one array of that element
size lies a whole number of elements from it: `g_0010[hf - 0x400]`, the curated C's `g_ahlz[hf - LZ_FIRST_HANDLE]`.

| kind | after fix 9 | after fix 10 |
|---|---:|---:|
| names | 1,005 | 1,010 |
| types | 74 | 74 |
| expressions | 555 | 549 |
| constants | 143 | 141 |

(names +5: g_0010 is a placeholder global, as every g_<offset>.) Proof: `build --check-source` "wmake makes the same image" for all 15
MINI.CAB modules, and the 15 images byte-identical to fix 9's (which regress booted); decompile.globals16.* 4/4.

### Fix 11: the structure behind a table of handles, once for the module (decompile/structs16)

Item 3 of gap 2, as approved: pointers from GlobalLock of handles read from (or stored into) the same table of the data segment are one
structure. A far pointer local is the table's structure where it is assigned once, from GlobalLock of a handle that comes from the
table (`h = g_0010[i]`, by its one assignment or, a local the decompiler reuses, by the statement just before the lock that assigns
it, nothing between writing it) or that the function stores into it (`g_0010[i] = h`), and every use of it is a field (`*(T __far *)
((BYTE __far *)p + k)`, `*p`), a comparison, a call's argument or a copy by a cast (`piVar3 = (int __far *)lpMem`). Its fields are what
the module's functions read and write at each offset: one size each, none overlapping, or the table has no structure (two blocks that
disagree are not made one). The structure is s_<table offset>, packed, its gaps bytes, declared once in m.h, and each access its field
(`lpMem->f_5`); a field is the same place as the offset was.

LZEXPAND: s_0010 { int f_0; BYTE _pad_2[1]; WORD f_3; WORD f_5; ... WORD f_f; }, from LZInit's and LZClose's locked pointers. LZRead's
and LZSeek's keep their offsets for now: LZRead's pointer is also used for an array inside the block (`(BYTE __far *)lpMem + i +
0x1493`, the ring) and a field's address it keeps (`puVar1 = (WORD __far *)((BYTE __far *)lpMem + 0xd)`), and LZSeek's is the
decompiler's own per-function structure (s_LZSEEK_iVar5) -- the next steps.

| kind | after fix 10 | after fix 11 |
|---|---:|---:|
| names | 1,010 | 1,010 |
| types | 74 | 71 |
| expressions | 549 | 533 |
| constants | 141 | 141 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules, and the 15 images byte-identical to fix 10's and so to fix 9's, which regress booted (USER's every function's outcome as fix 10's, C 576 / gated 40; GDI 133 / 16); decompile.structs16.* 1/1, decompile area 395/395, build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 12: LZSeek read its fields as bytes; a far pointer parameter is only where the prototype has one

Item 1's look at LZSeek found two bugs before any structure could be made from it.

**The C back end read a field through MK_FP of its address as a byte** (translate/backends/c/passes.cpp `far_target`). The decompiler
writes LZSeek's fields as `*MK_FP(seg, &((s_LZSEEK_iVar5 __far *)p)->f_d)`, typed a pointer to a WORD. With an offset that is an
address (`&x`), not a cast nor a name, the back end fell back to bytes: `*((BYTE __far *)MK_FP(...))`. The build's LZSEEK read
`movzx bx, byte ptr es:[bx]` where the original reads `mov ax, word ptr es:[di + 0xd]`, and stored the new position as two bytes:
LZSeek past 255 bytes was wrong. Nothing caught it: the boot to the License page never seeks an LZ handle, and `--check-source` checks
the form against the build, not against the original. Now `MK_FP(seg, &x)` points at x's type (`(WORD __far *)MK_FP(...)`); the image's
LZSEEK reads and writes words, as the original. Only LZSEEK, of the 15 modules, had the shape.

**farptr16 paired any two parameters a Windows function was passed beside each other** (fix 8). LZSeek passes its own four words to
`_llseek(HFILE, LONG, int)`, on the stack iOrigin, lOffset's low, its high, hf, and fix 8 took a1:a2 and a3:a4 for two far pointers:
`LZSEEK(BYTE __far *a1, BYTE __far *a3)`, hf read as `FP_SEG(a3)`, `_llseek(FP_SEG(a3), MAKELONG(FP_SEG(a1), FP_OFF(a3)), FP_OFF(a1))`.
Now two words are paired only at a far pointer of the prototype, by its parameters' places on the stack: LZSeek keeps `a1, a2, a3, a4`
and calls `_llseek(a4, MAKELONG(a2, a3), a1)`. The same wrong pairing had made three of USER's functions' C differ from the original
(sub_12_092B passed GDI a far pointer cut to its low bytes, `2266,abef` as `66,ef`); the gate kept them as assembly, and they are now C.

| kind | after fix 11 | after fix 12 |
|---|---:|---:|
| names | 1,010 | 1,014 |
| types | 71 | 71 |
| expressions | 533 | 528 |
| constants | 141 | 141 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

(names +4: LZSeek's four parameters a<N>, where there were two.) Proof: `build --check-source` "wmake makes the same image" for all
15 MINI.CAB modules; 13 images byte-identical to fix 11's, LZEXPAND's and USER's differ; USER's every function's outcome as fix 11's
(a rebuild with fix 11's program reproduced its image, and the two recovery records compared) but sub_3_0BF7, sub_12_092B and
sub_13_053E, gated before and C now: USER C 579 / gated 37; GDI 133 / 16 as before; `regress all15 --runs 1` PASS (7m, Setup to the License page); decompile.farptr16.* 4/4 (one new),
decompile area 398/398, engine.pipeline 27/27 against the main checkout's settings (the lzexpand.h golden's LZSEEK prototype), build.source_* 7/7,
engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 13: LZSeek's pointer is the module's structure; a pointer that disagrees costs only itself (decompile/structs16)

Item 1, by option (c). **The decompiler's own structure folded in.** LZSeek's locked pointer had the decompiler's per-function
structure s_LZSEEK_iVar5, its fields read as `*MK_FP(p._2_2_, &((s_LZSEEK_iVar5 __far *)p)->f_d)` and its words stored into
themselves (`p._2_2_ = FP_SEG(p); p._0_2_ = p`, as the C `*(WORD *)((char *)&lpMem + 2) = ...`). For a pointer that is a table's
structure, structs16 now reads that as what it is: the two stores are nothing (dropped), `p._2_2_` is FP_SEG(p), and the field is the
bytes at its offset in the decompiler's record, `*(WORD __far *)((BYTE __far *)p + 0xd)` (a store's `*`, which L2 leaves untyped, by
the type the MK_FP points to) -- from there the module's structure is made as for any other pointer.

**What else a structure's pointer may be used for**, so that LZRead's can be one: a word of it read as a number (FP_SEG(p), FP_OFF(p):
the value, not the block), a field's address kept (`puVar1 = (WORD __far *)((BYTE __far *)p + 0xd)` is `&p->f_d`), and an element of a
byte array inside the block (`*(BYTE __far *)((BYTE __far *)p + i + 0x1493)` is `p->f_1493[i]`, the array running from its offset to
the next field's).

**A pointer whose fields disagree with the table's is left out, not the table.** LZRead reads the byte at 3 (`flags & 1`) where LZInit
stores a word (the curated `*(WORD FAR *)&p->flags = 0`): two sizes at one offset. Fix 11's rule dropped the table's whole structure for
that, and with LZRead accepted the module lost s_0010 altogether (the first build of this fix). Each pointer's fields are now added to
its table's only where they agree with those already there; one that does not keeps its own type and the rest stands. Nothing unrelated
is fused, and a block whose fields disagree gets no structure from that pointer. So LZRead keeps its byte offsets for now (the
narrower field with a wider store at it, as the curated writes it, would need Logan's word: it is a size conflict by option (c)).

    LZSeek before                                                   after
    uStack_8 = *((WORD __far *)MK_FP((*(WORD *)((char *)&lpMem     uStack_8 = lpMem->f_d;
               + 2)), &((s_LZSEEK_iVar5 __far *)lpMem)->f_d));     iStack_6 = lpMem->f_f;
    ...                                                             lpMem->f_d = uStack_8 + a2;

s_0010 { int f_0; BYTE _pad_2[1]; WORD f_3; WORD f_5; int f_7; WORD f_9; WORD f_b; WORD f_d; int f_f; } (f_7 and f_f int by LZSeek's
reads of them). The decompiler's s_LZSEEK_iVar5 is still declared in m.h (the module's header lists the records of the decompiled
functions before the passes), now used by nothing.

| kind | after fix 12 | after fix 13 |
|---|---:|---:|
| names | 1,014 | 1,014 |
| types | 71 | 71 |
| expressions | 528 | 497 |
| constants | 141 | 141 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 14 images byte-identical to fix 12's (USER's
among them: its every function's outcome as fix 12's), LZEXPAND's differs; `regress all15 --runs 1` PASS (5m25s; USER C 579 / gated 37, GDI 133 / 16, LZEXPAND 32 / 0); decompile.structs16.* 2/2 (one new: arrays,
field addresses, the decompiler's structure with its stores, a pointer left out), decompile area 399/399, engine.pipeline 27/27 against
the main checkout's settings (lzexpand.h golden: s_0010's field types), build.source_* 7/7, engine.win16.* 15/15; the default unity
cb_tests builds.

### Fix 14: LZRead folded in -- a wider store at a field is through its address (decompile/structs16, Logan's answer)

Logan (2026-11-28): a byte read and a wider store at the same offset are the narrower field, the store written through a cast of its
address, only where the store overlaps no other field. structs16 now tells a field's stores from its reads; at an offset read at one
size and also stored at a wider one, the field is the read's size, and each wider store is `*(WORD __far *)&p->f_3 = 0` -- where the
store reaches no other field (else the pointer that makes it is left out, fix 13). LZInit's word store of the flags and LZRead's byte
reads of them (`flags & 1`) now agree, so LZRead's pointer is the table's structure: its window `p->f_1493[i]`, the kept address
`puVar1 = &lpMem->f_d`, and the fields at 0x189f, 0x18a1 and 0x18a3 (the curated wWinFill and base).

    s_0010 { int f_0; BYTE _pad_2[1]; BYTE f_3; BYTE _pad_4[1]; WORD f_5; int f_7; WORD f_9; WORD f_b; WORD f_d; int f_f;
             BYTE _pad_11[5250]; BYTE f_1493[0x40c]; WORD f_189f; WORD f_18a1; int f_18a3; }
    (curated: hf; alg; flags; _r04; cbOrig; cbFile; pos; inbuf[0x402]; ring[0x1080]; win[0x400]; s_flags ... s_putp; wWinFill; base)

The window runs to the next field the module reads (0x189f): the save area the curated knows between them (0x1893..0x189e) is reached
only by the state functions, which take the pointer as two words (sub_5_*), so it is padding here. The DWORDs (cbOrig, pos, base) are
still two words each.

The first build wrote LZInit's store `*(WORD *)&lpMem->f_3 = 0`: a near cast, which in the medium model stores through DS -- the C back
end writes a cast far only for a four-byte number or far pointer arithmetic (fix 8). The address of a field reached through a far pointer
is now written far too (passes2 far_concat_casts): `*(WORD __far *)&lpMem->f_3 = 0`, `mov word ptr es:[si + 3], 0` as the original.

| kind | after fix 13 | after fix 14 |
|---|---:|---:|
| names | 1,014 | 1,014 |
| types | 71 | 36 |
| expressions | 497 | 406 |
| constants | 141 | 126 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

Fields by byte offset 62 -> 0 in the paired functions (types), the hex offsets with them (constants), their casts (expressions).

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 13 images byte-identical to fix 11's (and so to
fixes 12 and 13's), USER's of fix 12's size with every function's outcome as fix 12's, LZEXPAND's differs; `regress all15 --runs 1` PASS (5m46s; USER C 579 / gated 37, GDI 133 / 16, LZEXPAND 32 / 0);
decompile.structs16.* 3/3 (one new), decompile area 400/400, translate.native_l2.* 64/64, engine.pipeline 27/27 against the main
checkout's settings (lzexpand.h golden: s_0010), build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 15: a far address of the data segment or of the stack, passed to Windows, by name (decompile/globals16)

Item 2. The calls fix 4 and 8 put in the SDK's order pass far pointers the decompiler put together from a segment register and an
offset: `lstrcpy(MK_FP(unaff_DS, 0x1e0), a4)`, `lstrcmp(MK_FP(unaff_SS, (int)axStack_e), MK_FP(unaff_DS, 0x60))`. Where such an MK_FP
is an argument of an import called by its prototype, whose parameter is far, it is now what it points at:

- **DS** (the register on entry, never assigned in the function: the module's data segment) and an offset inside the segment that no
  global or array of the module has: its bytes by name, `lstrcpy(g_01e0, a4)` (the curated g_achPath), `lstrcmp(..., g_0060)` (the
  SZDD signature), declared in m.h as the far address they are, `#define g_01e0 ((uint1 __far *)MK_FP(codebreaker_ds(), 0x1e0))` --
  the same code. The first build declared them near (`((BYTE *)0x1e0)`, as an array is) and the prototype made them far: the gate
  caught `OutputDebugString(g_0110)` passing segment 0 (Watcom folds the far conversion of a constant near pointer as a number, 0:k),
  and the same through `&g_0280` in three of USER's functions. So an offset that is a global or an array keeps its MK_FP for now.
- **SS** (likewise never assigned) and the address of a local, an array or `&x`: the local, `lstrcmp(axStack_e, g_0060)`,
  `OpenFile(a3, codebreaker_frame.axStack_a0, 0)`, `GetSystemDirectory(codebreaker_frame.acStack_32a, 0x104)` (VER). Watcom makes a
  stack local's address far with SS: GETEXPANDEDNAME's call is `lea dx, [bp - 0xa6]; push ss; push dx`, as the original's.

| kind | after fix 14 | after fix 15 |
|---|---:|---:|
| names | 1,014 | 1,013 |
| types | 36 | 36 |
| expressions | 406 | 401 |
| constants | 126 | 123 |
| comments | 168 | 168 |
| files | 21 | 21 |
| control | 4 | 4 |

(Names: the bytes' g_<offset> are placeholders, as every g_; the SS register's uses go. The far addresses of globals -- `(int __far
*)((BYTE __far *)MK_FP(codebreaker_ds(), 0x27c))`, the C back end's -- are the next step: `&g_027c` written far.)

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; 12 images byte-identical to fix 11's (and fix
14's), LZEXPAND's, VER's and USER's differ; USER's every function's outcome as fix 12's (C 579 / gated 37), VER C 24 / 0, GDI 133 / 16;
`regress all15 --runs 1` PASS (5m02s); decompile.globals16.* 6/6 (two new), decompile area 402/402, engine.pipeline 27/27 against the main checkout's settings
(lzexpand.h golden: the four byte addresses), build.source_* 7/7, engine.win16.* 15/15; the default unity cb_tests builds.

### Fix 16: a structure's field by the SDK type it is passed as; a field's name does not take a local's (decompile/structs16, locals16, build/source_form)

Item 3, its first piece. The 16-bit prototypes name no parameters (`_lclose(HFILE)`), so a field is named by the type the SDK's
prototype passes it as, in the SDK's own spelling of that type's values (HFILE hf, HWND hwnd, HGLOBAL hMem ...: locals16's convention):
where every pass of the field to a Windows function called by its prototype is at one such type, and no other field would get the name.
The module-wide collect now puts the calls in the SDK's order first (calls16), as the functions are written. LZEXPAND: s_0010's f_0
is `hf` (`_lclose(lpMem->hf)`, `lpMem->hf = a1`), the curated name.

A field's name kept a local from it: locals16 counted the function's field names as taken, and the source form every identifier of every
text, members too. A structure's members are a name space of their own in C: both now leave them out (after `.` or `->`, between a
struct's braces), so the locals planned before stay named (LZEXPAND 23 -> 24, USER 101 -> 105 locals named, against fix 15's form).

| kind | after fix 15 | after fix 16 |
|---|---:|---:|
| names | 1,013 | 1,013 |
| types / expressions / constants | 36 / 401 / 123 | same |

(The score does not count a field by its offset, f_0, as a placeholder, so the name does not move it.) Proof: `build --check-source`
"wmake makes the same image" for all 15 MINI.CAB modules, and the 15 images byte-identical to fix 15's, which regress booted;
decompile.structs16.* 4/4 and decompile.locals16.* (one case each new), build.source_form (identifiers_of's members), decompile area
403/403, build.source_* 7/7, engine.win16.* 15/15, engine.pipeline 27/27 against the main checkout's settings (lzexpand.h golden: hf);
the default unity cb_tests builds.

### Hand-over (2026-11-29): the worktree retired

Done on `win95` (not pushed): fixes 12-16 above. LZEXPAND against its curated C, after fix 11 -> after fix 16: names 1,010 -> 1,013,
types 71 -> 36, expressions 533 -> 401, constants 141 -> 123 (comments 168, files 21, control 4 unchanged). Two behaviour bugs the
boot gate could not see were found and fixed on the way (fix 12: LZSeek's fields read as bytes; fix 14: a store's far cast written near),
and three of USER's functions gated before are C now (fix 12). Scripts (run_check.ps1, cb.cmd, build.cmd) are kept in the main checkout's
work/win95-track1-wip/.

Next, largest first:
1. The far addresses of globals: `(int __far *)((BYTE __far *)MK_FP(codebreaker_ds(), 0x27c))` (the C back end's, 9 in LZEXPAND) and
   `MK_FP(unaff_DS, k)` where k is a global or an array, as `&g_027c` written far -- not the near place's address, whose far conversion
   Watcom folds to 0:k (fix 15). A far macro per such global, or the back end writing `(T __far *)&g` with DS, gated.
2. The DWORDs of s_0010 still two words (f_5/f_7 cbOrig, f_d/f_f pos, f_18a1/f_18a3 base): a field pair always read and written as the
   two halves of one long, as fix 6 did for globals.
3. Names: globals by role (g_0280 the curated g_current ...), functions by their callers and exports (sub_5_0000 setup_lzstate), where
   the evidence states them; the dead s_LZSEEK_iVar5 declaration in m.h.
4. Pieces the scorer cannot pair (LZEXPAND's MINI.CAB build lays segments 10 and 11 out differently from the curated one).

Round 3 (2026-11-29, stopped before proof): work/win95-track1-wip/round3.patch holds globals16::fold_pointers (a far pointer local set only to one
DS address and used only through `*` is that global: `g_027c -= 0x400` for sub_1_0000's piVar1; decompile area 404/404 with its new case) and m.h
dropping records nothing names (s_LZSEEK_iVar5). Not yet run: --check-source of the 15, regress, the lzexpand.h golden; state copy in work/win95-track1-state.

### Fix 17: a far pointer held to one global is that global; the records nothing names are not in m.h (decompile/globals16, c_text_win16)

Round 3 of the hand-over, proved. `globals16::fold_pointers`: a far pointer local set only to one DS address and used only through `*` is
that global (`g_027c -= 0x400` for sub_1_0000's piVar1). m.h declares only the decompiler's records that something written still names
(LZSeek's s_LZSEEK_iVar5, left by structs16 folding its pointer into the module's structure, is gone).

| kind | after fix 16 | after fix 17 |
|---|---:|---:|
| names | 1,013 | 1,000 |
| types | 36 | 36 |
| expressions | 401 | 364 |
| constants | 123 | 115 |
| comments / files / control | 168 / 21 / 4 | same |

Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules; GDI's and KRNL386's images byte-identical to fix 16's, USER gated 37 and GDI gated 16 as before; decompile.* 404/404 (globals16 7/7, one new case), build.source_* 7/7, engine.win16.* 15/15, engine.pipeline 27/27 (lzexpand.h golden: the s_LZSEEK_iVar5 record is gone). `regress` not run (the images that regress booted are unchanged where compared; the others differ only in text the source form carries).

### Fix 18: a parameter or a local by the handle type the SDK's prototype takes it as (decompile/locals16, build/source_form)

Item 3, names. locals16 named a local only by what it was assigned from (hMem = GlobalAlloc) and by counting (i, j). It now also names a
parameter the decompiler numbered (a4) or a local nothing above names by the SDK's spelling of the handle type every pass of it to a Windows
function called by its prototype is at (`_lread(a4, ...)`, HFILE: `hf`; HWND hwnd, HGLOBAL hMem ...), the same table structs16 names fields by
(structs16::handle_name); a variable passed as two types, or one with no named type, keeps its name. The module's parameter types of the
prototyped imports reach the pass in ModuleFacts::param_types (without the imports whose call did not fit the SDK's order). The source form
names an export's parameters from the SDK's header first (they are read as a<N>), then these.

| kind | after fix 17 | after fix 18 |
|---|---:|---:|
| names | 1,000 | 929 |
| types / expressions / constants | 36 / 364 / 115 | same |

Locals and parameters named in the source forms (build --check-source): USER 105 -> 179, GDI 23 -> 37, VER 18 -> 27, LZEXPAND 24 -> 32
(LZREAD(a1,a2,hf)). Proof: `build --check-source` "wmake makes the same image" for all 15 MINI.CAB modules, GDI's and KRNL386's images
byte-identical to fix 17's, gated counts as before (GDI 16, USER 37); decompile.* 405/405 (one new locals16 case), build.* 247/247,
engine.win16.* 15/15, engine.pipeline 27/27. The names are in the source form only (the build's compiled text keeps the decompiler's), so
the images regress booted are unchanged; regress not run.
