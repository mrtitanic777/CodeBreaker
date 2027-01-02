# Changelog

What changed in each release of CodeBreaker. Newest first; [docs/development/releasing.md](docs/development/releasing.md) says how a
release is made. Each entry lists what a user notices: new commands and lanes, fixes, changes in behaviour. Older entries name files
by the paths of their day: `docs/SPEED.md` is now `docs/development/speed.md`, `native/cb` is `src`, `data` is `config`, and the pages of
`docs/` moved into `guides`, `design`, `development`, `xbox360` and `windows95` on 2026-12-02.

## Unreleased

- **32-bit C: the C library's mathematics inside a program is known without its name** (2027-01-02). `pow`, `fmod`, `acos` and the others begin with a table that names them, and CodeBreaker reads it there;
  functions that end with one of them give their fraction back. Windows NT 4's Calculator has the library in itself.
- **32-bit C: fractions come back where the program left them** (2027-01-02). A `float` or `double` result is found by counting the coprocessor's stack along every path of the function; the C library's
  `floor`, `atof` and the like are declared with their fractions; and `_CIpow`, `_CIfmod`, `_CIacos` and the others are written `pow(x, y)`. Windows NT 4's Performance Monitor drew flat lines.
- **32-bit C: what the system gives back in 64 bits is 64 bits** (2027-01-02). `RtlExtendedLargeIntegerDivide`, `KeQueryPerformanceCounter`, `MmGetPhysicalAddress` and their like answer in
  EDX and EAX; the C kept EAX only, and Windows NT 4's File Manager hung as it opened a drive. About 100 of its programs use one.
- **A 32-bit program's assembly files stay assembly** (2027-01-02). Where the program's symbol file names the sources it was made of, `convert` writes those that were assembly (`trap.asm`, `colorpat.asm`) as
  assembly again, cut out of the byte-exact listing with their own names, for `ml /c /coff`; no C is written for them. `SOURCE_FILES.txt` lists them, and those that could not be cut with the reason.
- **32-bit C: no function is nested too deep for an old compiler** (2027-01-02). More than 32 blocks within one another (AUTOCHK has 43) leave by a label instead.
- **32-bit C: stack space a function reserves while it runs is `_alloca`** (2027-01-02). Such a function of Visual C++ had its later calls written as stores to made-up places below its frame; now it
  reads `text = _alloca(length * 2 + 5U & 0xfffffffc);`. Windows NT 4 does it 568 times in 23 programs. And a structure given a result of 64 bits is C a compiler takes (SAMSRV).
- **32-bit C: functions with a `__try` keep their arguments and their return** (2027-01-02). A function of Visual C++ 4 that reads the exception chain before its frame was taken for two, and one with
  an `__except` or `__finally` ended at that block instead of at its return; either way its arguments were lost. The start program of Windows NT 4, SMSS, got none of `main`'s four.
- **64-bit programs: far more of the C does what the original does, and is shown to** (2027-01-02). Functions of Unix's calling convention inside a Windows-format program are recognised and
  declared as such, each function gets the arguments its own instructions read, `printf`-like functions are written with `...`, a switch keeps the length of its own table, and 128-bit values are C
  that compiles. Loads and stores of globals keep their order. The check of 64-bit functions gives pointers, lists and values the function itself asks for, and no longer counts as a difference what the
  original only found left over in a register or on the stack. A rebuilt function that calls something nothing defines is reported as not compiling, where it was judged for calling nothing.
  Comparisons of fractions are right where one of them is no number (NaN), a switch over a Rust enum takes the case the original takes, and a second result word handed straight on to another
  function is an argument of it. Of the C++ tool as816 of Picasso PC, 170 of 232 functions are verified, 57 weakly, 4 differ and 1 does not compile; the numbers of others are in
  [Tested software](docs/guides/tested-software.md). Functions of Unix's convention need Visual Studio's clang to be checked.
## 4.1.0 — 2027-01-01

- **UEFI firmware is made again, with what you changed** (2027-01-02). `bios-image FOLDER OUT.rom --original BIOS.rom` takes the folder `extract` wrote, or one with only the changed files in it, and writes
  the whole chip image: the changed parts go back into their sections and volumes, which are laid out, packed (LZMA, gzip, AMD's zlib) and given their checksums again, and may grow into the free room
  there is. Nothing else moves, and the result is read back and every other part compared. Nothing changed gives the original byte for byte. Parts in sections that are signed or packed with Tiano, EFI or
  filtered LZMA are refused. A change that fits is no promise that a board starts with it: signatures and the board's own checks are not CodeBreaker's to make.
- **Each AMD microcode patch in a BIOS says which chip it is for** (2027-01-01). In an AMD flash image, `extract` and `contents.txt` now read the header of every processor-microcode patch: its
  date, its patch id, and the processor it updates, worked out from the patch's equivalence id — so a patch shows as "Granite Ridge, 2026-06-20, patch 0B40410E" instead of an anonymous blob, and the
  saved file carries the chip's codename. The body of a patch, the microcode itself, is encrypted and its instruction format is only partly mapped in public research, so it stays opaque here; only the header is read.
- **UEFI firmware is read** (2027-01-01). `inspect`, `list` and `extract` take the BIOS image of a PC of today, as the board's maker offers it: every firmware volume through every level, its
  programs as `.efi` files with their own names, pictures and ACPI tables, the settings with their default values, Intel's flash regions, and what AMD's chips hold for the security processor. LZMA
  (with and without its x86 filter), EFI and Tiano compression, gzip and AMD's zlib sections are unpacked; programs with the short TE header get their PE headers back, so every other command reads
  them. `contents.txt` lists it all, with what each driver waits for. Sections packed with Brotli are kept as they are, and the menus of the Setup program are not decoded.
- **CodeBreaker's own x86 machine computes with fractions as the processor does** (2027-01-01). Its coprocessor worked in 64-bit numbers and told of no error but a division by zero. It
  works in all 80 bits now, rounds as the program asked, and tells of overflow, lost digits, empty registers and the rest in the status word. 6.6 million results, and 26 files of Windows 95
  run on both, are the same as an AMD Ryzen's. OLE2DISP's conversions, which ask the status word whether a number fitted, said it did when it had not.
- **On Linux, CodeBreaker's compiler, assembler and linker take files by their full path** (2027-01-01): `/home/me/a.c` was read as a switch. File names in another case are found there too.
- **16-bit C: a `float` handed on to another function as its bits keeps them** (2027-01-01); the call got a number converted to a whole one.
- **Converting no longer crashes now and then between two steps** (2027-01-01). When a step was quiet for a moment, the text of its progress was freed and then read
  again. Windows XP ended the program for it, right after the last function was decompiled. It was so since 4.0.0, on every system.
- **What CodeBreaker converts goes onto the desktop, each program in a folder of its own** (2027-01-01): `game.exe` becomes the folder `game` there, or `game_2`
  when there is one already. That holds for the one-file program; on a USB stick it stays on the stick, and the setting "Converted source folder" chooses another
  place. `tidy-state` never looks at the desktop.
- **Windows 2000's debug symbols are read** (2027-01-01). Microsoft's symbols for Windows 2000 keep the names in a `.PDB` beside each `.DBG`. With both under the work folder's `reference`,
  functions and variables of the build they belong to get Microsoft's own names, and the C is split into the object files the program was linked from, as with Windows NT 4's `.DBG` files. Programs whose
  code was reordered after linking (the kernel, WIN32K, NTDLL) get them in the right places, and symbols that are off by the same distance everywhere are left alone.
- **C++ of 1990s programs: a `catch` stands where it was, and the function goes on behind it** (2027-01-01). In a 32-bit program of Visual C++ 2 to 6, a catch's code tells only the C++ runtime
  where its function goes on. The decompiler is now shown the two as one function, so a catch that returns, goes round a loop or falls through is written so, in methods too, with the variables it
  shares with the `try`. Where that cannot be told, a comment says the function catches exceptions. An inlined piece of code whose return lies in another part of the function goes on at the right place.
- **C++ of 32-bit programs: a function with a variable number of arguments is written with `...`** (2027-01-01), and its callers give it all they gave it. It had one parameter of a byte there.
- **C++ of 1990s programs: a function that returns an object is written as returning it** (2027-01-01), `CString name()`, where it had the address of a place for it as an argument more, and what it
  returns is used in the statement that asks for it. Destructors are found in code built without optimisation too. With `CB_CPP_BEFORE_1998=1`.
- **`build --microsoft` takes a C++ program's functions from its C++** (2027-01-01): the recovered classes are compiled with Visual C++ 4.0 under the settings programs of its day were built with, and
  each function that comes out with the original's code and the original's addresses takes the place of its C or its instructions. The report says how many. Windows 95's CB32 and WB32 link this way.
- **C++ of 1990s programs: a structure of eight bytes handed on by value is one argument** (2027-01-01), a `POINT` or a `SIZE`, where it was two numbers. With `CB_CPP_BEFORE_1998=1`.
- **The source of a Windows 95 driver assembles with Microsoft's MASM 6.13 too** (2027-01-01), to the same object as with CodeBreaker's own assembler: all 208 drivers of the collection.
- **CodeBreaker 4.0.0 to 4.0.3 can update themselves to the one-file program** (2027-01-01): four ZIP files with the names they look for hold it. Settings, keys and what was converted stay
  where they are. And when a copy can't install an update by itself, the box with the news says why; 4.0.0 showed no "Update now" for 4.0.2 and 4.0.3, and not a word about it.
- **32-bit C: more functions are right, and the check sees more** (2027-01-01). A function that hands its second register argument on untouched takes it itself; two joined bytes are widened
  with their sign where the original does so (and a shift of them compares with 0 as a signed number); a slot of the import address table is never a function. In a run, `_ftol` and `_CIpow` take
  their number off the coprocessor's stack, which begins empty. Of Windows 95's GDI32, 688 functions behave as the original (648 before), and all of them compile.
- **32-bit C: results that were lost, or never there, come out right** (2027-01-01). A result of 64 bits is one number; a function that gives nothing back and leaves EAX as it was is `void`; what a
  function has in EAX stays its result over a call that gives EAX back as it was (KERNEL32's own way out of a critical section, in dozens of functions); a comparison with the least number there is keeps
  its sign; and a shift of 64 bits by nothing leaves the number as it is. More calls through a gate or a register have all their arguments. The check no longer takes an import without arguments for one
  that takes what was pushed for the next call, nor two addresses for different ones because a run laid them elsewhere.
- **32-bit C: a function whose result nobody reads, and whose code shows none, is `void`** (2027-01-01), where it gave back what its last call, or a pointer it had used, happened to leave.
- **32-bit C: two calls through one variable hand over the same registers** (2027-01-01), also where the code looks at the value in EDX before it hands it over.
- **The 32-bit check runs more inputs as Windows would** (2027-01-01): `UnionRect`, `IntersectRect` and `SetRectEmpty` fill their rectangle, an input with the address of one of the module's functions gives the
  rebuild its own, and memory that only takes what an earlier call left on the stack is no difference.
- **32-bit: a function that reads or writes through a segment register keeps its own instructions** (2027-01-01), also where it is GS or SS, or an ES its caller loaded: C reads plain memory there.
- **32-bit: C that calls a slot of the import table no longer stops the build** (2027-01-01): the function that does keeps its own instructions.
- **16-bit: the check keeps the original's data segments apart** (2027-01-01), and leaves out an input on which the original itself loads something that is no selector.
- **16-bit C: more of a program's calculations come back right** (2027-01-01). A call of MS-DOS through KERNEL's DOS3Call is read as the interrupt it is, with its registers; a shift of an unsigned
  long is one without a sign; numbers of 4 bytes with a fraction are `float`, and the words for joined, cut and rounded numbers have their bodies, so that OLE2DISP's conversions compile.
- **A Windows 95 driver with a second export behind the end of its table of entries links again** (2027-01-01): SBAWE, the last of the 208 drivers that did not.
- **A 32-bit program that was linked without relocations is rebuilt without them** (2027-01-01), as KERNEL32 of Windows 95 is.
- **Linking several programs at once no longer mixes up their calls into Windows** (2027-01-01). When CodeBreaker linked several Windows programs side by side in one
  process, a program could now and then get a jump to the wrong imported function, without an error. Each link keeps its own now. For Alpha and MIPS the address of one
  import also no longer runs into the next one's.
- **A driver for Windows 9x, made with CodeBreaker alone** (2027-01-01). The assembler, the C compiler and the linker in CodeBreaker build a virtual device driver and its 16-bit half from source you write, and
  the new page [Writing a driver for Windows 9x](docs/guides/windows-9x-drivers.md) says how. For MASM source the assembler (`build --nasm --masm -f obj`) now keeps a segment's alignment, kind and
  class, reads `NAME group A, B`, gives a far procedure's `ret` its far form (it was a near one, without a word), takes the program's start from `end LABEL`, and stores text in a word or a
  doubleword as MASM does (`dd 'Prev'`). The linker no longer stops with "the tool crashed" on a driver whose group leaves out one of its segments.
- **C++ of 1990s programs: unoptimised code comes back closer to what was written** (2027-01-01). With `CB_CPP_BEFORE_1998=1`, for code built without optimisation: the end of each inline function of the
  source is marked (`cb_inlined();`), a variable the decompiler had made of two is two again, the variables get names that put them where the original has them (Visual C++ 4 orders a frame by a sum
  over the names), and `return a && f() != g();` is one statement. Of Windows 95's WB32, 968 functions compile to the original's bytes under one of the settings its parts were built with (898 before),
  and of CB32, 626 (624 before); the calls and the addresses in them are compared as well now.
- **16-bit C: an export returns as many bytes as Windows' SDK declares** (2027-01-01). Where no caller in the module reads DX, a DWORD handed on was taken for an `int`: SETUPX's
  SURegSaveKey and four more, AVIFILE's AVIFileAddRef and three more. And a near pointer (LocalLock's) is two bytes, not four.
- **C++ of 1990s programs: objects of classes without virtual functions, and what functions give back** (2027-01-01). With `CB_CPP_BEFORE_1998=1` an object on the stack whose class has no virtual
  functions is a declaration, `Class_01796a object_14(a1);`, where its constructor and destructor were calls. A function returns a `char` or a `short` where its code sets no more than that, and in
  code built without optimisation the variable a value was kept in is there again. Of Windows 95's WB32, 898 functions compile to the original's bytes under one of the settings its parts were built
  with (861 before), and of CB32, 624 as before; the first with an object and its exception frame is among them.
- **16-bit: C that needs what has no body keeps its original instructions** (2027-01-01). A word of the decompiler's own (`CONCAT26`, `SUB82`, `to_bcd`) or a helper of the compiler's
  that the link did not find was given an empty stand-in, and the function around it stayed C: 14 of OLE2DISP's, VarDateFromI2 and VarBoolFromR8 among them.
- **32-bit: a long function behind a table is found, and C never calls an empty stand-in** (2027-01-01). A function of which only calls tell was looked at for 400 instructions, and
  one that first returned after 790 was none (MSHTML's reading of its settings): two C functions then called an empty one, without a word. A call of a place where no
  function was found keeps its caller's own instructions now.
- **More Windows 95 drivers come back from their own source** (2027-01-01): text that had been read as code can hold a jump behind a prefix, which was written longer than it is, and everything
  behind it moved. VFAT, DLC, NWREDIR, VREDIR, PCCARD and eight others; VPASD and CDFS also keep the mark of an object that stays in memory, and LMOUSE its exported name.
- **16-bit C: a plain number is no longer taken for an import** (2027-01-01). The decompiler gives each import a made-up number while it works, and a program that used the
  same number itself got the import's name there: TAPI compares with D000h, and its C compared with the address of a KERNEL function (31 functions; 2 in SYSDETMG). The numbers
  are now ones the program does not use.
- **Large 64-bit programs without an exception table start at once** (2027-01-01): the search for their functions read the same code again for every function; 16 MB took over half an hour, and now
  takes under two minutes. The functions found are the same. One impossible address in what the decompiler notes no longer throws the whole program's source away.
- **Recovered Rust of deeply nested expressions is written at once** (2027-01-01): each side of an operation was written twice, so every level of nesting doubled the work, and a large program
  never finished. The Rust is the same.
- **Recovered Rust that the Rust compiler refused** (2027-01-01): a null pointer kept as a number, the address of a value that has no place of its own, the bits of a number written out, a
  structure whose fields lie over each other, and a null pointer used where it stands. An office suite of 3,743 functions comes back as 117 files, and a web browser of 12,896 as 639, that `rustc`
  takes without an error.
- **C++ of 1990s programs: the objects made before `main` and Windows' structures come back** (2027-01-01), with `CB_CPP_BEFORE_1998=1`: an object outside the functions is its definition, not the
  functions the compiler made for it, and a `RECT` or `MSG` on the stack is one structure with its fields' names, where it was separate variables of which the compiler could drop some. Values are
  worked out in the original's order, and comparisons keep its constants. Of Windows 95's CB32, 624 functions compile to the original's bytes under one of the settings its parts were built with, and
  of WB32, 861 (434 and 717 before).
- **64-bit Rust programs come back as Rust** (2027-01-01), in the source files they were made from: such a program keeps the file, line and column of every place it can stop with a panic, so
  a function is put in `crates/xlsx/src/xls.rs` where its code names that file, and the call of a panic says its place. Jumps that have no form in Rust are numbered blocks; a function Rust cannot say
  stays as C in a comment, with the reason.
- **64-bit C comes with the header it needs** (2027-01-01): `NAME.c` and `NAME.h`, where the types and helpers the C uses were nowhere. Functions that return nothing are `void`, and the stubs that
  call the system are assembly, `NAME_calls.asm`, which gives the program's own bytes.
- **C++ built with LLVM's library and without type information is recognised** (2027-01-01) and comes back as C++, not as C.
- **Windows 95 drivers: the addresses in them are all the original's again** (2027-01-01). In 33 of the 208 drivers of Windows 95 (EE16, NDIS, VMM's V86MMGR, VDD, IFSMGR, the
  CD-ROM and network drivers) a call to another part of the driver, in code that was not found as code, was written as a number: the linker then makes no note to the loader,
  and the rebuilt driver would have called a wrong place. `driver-source` writes the `call` or `jmp` itself now, also where text before it had been read as code, and the
  address of a place in a 16-bit segment in full. Five distances in VMM itself that it turns into jumps to its debug code by writing one byte are the loader's again too.
- **The check of a rebuilt driver compares the addresses the loader writes** (2027-01-01), each place and what it means: it left them out before, so such a driver passed.
- **CodeBreaker for Linux is one file as well** (2027-01-01): `CodeBreaker-linux-x64` holds everything, as the one-file program for Windows does, and leaves nothing beside itself. Every
  build on GitHub starts it, converts a program and draws the window with it on Ubuntu 22.04, Debian 12, Fedora and Arch. It is not in the downloads yet.
- **`version --licenses` shows CodeBreaker's own license and NOTICE too** (2027-01-01), which says whose each part is.
- **64-bit arithmetic in 32-bit programs is written as arithmetic** (2027-01-01): `(total * 100) / elapsed` in place of calls of `_allmul`, `_alldiv`, `_allshr` and the others, whose upper half was
  lost. Windows NT 4.0's Task Manager, built from its C, runs in it and shows the right numbers; over 100 of its programs use these, the disk drivers among them.
- **16-bit functions return as much as the original's** (2027-01-01). The ending that functions a Windows library exports have hid the upper half of a long: LZEXPAND's `LZSeek` and ten others
  returned two of their four bytes. The other way round, 53 functions of Windows 95 that return nothing and end with a question whether a far pointer is null were taken for longs.
- **Calls through a pointer in DOS programs** (2027-01-01): a far call is no longer handed the code segment as an argument, and a near call is written as a near call, not as a far one that
  would take two words off the stack on its return.
- **The functions of a 64-bit program without an exception table are found** (2027-01-01). EFI loaders and kernels of one's own often have none, and only their entry point came back as C.
  Now the functions they call, jump to at their end or keep the address of are found as well: the kernel of Picasso PC went from 1 function to 271. What only a computed address reaches is
  still not found. A program with the table is read as before.
- **HFS Plus disks open** (2027-01-01): `inspect`, `list` and `extract` read a Mac OS Extended volume, at the start of an image or after boot code, with files in many pieces and resource forks
  (each as `<name>.rsrc`). Nothing is written to one, and files the system keeps compressed are not unpacked.
- **Almost every `__try` comes back in the C of a 32-bit program** (2027-01-01): 4,156 of the 4,188 in Windows NT 4.0's own programs, where 3,504 did. A filter may choose and share its ends,
  code of a `__finally` may read the thread's block, and a store the compiler hid in a `__try` is kept. A small function in front of one with a `__try` is not taken for it.
  A `return` in the middle of a `__try` with a `__finally`, where Microsoft's compiler calls its runtime, is a `return` again.
- **Programs that import from a driver, and what Windows NT 4.0's programs showed when their C was built and run beside the original** (2027-01-01): the functions of `WIN32K.SYS`, `CLASS2.SYS`
  and the other drivers are known with their arguments. Tables that lie among the code with breakpoints between them, places counted from a table, and `p - _iob` are names now and no numbers; a table whose
  first index is a character is the right table (Microsoft's `printf` wrote no numbers). A store of what is there already, which asks whether a place can be written, stays. One `case` of a `switch` that
  leaves a `__try` no longer takes the next with it, and a structure read, counted with or written as a number, a field of a place that is two variables, and a variable with a quote as a character before
  it (`'\"'`) are written so that they compile.
- **32-bit C: room, tables and imports as the original has them** (2027-01-01), found by running Windows NT 4.0 with programs built from their C. A function that writes below its lowest named
  local has the whole of the original's frame (the Scheduler service wrote a number's digits backwards, over its caller's registers, and stopped). A loop over a table ends at that table's
  end, not at the name of whatever comes next (the runtime library's error messages, in some 49 programs), a table among the code ends where the code begins, a function of Windows that is handed on
  as a value is its name, and a piece of a number stored over a structure compiles (`scanf`).
- **32-bit C: arguments and tables of one's own** (2027-01-01), again found by running Windows NT 4.0 on programs built from their C. A call through a table or a pointer hands over what was
  put in ECX and EDX for it (DISK.SYS gave the HAL neither the disk nor its sector size, and Windows stopped at the start: 334 such calls with two). A table counted from one is itself,
  not the last byte of the table before it (ADVAPI32's password functions, 192 places in 74 programs), and a loop over a table among the code ends at the table, not at the name of the
  function behind it. An argument pushed before a jump belongs to the call it is counted for, one left out is a zero, and 3,748 more functions of Windows have their argument
  sizes, from the import libraries of the SDK and the DDK (four were wrong, `OleDraw` among them). The parts of an 80-bit number compile (OLEAUT32).
- **32-bit C: half of a register is stored, and three bytes are three** (2027-01-01), found the same way. Part of what a call left in a buffer is stored where the original stores
  it (the Event Log service of Windows NT 4.0 did not start: the path of its log had a length of nothing). The low three bytes of a number are cut out of it, where a cast cleared
  nothing (209 places in 133 programs; the video port driver answered success after a failure). A function that copies its arguments from the stack (NTBACKUP) and one that asks
  how long a segment is (NTVDM) are C that compiles.
- **32-bit C: a table keeps its addresses whatever its length** (2027-01-01). One whose length is no multiple of four was written as single bytes, with the original's addresses in it:
  the services of Windows NT 4.0 ended at the first remote call to the Event Log. Two stray bytes that look like a text no longer cut a table in two.
- **32-bit C: a field set after its structure is cleared is set after it** (2027-01-01). A value waiting in the field while a loop clears the structure was cleared with it: SCSIPORT of Windows NT 4.0
  stopped the system as it started. The raw bits of a fraction kept in a pointer's variable are handed on as the fraction (OPENGL32), INVLPG is C that compiles (NTOSKRNL), and names
  of one to three letters among the code are texts (T1INSTAL).
- **32-bit: methods behind a change of base are found, and a switch a loop enters with one value is a switch** (2027-01-01). A class with several bases has small methods that correct
  the object's address and run on into the real one: that one was taken for part of them, and the class's table kept the original's address (OLE32, COMDLG32, DIGSIG of Windows NT 4.0).
  A loop that begins with its switch came back as one call through the table's first word: the C library's `__strgtold12`, which reads a number, in 14 programs. An empty text among
  the code is a text (T1INSTAL).
- **32-bit: a class's table right behind a jump table keeps its methods** (2027-01-01). Such a table among the code was read as more of the jump table before it, and what it points at was
  no function. Found as well: a function behind a variable among the code that holds an address, and one behind an identifier made on one of Digital's machines (11 methods of OLEAUT32).
- **32-bit C: a loop over a table ends at the table's own end** (2027-01-01). It was written with the name of the variable behind the table, which is somewhere else once the C is built again
  (PSXSS wrote past its table). A table of texts, each in a place of the same size, is one table where a loop walks it up to the next name (OIPRT400).
- **32-bit C: arguments, callbacks and lists, found by running Windows NT 4.0.** A function has as many arguments as its callers pass, also where it reads
  fewer or sets up its frame late (Quick View crashed). A callback whose arguments are removed some instructions after the call is called as the C function
  it is (the file viewers showed an empty page). A variable whose address a function gave away changes with a write through a pointer: a list's head on the
  stack (SAMLIB freed the wrong entry).
- **32-bit C: whole tables, callbacks in mixed functions, and arguments pushed before a branch** (2027-01-01). A table whose own name covers only its first numbers goes on as far as the code steps through it: 11 of
  Windows NT 4's 19 file viewers told Quick View the wrong kinds of file. In a function that calls both C functions and others through pointers, the C functions are called as such (the same viewers'
  callbacks). Two calls that share what was pushed before the branch to them, and what takes it off again, each get all of it: Notepad's search upward with the case matched called `wcsncmp` with nothing. And a structure given half of a
  wider number compiles (Chat's `scanf`).
- **32-bit C: texts in tables, and callback arguments from every way to the call** (2027-01-01). A name in a table of numbers and names is
  read from the table, not from behind the first name: Windows NT 4's Word viewer wrote over its own stack (108 places in 58 programs). A
  callback gets the arguments that were pushed before a branch, or separately on each way to one shared call. Calculator and the 3D screen
  saver SS3DFO compile.
- 32-bit C: a C callback is no method because ECX counts a `rep`, or holds one of two functions of the C library (Windows NT 4's Word viewer VSW6 came
  back with damaged registers, FINDSTR crashed in a search for two texts). A function of no arguments (`__p__iob`) leaves what was pushed before
  it to the next call: FINDSTR /? shows its help. `movzx ax, byte` at every return gives two bytes back. A method that ends with a jump to another
  function takes its object. A function with the name of an import is not called in its place (DIGSIG's own CreateFileA called itself).
- **Windows calls keep their own arguments** (2027-01-02). In 32-bit C, a call through a register that holds now one Windows function and now another got the arguments of neither (RICHED32's
  `GetWindowLongA`), and a function imported by its number alone could get one argument too many or too few (RPCLTSCM's `setsockopt`). Both are called as the original calls them.
- **Calls through an object keep the count of their arguments** (2027-01-02). Where the object was read through ECX and pushed (SHELL32's `RegItems_AddToShellFolder`), or held in a variable of
  the program (Pinball's `FlipperRebounderControl1`), the count was dropped although it was known, and the C took the function's return address for its first argument. Now it is the argument.
- 32-bit C: a table whose first index is a large number, such as a menu command's, is counted from the table itself when its
  address lies outside the program. Task Manager of Windows NT 4 built again read its update speeds from the wrong place.
- 32-bit C: a function whose `__finally` is written behind its end keeps its arguments. The plain return of that block was taken for the function's.
- **Far more `__try` blocks come back in the C of a 32-bit program** (2027-01-01): a `__try` whose answer is whether it was caught, one in a loop or a condition, ways out that do more work
  behind it, jumps out of it, calls that are tried again, a value the handler needs as it was, the exception code without a filter, and a place that is only read to see whether it can be. One that still cannot
  be written says why in a comment and no longer stops the program: it runs, and an exception in it is not caught.
- **C calls the methods of a C++ object with their object** (2027-01-01). A call through an object's table, `(**(code_thiscall **)(*page + 0x18))(page)`, passes the object in ECX, in a loop over
  several objects as well. Without it a program written in C++ and brought back as C stopped at its first such call.
- **Tables that lie among the code are variables** (2027-01-01), a name at two addresses is written once, and functions without C that others use are declared: SHELL32 of Windows NT 4.0 builds
  from its C.
- **A changed Dell BIOS becomes a chip image again** (2027-01-01). `extract` a BIOS update, change what you like in `blocks/` and `pictures/`, add parts of your own, and `build FOLDER` writes
  `bios-new.rom`: changed parts are packed again the way Dell's are, and everything else keeps its bytes. Parts the start code reads straight from the chip, the processor's microcode among
  them, stay at their address. Without a change the image is the original's, byte for byte. It is an image for a chip programmer or an emulator: the header Dell's own updater
  checks is not made, so that program cannot install it.
- **Every routine of the Dimension 3000's BIOS has a name, and routines that answer in a flag say so in the C** (2026-12-31). The video, network and USB option ROMs are known as well: 1,124
  routines and their tables and variables, in `config/knowledge/pc/roms.json`. A ROM whose parts run in segments of their own is read that way, 32-bit code inside a BIOS is found, and a
  known ROM says where its code begins. In the C of any DOS program or ROM, a hand-written routine whose callers test the carry or zero flag returns it (`hdd_dma_allowed` was an empty
  function); a flag no longer seems to survive a call. Three faults that kept C with long names from compiling are gone.
- **Functions with an open list of arguments are found in more 32-bit programs** (2026-12-31): where the definition is broken over two lines, and where callers give more than the function
  names. A function whose first bytes are written over, and an argument read together with the next, are written as the bytes they are; an array of pages that nothing uses is left out.
  The stack pointer kept as a number is no array of 2 GB, and the library's answer to the Pentium's division fault goes with the library. A table's address
  kept where another function keeps a function's is counted from as a number: WIN32K.SYS of Windows NT 4.0 compiles.
- **A stub of an import is no function that calls itself** (2026-12-31): `jmp [import]` with the import's own name was written as one that never came back. The calls are the import's, and
  the stub is left out of a 32-bit program's C.
- **A switch over every character and -1 is read whole** (2027-01-01): the index the program checks (257 values) is taken, not the byte its table gives, and a table of places ends where
  one is outside the program. Functions whose only use is their address stay in the C, and the list of source files names the functions that have no C.
- **32-bit code that reads the processor's interrupt or segment table keeps the whole address** (2026-12-31). `sidt`, `sgdt`, `lidt` and `lgdt` move six bytes, of which the C had
  four; they are helpers that build now. Nine HALs of Windows NT 4 compile. A float used as a number, an address made a float, a NAN and a float in a structure keep their bits.
- **Functions behind a table are found in more 32-bit programs** (2026-12-31). A function that other code calls was missed when a table lay right before it and it began with an unusual
  instruction, or read a port as drivers do: WINFILE, SYNCENG and some network and disk drivers of Windows NT 4. A function of another DLL whose address is handed on is declared with
  its arguments, which the linker needs (OLE32, COMCTL32). A decimal number kept in a variable taken for a pointer is written as its bits; C has no such cast (PINBALL, MGA).
- **The C of more 32-bit programs compiles** (2026-12-31). Locals that share bytes are written at their own places in the function's frame, and so is a place of the frame that no local
  begins at; before, such a function named something that was declared nowhere (SKDLL, FASTFAT, CDFS and PROGMAN of Windows NT 4). A `switch` whose number the code never checks no longer
  loses its function (HAL's `HalBeginSystemInterrupt`). The Pentium's `rdtsc`, `rdmsr` and `wrmsr` are written so that compilers older than the Pentium take them.
- **A PC's BIOS comes out as source a person can read** (2026-12-31). The assembly of a BIOS is read at the address the chip has in the computer, and 695 routines are known by their
  code: each gets a name and a line on what it does (`cmos_read`, `floppy_recalibrate`, `hdd_dma_allowed`). Ports, CMOS bytes, the BIOS's variables and the handlers of the interrupts
  have their names too, and a message shown on the screen stands beside the line that shows it. The Dimension 3000's main BIOS and its three option ROMs build back to the same bytes.
  The C beside it compiles with Open Watcom (the larger parts with `-zm`, their C being more than 64 KB of code); it is for reading, the assembly is what builds the BIOS. The names were made
  on that one BIOS: another Phoenix BIOS gets those whose routines are the same in it.
- **Assembly of large 16-bit programs keeps its instructions** (2026-12-31). A program with more than 2,048 different instructions had them written as bytes, and so had the programs
  converted after it, since the trials are remembered. `les` and `lds` are written as instructions now, and so is a loop that counts with ECX.
- **Dell BIOS updates of the 2000s** (2026-12-31). CodeBreaker looks behind the Windows program in a file like `D3000A03.EXE` and finds the BIOS. `inspect` says which computer and version
  it is for; `extract` writes the chip's image, every block unpacked and the pictures shown at startup as PNG; `convert` turns the main BIOS, the option ROMs and the updater into source.
  Tried on one file so far, the Dimension 3000's A03.
- **Calls keep their arguments in the C of 32-bit programs** (2026-12-31). A function like `printf` takes another number of arguments at every call, and where the decompiler had lost
  track of the stack such a call was written with none: `PutMsg();`. The number is read from the original's own clean-up after the call now. The same goes for calls that go through a
  small jump to another DLL, as the network drivers of Windows NT do. Code that reads the thread's or the processor's own block (`fs:`) gets its address; it was a variable nobody set.
  A decimal number handed to another DLL keeps its bits. Found by building the C of 1,002 Windows NT 4 programs.
- **Your own file format in CodeBreaker: the `Addons` folder** (2026-12-31). A DLL put into a folder `Addons` beside the program is loaded before CodeBreaker's own format drivers.
  The kernel and the judge can't be replaced that way. The [guide](docs/guides/add-ons.md) has a complete small one.
- **The one-file CodeBreaker for Windows XP and every 32-bit Windows** (2026-12-31, not in the downloads yet). `CodeBreaker-32-bit.exe` is one file of 164 MB where the 32-bit folder
  held about 350. It writes the same C as the 64-bit one and its judge comes to the same verdicts (LZEXPAND.DLL rebuilt with both: 74 files, all alike).
  On Windows XP (a virtual machine, 512 MB) it ran from a disc: XP's version.dll came out as C, 96 of 96 functions, and the window opens. The judge was not tried there.
- **Less memory for the first decompile of a Windows program** (2026-12-31). The prototypes of Windows' headers are put into the knowledge base one at a time. XCOPY32 on a computer with
  little memory takes 105 to 111 MB, from 130.
- **The one-file CodeBreaker updates itself** (2026-12-31, not in the downloads yet). It downloads the new program, checks its SHA-256, starts it once as a test and then changes places
  with it; if anything fails the old one stays. The licenses are inside: `version --licenses`, or Licenses in the window's list of commands.
- **A 16-bit file is rebuilt with less waiting** (2026-12-31). A build goes through rounds, and each round wrote the C of the whole file again, though it is the same in all of them: it is
  written once now. The pieces of a segment's assembly are put through the assembler side by side and no longer one after the other.
- **A very long function no longer waits for all the others** (2026-12-31). A function longer than 20,000 instructions is tried again with room, on its own. That began when everything else
  was done, and one after the other; it begins when the first try ends now, up to four at once. KERNEL32 has one that takes 13 seconds alone.
- **The processes of one job share the processor's instruction table** (2026-12-31, Windows). Each copy of the judge and of the decompiler made the whole table of x86 instructions for
  itself, about 35 MB. The first one makes it now and the others read the same memory. Building COMDLG32 went from 2,483 to 1,967 MB at its highest, with the same source, verdicts and file.
- **Java is decompiled on several cores, in less memory** (2026-12-31). Up to five classes are written at once, and the lists of variables that every step copied are shared until one of
  the two changes. Minecraft Beta 1.6.6 went from 19 seconds to 6, and from 1,036 MB to 941; all 823 files are the same as before.
- **Kotlin's coroutines no longer end the Java decompiler** (2026-12-31). Such a class has no name and makes another of itself, so it was written inside itself without end, until the
  memory was full. It is a local class with a name now (`splitToSequence1`). A class whose base constructor is not found no longer crashes either. Kotlin's own library, 751 files, comes
  out in 10 seconds.
- **A converted Xbox 360 game uses a quarter of the processor time** (2026-12-31). A game waits for the graphics card in a loop that never lets go of its core. The console had cores to
  spare for that; on a PC it kept one busy at 100%. The thread sleeps now until the graphics side gets further. Pac-Man C.E. went from 1.13 cores to 0.33, still at 60 frames a second.
  Games converted before have to be built again.
- **A call through a pointer no longer passes the program's own code segment, in 16-bit C** (2026-12-31). What each call passes is read from the original's instructions, but only up to
  a function's first `switch`: its table of places is not code, and the reading stopped there. The calls behind it were guessed, and a far one got the segment of its own return address
  as its first argument. The reading goes on past the table now, and a far call says that it is far even where nothing is pushed for it. OLE2DISP, DSKMAINT, USER, UNIMDM, NETOS and
  NetMeeting's MNMSHCO_ had functions with that fault in use.
- **All of CodeBreaker in one `CodeBreaker.exe`** (2026-12-31, not in the downloads yet). The kernel, the format drivers, the judge and the workers can be linked into one program from the
  same source; nothing is unpacked when it starts ([how](docs/design/kernel.md#two-forms-from-one-source)). Settings, keys and the cache go to the user's application data, or to
  `CodeBreaker data` beside the program on a USB stick.
- **An Xbox 360 game is compiled when `--out` is a relative folder too** (2026-12-31). `convert GAME --out game\pac` wrote the source, then looked for its Build- script inside the folder
  itself and reported a failed compile.

## 4.0.3 — 2026-12-31

- **A segment stored in the stack is stored where the original does it, in 16-bit C** (2026-12-31). The C writer looked for the original's `mov [bp-n], ss` and `mov [bp-n], ds` and added a store of its own
  where it thought one was missing. The decompiler keeps those stores itself, so the writer's step is gone. It wrote a segment into null pointers and over right ones: NDDEAPI's password windows, a telephony
  function of TAPI and the modem control panel had that. About 60 functions in use as C in the 146 16-bit files of Windows 95 have a needless line less. OLECLI and OLESVR did need one, the segment of the name of their
  window class: the decompiler follows DS through every copy an exported function makes of it now.
- **A place counted from a field's address is as wide as the field, in 16-bit C** (2026-12-31). `&p->field + i` read through a segment was one byte: a routine of Windows 95's Program Manager compared one byte of
  a two-byte offset, and DSKMAINT never found the end of a long file name's entries.
- **A number in 16-bit C is no longer written as a segment** (2026-12-31). The decompiler gives a program's segments numbers of its own, and they began at 1000h: where a function also
  used that segment, the program's own 1000h or 1008h became one too. THREED.VBX missed a message (`a4 == 0x1008` compared with the data segment), COMMCTRL tested a flag of 1000h
  against its code segment and AVICAP handed one over in place of its options. About 25 functions in the 146 16-bit files of Windows 95 had it, five of them in use as C. The numbers
  are ones that programs do not use now. The other way round, a function that hands its own code segment over (`push cs`) says so (`codebreaker_cs()`): TAPI, MSVIDEO and MMSYSTEM gave
  a number that is no segment at run time. A segment whose only function takes registers has a name too.
- **A copy into the stack goes there in 16-bit C** (2026-12-31). Where a near pointer is made far, the C writer worked out from the text whether it points into the stack; it asks L2 now,
  and that guess is gone too. Functions in 14 of the 146 16-bit files of Windows 95 had their copies in the data segment instead (USER, KRNL386, GDI, SYSDETMG and NetMeeting among them),
  all of them still kept as their instructions. L2 no longer calls a pointer one of two segments because a variable it went through also held another.
- **A 16-bit routine is no longer said to change DS because of its jump table** (2026-12-31). The build keeps a function as assembly when it calls a routine that leaves DS changed. That was read from
  top to bottom, so the numbers of a jump table hid the `pop ds` behind them; now every way to a return is followed. 102 routines of Windows 95 are cleared; one whose ways cannot be followed is judged as before.
- **The 16-bit C writer no longer guesses which segment a read is in** (2026-12-31). What is read through the stack or a far pointer is what L2 states, and the code that worked it out from
  the text is gone. The C of the 146 16-bit files of Windows 95 stays the same but for a byte that DSKMAINT cleared in the wrong segment and shorter C in GDI and MCIAVI. A pointer kept
  through a near one is written as a 32-bit offset or a far pointer as its value is: 17 places in KRNL386 and USER said the other.
- **CodeBreaker links with a linker of its own** (2026-12-30). Rebuilt modules, `cl`, `link` and drivers no longer go through Open Watcom's. A rebuilt 32-bit module is
  the same file but for the words of its DOS stub, the time stamp and, in a few, the order of two imports. Ours does not make programs
  for OS/2, NetWare, ELF, Phar Lap, QNX, DOS/16M or RDOS, and no overlays. Open Watcom's linker is no longer in the program.
- **A byte or a half of a wider number keeps its sign** (2026-12-31), in C of 16 and 32 bits. Two bytes were compared for equality where one had a sign and the other not, which is never
  equal from 80h on (SYSDETMG looks for a function number 81h, a routine of NetMeeting for F2h and F7h), and the upper half of a screen position lost its sign when it was made wider:
  KERNEL32's console functions took a row above the top for one of 65,000 and more. 18 functions in the 146 16-bit files of Windows 95 change, and 31 in seven of its 32-bit files.
- **Two kinds of wrong address in rebuilt 16-bit modules** (2026-12-31). In a function kept as its instructions, the place of a text or a number in the data was written as the offset of a
  function that has the same number (`push ds; push 5558h` in SETUPX is a text of a message), and the address of a function at the start of a segment could stay 0 (`mov cx, 0; mov dx,
  seg X`: COMMDLG gave three edit fields another function as their window procedure). Six functions in 18 modules of Windows 95 had a wrong address: in COMMDLG, DIALER, SETUPX (2),
  SUWIN and SYSDETMG.
- **CodeBreaker deletes its temporary files** (2026-12-30). What a build or a check wrote to `codebreaker` in the folder for temporary files stayed there for good, millions of files after
  some weeks. It goes now when the program ends, and what a killed program left goes when the next one starts. `CB_BUILD_FILES=1` keeps it, to look at.
- **When the check of a module crashes, the message names a file that says where** (2026-12-30). `Judge.exe` leaves the stacks of its threads and a minidump in the state folder's
  `judge_crashes`; the last three are kept.
- **A `char` in 32-bit C has a sign when it is built** (2026-12-30), as Microsoft's compilers give it and as the C means it: `case -1`, `c < 0`. Before, such a test never came true in the
  rebuilt program. In ten modules of Windows 95, 11 more functions are found right.
- **Assembly source of DOS programs and drivers is written in words every assembler takes** (2026-12-30): `les di, dword ptr [si]`, `lods word ptr es:[si]`, `fmul st, st(5)`. The first had
  no size, which no assembler takes, so such instructions were written as bytes. `DRVSPACE.BIN` has 65 instructions as bytes now, 128 before.
- **`codebreaker nmake` works through a makefile** (2026-12-30), called as Microsoft's NMAKE is: macros, rules for file name extensions, `!IF` and the other directives,
  files written in the makefile, `TOOLS.INI`. The `cl`, `link`, `lib`, `implib`, `ml` and `rc` in it are CodeBreaker's own; `--target i86` makes them build for 16 bits.
- **Every read and write of a 16-bit function says how wide it is and which segment it is in** (2026-12-31), from the instruction itself. The middle form (L2) carries it to every
  language's writer, which had to work it out from the text again. A function that leaves one open keeps its instructions; none of the 28,581 functions in Windows 95's 16-bit files does.
- **16-bit C reads its stack where the original does** (2026-12-31). A library's stack is not in its data segment, and the C writer worked out from the text which near pointers point into
  the stack. It asks L2 now. Functions in NetMeeting's MNMSHCO, GDI and SYSDETMG read the data segment instead, and every check had let them pass. L2 itself called some near reads far
  (through a cast, or of a member: `*(int *)p`, `p->x`); it no longer does.
- **16-bit C: a variable of a Windows type has its name too** (2026-12-31): `HWND hwnd`, `HDC hdc`. The type's name counted as the variable's, so most of them stayed `a5` or `iVar1`.
- **32-bit C: more of it means what the program did** (2026-12-31). Found by building the C of 1,002 programs of Windows NT 4 with Microsoft's compiler of 1995:
  - A global that is a floating-point number is declared as one. As a whole number of the same size, `x * k` took the bits of `k` for its value. A double made of two whole numbers, or read as one, keeps its bits (COMPACT's ratio).
  - A table of another module is as long as it is: the hardware layers of Windows NT wrote their functions over the import after `HalDispatchTable`.
  - A driver's port instructions say their size (`_inp`, `_inpw`, `_outpd`), and what C has no function for (`int 6`, a copy of a text in pieces) is declared where it is used.
  - A text keeps its backslashes, a message that lies in the code is a text and no function, and a function that takes an open list of arguments has one (`f(a, b, ...)`).
  - A place in the frame no local begins at, a small array set as one number, an empty last `case` and a function handed on by its address are written so that a C compiler takes them.
- **C of Windows NT drivers gives the kernel its arguments** (2026-12-30): `KfLowerIrql`, `IofCompleteRequest`, `InterlockedExchange` and 40 more functions
  of the kernel take their arguments in registers and were called with none (137 of Windows NT 4's drivers call them). The argument sizes of 1,074
  functions of the kernel, its hardware layer and its driver libraries are known now, from the driver kit's own import libraries.
- **32-bit C names the variables of other modules** (2026-12-30): `KeTickCount`, `IoFileObjectType` and `_adjust_fdiv` are declared and used by name. The
  second half of `KeTickCount` was read at a made-up address. A call of an import's stub is a call of the import (`DbgPrint`, no `DbgPrint_thunk`).
- **32-bit C: a `__try` that is left in several places has its `__finally` once** (2026-12-30), as the file system drivers of Windows NT 4 do nearly everywhere.
- **32-bit C: locals used in more than one way are written so that a C compiler takes them** (2026-12-30): a local declared as a number and used as a pointer
  has the cast and steps by what it points to (DISK.SYS stored a partition's type at the wrong place), one read wider than it is reads the bytes behind it, and a structure of two or four bytes is given a number as a number.
- **The C of a 16-bit program keeps the segment of its far pointers, and says so when it does not** (2026-12-30). A place worked out from a far pointer keeps its segment through every cast; a
  function of NetMeeting (MNMFT_) read its own data segment instead. A 16-bit build refuses C that loses a segment and keeps the instructions; RECOVERY.md names the place. A store through a
  near pointer and a segment kept in globals is as wide as what the pointer points to (NetMeeting's MNMSHCO wrote one byte of four).
- **The check of 16-bit programs compares what each call is given** (2026-12-30): the bytes passed, call by call, and what is taken off the stack afterwards. It found a call in SYSDM.CPL that
  passed too little. `cb_calls16 ORIGINAL FOLDER IMAGE` does it for a finished module without compiling anything.
- **Two kinds of wrong address in rebuilt 16-bit modules** (2026-12-31). In a function kept as its instructions, the place of a text or a number in the data was written as the offset of a
  function that has the same number (`push ds; push 5558h` in SETUPX is a text of a message), and the address of a function at the start of a segment could stay 0 (`mov cx, 0; mov dx,
  seg X`: COMMDLG gave three edit fields another function as their window procedure). Six functions in 18 modules of Windows 95 had a wrong address: in COMMDLG, DIALER, SETUPX (2),
  SUWIN and SYSDETMG.
- **The check of 16-bit functions no longer refuses what is right** (2026-12-31). It refused some functions that were the original's own instructions: DEFRAG had 18. A number that is by
  chance the address of an import or of a function is a number now; an address an input takes from the original's data is the rebuild's in the rebuild; a byte a call leaves in a local is the
  same byte for both. What lies at a number that is by chance a place among the function's own arguments is not compared, and `lstrlen` answers no length that no text
  there can have. Functions with floating-point instructions are run as they are: before, the loader wrote over each such instruction. `cb_calls16 --own ORIGINAL FOLDER` checks the
  check: it judges the functions of a finished module that are still the original's instructions, and fails for one it does not find the same, except those
  `config/build/own_not_the_same.txt` lists with a reason.
- **Windows 95: Device Manager opens again** (2026-12-30). An address kept in four bytes, stored through with nothing to say what it points to, was written in 16-bit C as a pointer to bytes, and
  COMMCTRL stored one byte of four. It is now as wide as what is read or stored there. The check of 16-bit functions had let it pass, because the memory held the same value already: a store
  over the same value counts now, unless the function read it first.
- **CodeBreaker deletes its temporary files** (2026-12-30). What a build or a check wrote to `codebreaker` in the folder for temporary files stayed there for good, millions of files after
  some weeks. It goes now when the program ends, and what a killed program left goes when the next one starts. `CB_BUILD_FILES=1` keeps it, to look at.
- **The programs no longer name the folder they were built in** (2026-12-30). An error report still says which source file it comes from, as `kernel/Runtime/src/fs.cpp`,
  without the path on the computer that made the download.
- **The C of a 32-bit Windows program has names, tables and types where it had addresses** (2026-12-30). A function nothing names is called after what it does (`msg_CannotOpenFile`,
  `print_format`, `do_CreateFile_ReadFile`, `WinMain_part2`) and no longer `sub_4019CB`; a comment over it says the name is made up, from what, and where the function is. This needs no
  symbols, SDK or DDK. Variables have names, texts stand where they are used, parameters have Windows' types (`HWND hWnd`), and the program's tables are in a new file, `<program>_data.c`.
  The headers of the Windows NT 4 SDK and DDK are read when they are in the `reference` folder.
- **A Windows version's programs are decompiled with its own DLLs' argument sizes** (2026-12-30). The size of a DLL function's arguments, once read, was used for
  every Windows: Windows 95's `RtlAllocateHeap` takes 8 bytes and Windows NT 4's 12, so NT 4's programs asked for memory without saying how much.
- **C reads the thread's block through FS** (2026-12-30): `fs_dword(0x18)`, a helper in the program's header, where it read a variable nobody had set (261 programs of Windows NT 4).
  WSHNETBS.DLL's C, built with Visual C++ 4.0, now answers as the original does in 20,200 calls.
- **A function whose first instruction stands before its frame begins there** (2026-12-30): `cmp [variable], 0 / push ebp / mov ebp, esp`, as Visual C++ 4 writes. Its C tested a flag nobody
  had set (`in_ZF`; 105 programs of Windows NT 4, SPOOLSS's AddPortEx one).
- **C for Visual C++ 4.0 compiles in more cases** (2026-12-30): a variable of 2 GB that nothing reads is left out (46 functions of Windows NT 4), and `NdrClientCall`, which takes any number
  of arguments, is `__cdecl`. A `__try` with a `__finally` is written as one, and so is a `__try` whose handler uses an argument that a function was given the
  address of (every RPC stub has a `__finally`). A Windows function without arguments (`GetLastError`) is `__stdcall`, as Microsoft's import libraries name it.
  Also written now: a filter that puts the exception's code in a variable first (the entry of every file-system driver), a function that ends with a jump to an import, a
  `__try` and handler that end alike, and a `__finally` the code runs into with the place behind it pushed (code made small; the argument size of such a function was read as 0).
  In six programs of Windows NT 4: 276 `__try` written where 146 were (every RPC server stub of ADVAPI32 has two).
- **A C++ program with a very long expression no longer ends CodeBreaker** (2026-12-30). CRTDLL, MSVCRT and MSVCRT20 of Windows NT 4 did (exception 0xC00000FD).
- **Judge.exe has no decompiler in it again** (2026-12-30). Decompiling whole folders had brought it in two days before.
- **Windows 95: NetMeeting's 16-bit programs find the end of their lists** (2026-12-30). The offset of a place in another segment, compared with a near pointer in 16-bit C, never matched, and a
  loop went on without end. The address of a local passed with its segment after it takes two words again, not three.
- **The check of 16-bit functions looks at what a call is handed the address of** (2026-12-31). A record in the frame was compared as "a place in the stack" and a wrong number in it passed.
  Now the bytes the function stored there before the call are compared, in the frame and in the data segment.
- **The check of 16-bit functions builds tables of far pointers beside the code whole** (2027-01-01). A pointer into the data in such a table got segment 0, for the small module the check
  builds had the data under another name. SYSDETMG has such tables; the rebuilt modules themselves were right.
- **The check of 16-bit functions compares the records that calls are handed** (2027-01-01). A record on the stack whose address goes to a call is held against the original's, byte
  for byte, but for what the original itself left there by chance. An input on which two of the known causes meet is left out, and one on which only the original ends in time is no fault.
- **The checks of 16-bit functions and of drivers see a whole double** (2026-12-31). Of eight bytes stored at once the emulator's record kept four, and 1.0 and 2.0 were the same.
- **The check of 16-bit functions knows programs and Windows 1.0 better** (2026-12-31). A program has its stack in its data segment. The original gets as many steps as its C. A function of
  Windows takes from the stack what it took in the module's own Windows: read from the modules beside it, else from what the module pushes. An input on which the original goes by what
  happened to lie on its stack is left out, and the verdict says how many.
- **The check of 16-bit functions goes into every case of a switch** (2026-12-31). Where a function jumps through a table, each case is asked for, and the instructions behind the table count as
  not run until they are. Each word a function reads is given a number above 255 as well, so that C that reads one byte of it is found.
- **The check of 16-bit functions tries bytes from 80h on** (2026-12-31). A byte that is compared with such a number, or with another byte, is given one: by the calls and interrupts that
  answer it, behind the pointers and in the arguments. C that takes a byte without a sign for one with a sign goes wrong for these only, and some of it passed.
- **The check of 16-bit functions is stricter** (2026-12-30). A function that takes arguments in registers is run with many values there, not one. A run that writes more than its record keeps is
  judged by its calls and its result.
- **Windows NT's symbol files (`.DBG`) are read** (2026-12-30). Put them in the `reference` folder: a module's functions get the names Microsoft gave them, private ones too, and its C is
  split into the source files it was built from. They are used only for the very build they were made with, and also work where the code was reordered after linking (WIN32K.SYS).
- **Windows 95: WordPad prints** (2026-12-30). A negative 32-bit number whose digits do not fit a signed 16-bit `int` is written with its `L` in 16-bit C: without it the compiler read `-0x8001` as
  32767, and the rebuilt GDI refused every page it played back to a printer.
- **Converted Xbox 360 games build with a fraction of the work and space** (2026-12-30): the runtime they run on is one DLL, `Xbox360.dll`, ready-made in the download, and a game's
  build compiles only the game and its mods. Pac-Man C.E.: about a ninth of the compiling, and none of the 487 MB of runtime build files. A game converted before gets it when it is built again. In a checkout the first build still makes the DLL, once for all games.
- **The download's 1,700 loose files are built into the program** (2026-12-30): its tables and processor descriptions are in `Core.dll`, and it reads them there without unpacking
  anything. Beside the 64-bit and the 32-bit program only the licenses, a settings example and the folder for a console's own keys are left. CodeBreaker's own code that is compiled
  into converted programs is written into the state folder when something is converted that needs it, as a compiler wants files. An update from 4.0.2 removes the loose files.
- **The address of something imported is written as that, not as a made-up number** (2026-12-29): `return -475715312;` was the decompiler's own placeholder for it.
  376 places in 28 files of Windows 95 had one, most of them in programs made with MFC. The C reads the import's slot, the C++ names the import, and a rebuilt program
  reads its own slot.
- **Converted Xbox 360 games: sound that got stuck, and games that waited for it** (2026-12-30). Two of a game's sound threads using the sound decoder at the same time could read a context half
  written, or lose a command; the sound then looped or stopped, and loading could wait for it without end. Minecraft: Story Mode showed a black screen instead of its episode. A game
  converted before only has to be built again.
- **Converted Xbox 360 games: a jump table is no longer taken for a function, and a jump into the middle of another function has somewhere to go** (2026-12-30). The first cut a function off at
  its `switch`, the second stopped the game when it got there. A game converted before has to be converted again.
- **Converted Xbox 360 games: far fewer freezes the first time a scene is seen, and new objects no longer start black** (2026-12-30). The graphics driver's own compiles (pipelines) are done on other
  threads, as the shaders' were, and while a new object's shaders are compiled the window keeps its last picture, for half a second at most. A game converted before only has to be built again.
- **Converted Xbox 360 games: a settings panel in the window** (2026-12-30, issues 6 to 8 and 10). F2, or BACK and START held together, opens it: vsync, a bar with the frame rate (F3), full screen
  (F11). Each change is kept. `vblank_rate` in `console_settings.ini` lets a game run faster than 60 frames a second. The program waits less for the graphics card, and `CB_FAULT_DUMP`,
  `CB_GPU_TRACE_CONSTANTS` and `CB_CORES` are new switches. A game converted before only has to be built again.
- **Converted Xbox 360 games: shaders that write to memory** (2026-12-30, issue 12). Unreal Engine 3 moves its textures that way, and they came out scrambled. Every format is written, from
  vertex, tessellated and pixel shaders. `render_path = host` in `console_settings.ini` can make games that use the 24-bit depth buffer a lot faster. A game converted
  before only has to be built again.
- **Converted Xbox 360 games: smoother edges in a large window** (2026-12-30, issue 11). `Smooth edges when enlarged` in the F2 panel (`upscaler` in `console_settings.ini`, off by default)
  enlarges the picture along its edges instead of evenly.
- **Converted Xbox 360 games: a picture between every two of the game's** (2026-12-30, issue 11). `Pictures between frames` in the F2 panel (`frame_generation` in `console_settings.ini`, off by
  default) makes a game of 30 frames a second look like 60, on a monitor that shows at least about twice as many as the game makes. It adds half a frame of delay, and is not always right.
- **Converted Xbox 360 games: your own commands and changes** (2026-12-30, issue 19). C++ files in the project's `mods` folder are built into the game: they add commands to a prompt in the
  window (the key left of 1), run something every frame, or replace one of the game's functions. The Xbox 360 runtime page says how.
- **Converted Xbox 360 games: pixel shaders compiled before they are needed** (2026-12-30, issue 16). Those in the game's program are compiled in the background when it starts;
  `CB_BUILD_SHADERS=1` does it for all of its files at once, and can be stopped and started again.
- **Converted Xbox 360 games: less waiting for shaders, less work per frame** (2026-12-30, issues 8, 16 and 19). Shaders compiled in an earlier run are read by threads of their own and never
  wait behind a compile; both shaders of a draw compile at the same time; a texture nothing wrote to is not compared again each frame (Ms. Pac-Man: 42 checks in 600 frames); and sampler
  tables stay, where a full heap made the game wait for the graphics card.
- **Converted Xbox 360 games: `XSessionArbitrationRegister` answers** (2026-12-30, issue 17): a match with ranking found random memory instead of its players.
- **Converted Xbox 360 games: a game can ask which kind of drive it is on, and starting XAuth (web services signed for Xbox LIVE) fails instead of stopping the game** (2026-12-30). Minecraft: Story
  Mode asks the first when it starts and showed "XAM message 00020021 to app FE ... is not implemented" (`XContentQueryVolumeDeviceType`). A game converted before only has to be built again.
- **Converted Xbox 360 games: `GetFileInformationByHandle` and `SetThreadPriorityBoost` work** (2026-12-30).

## 4.0.2 — 2026-12-30

- **One download for Windows, `CodeBreaker-4.0.2.zip`** (2026-12-30): it holds the 64-bit and the 32-bit program and runs the one the computer needs, from Windows XP on and from a USB
  stick too. It and the Linux download hold no source code any more, only the programs and the files they read. 4.0.0 and 4.0.1 look for the ZIPs of before, so they say that 4.0.2 is
  out but can't install it: get it by hand once.
- **WANGIMG.EXE's source is written whole** (2026-12-29): a method that returns a floating-point number compiles, and so do its callers; a structure that holds
  an array of another structure no longer stops the writing.
- **`codebreaker ml`: an assembler of our own for the language of Microsoft's MASM 6** (2026-12-29), called as ML is (`ml /c /Fo a.obj a.asm`): macros, structures,
  `PROC` with arguments, `INVOKE`, `.IF`, 16 and 32 bits. `codebreaker cl` takes `.asm` files with it, where it needed Microsoft's program before, and module builds with
  `CB_OWN_FRONT=1` use it in the place of Open Watcom's assembler, which is no longer part of CodeBreaker. It makes OMF objects, COFF objects with `/coff`, listings with `/Fl` and CodeView records with `/Zi`.
  `/FPi` marks floating point instructions for the emulator's library, as ML does.
- **Converted Xbox 360 games: most of the faults reported on GitHub are fixed** (2026-12-29, issues 4 to 8, 10 and 12 to 18). A game converted before has to be converted again for the first point.
  - Converting: `dcbz128` clears 128 bytes, not 32; `vmaddfp128` and `vnmsubfp128` mixed up two operands; a switch whose index is also kept elsewhere has its
    cases found (MS.PAC-MAN stopped when a game was started); the update programs on a disc are left alone.
  - Sound: it goes on when the device changes, no longer breaks up when the computer is busy, no longer stops for a quarter of a second, and `CB_AUDIO_MUTE` no longer
    leaves the game muted in Windows' mixer.
  - Picture: gamma textures, 2x MSAA positions, 16-bit and stacked textures, and no wait for the graphics card at each visibility test. The first time a scene is seen, the last picture stays
    until most of its shaders are compiled, on more of the processor, instead of a black scene that fills in.
  - System calls: two saves at once, presence, muted players, session details and search, system link, tasks, and another player's achievements answer as they should. A race that
    ended a game while memory was watched, and a crash of the profiler, are gone.
  - A game started from a dashboard finds the Guide there, and goes back to the dashboard. Its window has the game's name.
- **The `switch` of a DOS program is read in its own segment** (2026-12-29): its table was looked for in the 64K that the code's address lies in, right only for a program
  whose segments begin there. NET.EXE of Windows 95 lost three functions to it; its SELECT.EXE has 10 switches now, where 3 were found.
- **A local's far address given to a function is both of its words** (2026-12-29): the stack's segment, pushed as it is, was taken for a register saved, and the call had the
  offset alone. Open Watcom's compiler made up for it, others passed too little.
- **A decompiled file says which functions have no C, and why** (2026-12-29), in a list at its end.
- **A rebuilt 16-bit program's data segments are loaded as the original's** (2026-12-29): the linker made them fixed and not shared, since only two of the classes in the automatic
  one were named. SUWIN's and DEFRAG's are moveable, and SUWIN has one data segment for all its tasks.
- **A 16-bit build says which calls a function lost** (2026-12-29): the calls of each function rebuilt from C are read beside the original's, all of them, also where no input of the
  check gets to. The report names a call that is gone, one that can no longer come where it did, and a loop with no way out.
- **What follows an `int 3` in a function is no longer lost** (2026-12-29): the decompiler took the stop for a debugger as the function's end. NETDI of Windows 95 goes on
  after it, to close its file. Where only filler or another function follows, the function still ends there.
- **The 16-bit check finds a loop that never ends** (2026-12-29): a run that was cut off counted as the same as the original's when it had done nothing differently so
  far. Setup of Windows 95 hung in two such functions. Where the original returned, the rebuilt function now gets 16 times as long, and has to return as well.
- **Converting an Xbox 360 game compiles it too** (2026-12-29): the project was written and the compile left to its `Build-` script. The window and `convert`
  show how far the compile is and say whether there is a game to start. Without Visual Studio or clang-cl the game is still converted, and what to install is said.
- **A cancel while a conversion's source is compiled stops only the compile** (2026-12-29): it threw the finished source away as well. Java games too.
- **A 32-bit function gives its result back where it ended in a bare `return;`** (2026-12-29): one that hands on what a call gave it, or uses the value for something else
  first, was written without it, and its callers got whatever was in the register (`MFCANS32.DLL`'s memory function, called 156 times; a list search of `MFC40.DLL`).
  In eight files of Windows 95, 137 such functions had a caller that uses the result; 3 are left. The check finds C wrong that gives nothing back where a caller in the
  program reads it.
- **A method that only hands its object on to another call is seen to take it** (2026-12-29): `push ecx` before a call was read as room for a local, and the callers gave
  the method no object. Wang Imaging of Windows 95 crashed as it opened a picture; its `SetProperty` functions are of this shape, as in other MFC programs.
- **A 16-bit module's own function addresses follow a function that moved, also at offset 0** (2026-12-29): instructions kept from the original that give a far address
  named its segment but left an offset of 0 to 9 a number, so a callback could go to another function. `USER.EXE`, `MNMNET_.DLL` and `TYPELIB.DLL` of Windows 95 had
  five such places. The report of a build says when an address could not be followed.
- **`Build.cmd` says when a build of chosen targets failed** (2026-12-29): it came back as 0, a build that worked, to whatever had run it. The test programs of one
  area each (`cb_tests_core` and others) link again.
- **A conversion always says whether the program was compiled, and whether it is ready to run** (2026-12-29), in the window, on the command line and in the log: "Compiled: yes,
  build/lz32.dll. Ready to run: ...", "Compiled: not attempted. ..." with why and what to do, or "Compiled: attempted, and it failed. ...". It said only how many files were
  written, which for a 64-bit program or an Xbox 360 game left one to guess. A .NET program that is built again is kept, in the `build` folder; it was thrown away.
- **An Xbox 360 game's `Build-` script says how it ended** (2026-12-29) and waits for a key. Without Visual Studio where it was converted, or without its Clang, its window
  closed without a word. It looks for the Visual Studio of the computer it runs on, and `Play-` says when the game has not been built yet.
- **CodeBreaker keeps a log of its runs, `codebreaker.log`** (2026-12-29), in the state folder (`work/state`, or the work folder's `codebreaker`): each start of the
  window or a command, the files converted, warnings and errors, how the run ended and how long it took, and a crash with where it was. At 4 MB it becomes
  `codebreaker.old.log`, in place of the one before. `CB_LOG_FILE`, or the setting `log_file`, puts it elsewhere; `0` keeps none.
- **Checking a big 32-bit file no longer stops now and then with "the judge stopped before it answered"** (2026-12-29): `SHDOCVW.DLL`, `MSJAVA.DLL` and
  `DECPSMW4.DLL` of Windows 95 did. A function that jumps back past address 0 made the emulator library read through what was left of a table. Such a run ends there now.
- **Correct functions that call `wsprintf` are no longer found wrong** (2026-12-29): the emulator took the arguments of such a call off the stack a second time when
  the caller did so a few instructions later instead of at once.
- **The check of 32-bit programs turns away fewer correct functions** (2026-12-29): the sizes of 283 calls' arguments are right now (`PtInRect` and others that
  take a structure or an 8-byte value by value were too small or missing), and a call that fills a structure, such as `GetClientRect` or `GetTextMetrics`, does so in every
  run, where a function had read what earlier calls left in memory. Of `COMCTL32.DLL`'s 1,119 functions 723 are verified, 692 before. Of 643 functions broken on
  purpose in three programs it misses one more than before. Programs are judged again the next time they are checked.
- **A folder of programs stays within 256 MB on an old computer** (2026-12-29): a big program was begun by a process that still held what the ones before it
  had left. With little memory it starts in a new one: `MSJT3032.DLL`, the heaviest of Windows 95, no longer goes over 300 MB behind others. The C is the same.
- **C no longer calls a function without the object it takes in a register** (2026-12-29): `MSHTML.DLL` of Windows 95 has a small function that takes its object in ECX
  and ends in a jump through a table, so nothing said that it takes one. Its caller became C that gave it none, and typing in a form on a page ended Internet Explorer.
  A 32-bit function that calls such a one stays assembly now. `build --microsoft` links `MSVCRT20.DLL`, which has a `_setjmp` of its own, and `MSHTML.DLL`.
- **`build --microsoft` links every 32-bit file of Windows 95 that was tried, 632 of 632** (2026-12-29): `KERNEL32.DLL`, whose first words
  the 16-bit kernel reads, and `IR41_32.AX`, whose MMX the assembler of the time does not know, were among the last. A short jump kept as its
  bytes no longer lands two bytes off, and numbers among the code that read as instructions keep their bytes.
  Found in Windows 95: a word that is pushed stays a word (a double word was a blue screen in `KERNEL32.DLL`), and what all processes share is
  a section of its own where a module has other data too (`SHELL32.DLL`, whose own data was shared as well).
  Several numbers exported for one function are all there: the linker kept one, and `GDI32.DLL` could not load. The exports and the imports are compared after each link:
  a function imported from a module with a dot in its name, `WINSPOOL.DRV`, had part of the module in its own, and `MFC30.DLL` did not load.
  A C++ method whose declaration had a space before its bracket was called without its object, and Paint ended in `MFC30.DLL`'s status bar.
  A function whose C leaves out the result it is declared with stays the original's instructions: `MFC40.DLL` gave a program a number where it asked for an address.
  A code section the module looks for by its name is kept: `KERNEL32.DLL` gives its `_INIT` back when it has started, and without one it gave back other pages of Windows'.
  A call to code that stands among the data is a direct call for Microsoft's assembler too: it had made 14 of `KERNEL32.DLL`'s calls through what is there, and programs of Windows 95 ended in a blue or black screen.
  A function no C was made for keeps its place among a library's exports: `VSWPF.DLL` was built without its `VwStreamRead`.
  The sections of a rebuilt file have the rights of the original's: its imports and resources were writable and not shared, and Windows 95 stopped with a blue screen as `USER32.DLL` was loaded; a driver's code and data could be paged out.
- **C++ of the 1990s comes back as C++** (2026-12-29): the classes of an MFC program without type information are named by the records MFC keeps of them
  (`CWnd`, `CDialog`, and what the program derives from them). What Visual C++ 2 and 4 call to destroy a function's objects is shown where it is called, and a
  destructor that nothing but such pieces reach is found: `CB32.EXE` of Windows 95 had 41 loops without an end in place of them, and has 12. A call through a pointer in
  a 32-bit program is given arguments of 32 bits. `CB_CPP_BEFORE_1998=1` writes C++ that Visual C++ 2 and 4 read: of `CB32.EXE` and `WB32.EXE`
  24 class files each were tried with 4.0, and all compile.
- **A 32-bit build says how much of its assembly is the compiler's own** (2026-12-29): the pieces that destroy a function's objects when a C++
  exception goes through it. Nobody wrote them. Of `WORDPAD.EXE`'s 1,463 functions kept as instructions they are 316.
- **DOS programs that end at once no longer crash the rebuilt Windows 95** (2026-12-29): in `WINOA386.MOD`, code that no list of functions names jumps into the
  middle of a function that had become C and was placed elsewhere. Such a function stays assembly now. C is also refused again where a call passes a value
  in a register or changes the data segment, which C cannot say: those rules had stopped finding anything without a word. New ones refuse a 32-bit register passed as
  its lower half, and C that names a place past the end of its own array.
- **WinCompiler, a C compiler of CodeBreaker's own, has its 16-bit start** (2026-12-28): it writes what Microsoft C 8 would for the same C. `score16` uses it;
  rebuilt programs are made as before unless `CB_WINCOMPILER=1` is set. Built with it, Windows 3.1's `SHELL.DLL` gives for each of its 26 exports, called with zeros,
  what the original gives. Of 7961 results of small test functions 6626 are Microsoft's, byte for byte
  ([own-compiler.md](docs/development/own-compiler.md)). It takes records as values, calls through any far pointer, `_fastcall`, `_stdcall` and `_based(_segname())`.
- **A module's report names the exports that differ** (2026-12-28) and says what each gave. An export that runs long is called again with room to end; where a run
  was cut off, what AX held there no longer counts as its result.
- **An `enum` is two bytes to `score16`** (2026-12-28), as it is to Microsoft C 8. It was one byte, which moved what follows it in a record.
- **`1 && 1 ? v : l` with an `int` and a `long` is a `long`** (2026-12-28) in every C program CodeBreaker compiles. Where the front end knew the condition only after
  it had joined two constants, the value kept its own size, and a function called with it got two bytes too few.
- **`score16` gives a result for Windows 3.1's `SHELL.DLL`** (2026-12-28): the header written for the module declared one name twice, which no compiler took.
- **A 32-bit driver's calls of other drivers are written as they are** (2026-12-28): the numbers behind such a call (`int 20h`) were read as instructions, and what
  came after them went wrong. `IRDALAN.SYS` of Windows 95 had six functions that could not be rebuilt for it, and has one. `build --microsoft` links `IRDALAN.SYS`,
  `SSFLWBOX.SCR` and `ICCVID.DLL` too.
- **A value read before a call keeps that value in the C** (2026-12-28): a field of a structure that a later call fills again, such as a window's size asked for
  twice, was read after the call where the program had read it before. Two lines of the window of Windows 95's `MPLAYER.EXE` were missing for it. The check of 32-bit
  programs now fills such structures with other values at each call, so C with that fault is not taken. `build --microsoft` links programs of many functions,
  where Microsoft's old linkers stopped with an internal error.
- **The machines of a Windows 95 test can be watched** (2026-12-28): with `CB_MACHINE_WINDOW=1` each shows its screen in a window. The install test waits longer
  for a page of Setup, for a computer without Windows' hypervisor, and keeps the machine's memory at a fault box in the wizard as well.
- **64-bit Windows programs are checked on Linux** (2026-12-26), and on Windows without Visual Studio: clang and its linker, which every Linux has as a
  package, compile the rebuilt functions where Visual C++ did ([linux.md](docs/guides/linux.md#check-windows-programs)). 16-bit and 32-bit programs get
  the same verdicts there as on Windows.
- **An old computer with two processors uses both** (2026-12-28): with 512 MB of memory the decompiler counted so much for each process that it ran one at a
  time. It counts what they take on such a computer, and a computer with up to four processors gives it all of them.
- **CodeBreaker's 32-bit version is much faster on Windows XP** (2026-12-28): it keeps the memory it frees and uses it again, where Windows XP took it back at
  once and gave it out again. For `COMCTL32.DLL` of Windows 95 its own process took 47 seconds of processor time and takes 20, on a virtual machine of a busy
  computer, with the same C.
- **Decompiling writes far less often to the disk** (2026-12-28): a program's functions are saved together, not one by one, and the database keeps
  its undo copies in memory. `COMCTL32.DLL` of Windows 95 took 35,300 writes and takes 14,500, with the same C.
- **The heaviest files of Windows 95 decompile in under 256 MB** (2026-12-28), every process counted, on a computer with little memory: `MSJT3032.DLL` took
  371 MB and takes 235, `MFC40.DLL` 309, `IR41_32.AX` 283 and `MSHTML.DLL` 277. A function's text waits deflated until the program is put together, the engine ends
  before that, a variable and a function's type are held once and not at each of their uses, and looking one fact up no longer reads its whole table. The C is the same.
  `MCIVISCA.DRV`, a 16-bit driver of 93 KB, took 217 MB and takes 112: a program's data is no longer read as code to find who calls a function.
- **CodeBreaker takes far less of the computer** (2026-12-27): decompiling a file again that has not changed takes half a second and about 30 MB, for the
  finished source is saved until the file, CodeBreaker, its data or a setting changes; a first run of a Windows program holds up to 47% less memory. How much runs at once
  now goes by the computer's memory too, so that an old one with little is not overloaded, and it no longer waits for more free memory than it has.
  A driver with code that seemed to run past its end took 371 MB and takes 66 now, and builds of CodeBreaker by different compilers no longer make the
  table of Windows functions again after each other.
- **CodeBreaker works on a computer with little memory** (2026-12-27): the biggest programs of Windows 95 are decompiled in far less. From nothing,
  and with every program it starts counted, `USER.EXE` takes 236 MB, `KERNEL32.DLL` 242 and `SHELL32.DLL` 209. Under 1 GB of memory (or with
  `CB_LITTLE_MEMORY=1`) it works on one function's tree at a time and runs one C++ compiler at a time; what it writes is the same.
- **A table taken for code no longer costs 370 MB** (2026-12-27): the decompiler looks ahead at where a long function leads before it keeps any of it, and
  gives up at once what it could only have given up at the end.
- **A jump out of a 16-bit program is a call that does not come back** (2026-12-28): a boot loader's last jump, to the sector it read, was followed
  through empty memory and round into the program again. `RPLBOOT.SYS` of Windows 95, 1.5 KB, took 350 MB and 13 seconds, and its C had a loop that is not
  there; it takes 40 MB and one second. Found by decompiling all of Windows 95 on Windows XP with 256 MB.
- **The decompiler no longer goes round without end on an array of the stack walked from its end** (2026-12-28): it moved the array's start down again and
  again, for up to 4 MB, and often gave the function up. `DOSMGR.VXD` of Windows 95 took 1.1 GB and takes 29 MB; `TSD32.DLL` took 42 seconds and takes 2, and has
  a function its C lacked. Found by decompiling all of Windows 95 on Windows XP.
- **A 16-bit function whose stack pointer is one byte lower no longer takes all memory** (2026-12-28): `VBRUN300.DLL` of Windows 95 took 154 GB of the
  page file and 324 seconds, and takes 209 MB and 48. A function that asks for more than the engine's memory limit in one piece fails by itself now.
- **Whole folders are decompiled in one go** (2026-12-28): `codebreaker decompile FOLDER --out FOLDER`, or several programs one after the other. CodeBreaker
  gets ready once, not once a program, which was most of a small program's time; it works on as many at once as there are processors and memory for, does a file
  that is there twice once, and goes on when one program fails. Each program's C is what decompiling it alone gives: programs seen for the first time in one
  go lend each other no function names. Several copies of CodeBreaker that start together on a new knowledge base wait for each other; one could be refused.
- **The first check of a program's C++ takes about half the processor time on Windows** (2026-12-28): Visual Studio's setup script, some 80 programs, ran for
  each compile and runs once now.
- **Less is worked out twice** (2026-12-28): what a 16-bit function takes in registers, and which functions of a 32-bit program are a runtime library's, are
  found once. `KRNL386.EXE` takes a seventh less processor time.
- **The names of Windows are known on every computer** (2026-12-27): the C of a 16-bit Windows program said `GLOBALALLOC` where Open Watcom was not installed,
  and `GlobalAlloc` where it was, for the names, constants and structures were read from its headers. CodeBreaker carries what it reads of them now.
- **A check of C++ that could not finish is not taken for a clean one** (2026-12-27): when the C++ compiler ran out of memory, or could not start, its silence
  was saved as "no errors". It is run again, and if that fails too the program says that it is unchecked. Verdicts saved before are made again.
- **Two faults of 16-bit decompiling found by installing Windows 95 from rebuilt files** (2026-12-27): a Windows function that takes its arguments off the stack and puts
  others on it is called with all of its own (Object Packager crashed when it closed), and two arguments pushed as one number are passed as they are, not what
  they point to (the first start failed, and folders kept their short names).
- **Checking a 16-bit Windows program takes less than half the processor time** (2026-12-27), with the same verdicts: the emulated computer each function
  runs in, and the code translated for it, are kept from one run to the next, where each of tens of thousands of runs made its own.
- **XNA games port on Linux** (2026-12-27): the errors of the C# compiler are read there, and mended, as on Windows, and the program built is found.
- **16-bit programs name the Windows functions they call** (2026-12-26) on every computer: `GlobalAlloc`, where it was `KERNEL_15` unless Windows 95's own
  files were there. How many bytes of arguments each takes is known everywhere too.
- **`port` is back, on Windows and Linux** (2026-12-27): it makes the C of a DOS program of the 1980s build and run today, and `port-check` compares the
  result with the original ([port.md](docs/guides/port.md)). Its parts were all here since Python was retired, but no command ran them. In the window it is a tool,
  *Old DOS source to today's C*: drop the folder and press Run. It reads names as DOS
  disks have them (`MAIN.C`), and works on several files at once.
- **Java takes far less memory** (2026-12-27): each Java that CodeBreaker started claimed a 64th of the computer's memory at once (2 GB of 128), and many
  together could use it all up.
- **The Linux download starts on Fedora 45 and Arch** (2026-12-27), which have OpenSSL 4: it uses the version the computer has, 3 or 4.
- **An OpenWatcom installed for Linux works** (2026-12-27): CodeBreaker looked for its Windows programs and said it was not set up.
- **A JDK chosen in Settings is used by every translation** (2026-12-26): some looked only at `JAVA_HOME` and the `PATH`.
- **CodeBreaker has a Linux download** (2026-12-26), `CodeBreaker-X.Y.Z-linux-x64.zip`, from the next release on: unpack it and run `./install.sh`, which puts
  CodeBreaker in the applications menu and needs no password. It runs on Ubuntu 22.04, Debian 12, Fedora 36 and newer, and updates itself as on Windows
  ([linux.md](docs/guides/linux.md#install-it)). GitHub makes it of every change that passes the tests.
- **The CodeBreaker window runs on Linux** (2026-12-26), the same one as on Windows: every page, light and dark, its own title bar, files dropped in and
  the finished folder dragged out, notifications, the desktop's accent colour. It needs X11 (or XWayland), Cairo and Pango, which desktops have; the
  commands work without them ([linux.md](docs/guides/linux.md#the-window)). Windows and Linux share one code for the pages, the clicks and the drawing.
- **Nine faults in rebuilt Windows files** (2026-12-27), found by using Windows 95 with all of its rebuilt files:
  - a record that says its own size holds everything that lies in it: Whiteboard crashed in USER's `GetMenuString`;
  - a call through a pointer gets its arguments when other calls lie between pushing them and the call: SETUPX crashed in the Network settings;
  - a pointer compared with the address of a local in a library compares the offsets, as the original does: a network card's Resources page stayed empty;
  - a far address that is pushed is in the segment pushed before it: VER, SHELL and two more stopped Windows at its first start;
  - Microsoft's 64-bit arithmetic (`_allmul`, `_aulldiv` and the others) stays the assembly it was written in: as C it gave back half of the result, in 62 of
    Windows 95's 32-bit files. So does any function whose caller uses the upper half (EDX): KERNEL32's own product and difference put file times off, and
    Windows said its files had been replaced with older ones;
  - a function that goes by the processor's flags as a call left them stays assembly, with the functions that set them: C has no words for it, and Windows 95
    stopped at its start;
  - a record in a function's frame with an odd size keeps the places of what follows it: `VerQueryValue` read two bytes off, and Setup reported an error.
  - a 16-bit function that loads registers for a call through a pointer in its module's data stays assembly, for C passes nothing in registers: Windows 95
    hung after its very first start, restarting, for MOUSE.DRV called the mouse's driver with whatever AX, CX and DX held;
  - the C of a 16-bit function that calls a function it was told to finds its stack again where that one removes another number of bytes than it was given:
    `rundll32 user.exe,exitwindowsexec` crashed in SHELL.DLL.
- **A check without its helper says so** (2026-12-27): where `pcodecheck` is not beside the program, functions are judged without inputs found path by path,
  which is weaker, and a warning tells it once.
- **`regress install --replace LIST`** (2026-12-26) puts more rebuilt files on the Windows 95 CD it makes: each line is `original=ours`, and every file on the CD
  with the original's bytes becomes ours, whatever its name or cabinet.
- **More of a 32-bit Windows program comes back as C** (2026-12-26): the check of each function gave up on many that were right. In six Windows 95 files,
  670 functions were kept as assembly and about 380 are now.
  - The pretend objects a function is tried on have methods that lead somewhere, and something before them, as a class's second interface has; the arguments of
    each such call are compared.
  - Registers a function saves at its start are no longer taken for arguments of the first import it calls, which left the stack wrong in both runs.
  - A run cut off at the step limit counts against a function only where it reached code that no finished run did.
  - A C function called through a pointer is called as one. It was called as a Windows function, which left the stack wrong, and the check did not see it.
  - A function is not blamed for one it calls: where both came out different, it is tried again with the original of the other.
  - A function is tried with eight arguments, not four; one it is given as an argument can be called; and Windows gives it memory when it asks for some.
  - The address of a function of the module, stored or handed to Windows, counts as the same one in both programs.
  - The cases of a `switch` that Visual C++ 2 wrote as `shl eax, 2 / jmp [eax + table]` are no longer taken for functions (WSOCK32 had 43).
  - Calling a function that was given as an argument is no longer taken for calling a method of a class.
  - The calls a run answers for Windows have answers of their own (the first fails, the second works) and give values back through pointers, so the code
    after them is tried too.
  - The check is stricter where it passed wrong C: a function no longer passes on a value it happened to find in a register (KERNEL32 had one), and code
    that only ran in tries that ended in a fault does not count as tried.
  - A variable that lies in front of a file's imports is carried with the rebuilt file, which had the original's address as a plain number (MAIN.CPL,
    DESK.CPL).
  - No rebuilt file of those checked keeps an address of the original as a plain number: tables in front of a file's code that read as instructions are
    carried as data (OLEAUT32, HLINK), code that reads as a text stays code (JOY.CPL, CDPLAYER, D3DIM), and an address written `0x40d368U` is seen (PACKAGER).
  - A function whose C gives no value is no longer refused for what the original happens to leave in EAX, unless something may read it.
  - Code Microsoft moved behind all of a file's functions, because it seldom runs, belongs to the functions that go there. It was taken for part of the last
    function, and 240 functions of OLEAUT32 were refused for its sake (1368 of its functions were assembly, 1064 are).
  - A compare of a fixed number of bytes (`repe cmpsb`) no longer seems to take a flag from the caller, calls through a pointer in functions that nothing
    names no longer lose the stack position, and a yes-or-no result is given as the whole of EAX.
  - A small array on the stack read as one number is read, where the C gave its address (D3DIM, OLEAUT32, KERNEL32).
  - A method called with the object that has been in ECX since the function began is seen. Such a call was written without its object, and Windows 95's
    REGSVR32 crashed in the rebuilt OLEAUT32; 120 functions of 19 files had one (MFC40 54). They stay assembly.
  - An address taken away from a pointer (`(stream - _iob) / 32`) stays that address. It was turned into a number of elements, so the rebuilt CRTDLL still took
    the original's address away and Windows 95's Lights and Guide crashed (CRTDLL, MSVCRT20, SHELL32, RA32, DUNZIPNT, RAGUI32).
  - A place inside a function that no list has as a function of its own is written once. FM20's assembly had one twice and was refused as a whole: 531 of its
    functions were missing and none was checked; now none is missing.
  - KERNEL32: 714 of its 2,068 functions come back as C, where 464 did.
    - Each call of its way into the drivers has the arguments it had. How many there are differs from service to service, and two were written for all:
      SetupComm lost two of its three, and was taken for right. The judge now enters that way as an import and compares what each call hands over.
    - The function behind the check of its arguments is found where nothing else leads to it: 67 more functions.
    - A function whose `__try` is set up before its frame is one function: it was cut in two, 4,339 times in 189 files.
    - A global that holds a pointer is declared with what it points to: a byte stored through one was four.
  - A number that a function puts in ECX or EDX before it goes on into another one is seen, as one in EAX was: such a function stays assembly. DestroyIcon and
    DestroyCursor of the rebuilt USER32 called the 16-bit USER without saying which service they want, and Explorer crashed at the first desktop.
  - Microsoft's `__try` and `__except` in 32-bit code come back as `__try` and `__except`, where the filter is the constant 1 and the C can say it: 13
    functions of KERNEL32 and GDI32 so far, IsBadStringPtrA among them.
    - The C compiler inside CodeBreaker no longer loses the caller's EBX, ESI and EDI when an exception is caught, and an exception in a handler goes to the
      `__try` around it: it came back to the same handler until the program died.
    - The check loads the constants and tables of the rebuilt program, and calls a module's own functions where the C names them, not the library's of that name.
  - A function that does not give EBX, ESI or EDI back as they were stays assembly, and so do those that call it and rely on that: C keeps the three.
    The rebuilt KERNEL32 took every drive for one it did not know, and made long folder names wrong at Windows 95's first start.
  - A word or byte of a record that is compared with a negative number is read with its sign where nothing else says what it is. As an unsigned number it is
    never -1, and the C compiler left the test out: the rebuilt Windows Help could not open its own contents file.
  - More of KERNEL32 and GDI32 is C again, VirtualAlloc among it: calls into the drivers through a gate that is given the service's number, and registers of
    which only the lower half is used.
  - C++ functions of the C runtime that a 32-bit program imports, `new` and `delete` among them, are declared as they take their arguments. The rebuilt
    MFC30.DLL left the stack wrong at each such call, and WordPad, Paint and the Font Viewer of Windows 95 crashed when they started.
  - The report of a build names the exported functions that do not end as the original's do; it only counted them. `CB_LOG` and `CB_LOG_TIME` work: no program
    read them.
  - The check runs exception handlers: it raises real access violations in a function with a `__try`, and compares what the original and the rebuild do then.
    Before, it gave memory wherever a function reads, and a handler was never seen to run. A function whose handler never runs in it stays assembly.
  - More of `__try` is written as C: a filter with code of its own (`__except (UnhandledExceptionFilter(_exception_info()))`, `_exception_code()`), a handler
    that uses a local its `__try` changes (it is `volatile`), and a `__try` that begins inside a condition.
  - Four faults that only showed when the rebuilt files were used in Windows 95 are gone. `KERNEL32` stopped Windows at its first start: a call through a
    pointer was given two of its three arguments, for a push before a branch was not counted. A clean-up piece of C++ exceptions that works in its caller's
    frame stays assembly, and so does what calls it (Paint, WordPad, the MFC libraries). A local declared without a sign is compared with it
    where the program does (`RICHED32`: text lost its font after Enter). A function that runs on into the next one takes what that one takes (Notepad's Find
    found nothing), and stays assembly where that one would (Paint did not say that a file is not there).
  - A rebuilt function that does not give back the registers the original kept is not taken as C.
  - The check of 32-bit functions also runs each with other values on the stack nothing has written: C that reads a variable nothing gave a value looked right on zeros.
  - More files build with Microsoft's own tools (`build --microsoft`): NTDLL, IMM32, DPLAY and others stopped at what MASM writes in another way.

- **CodeBreaker has a Swift compiler of its own** (2026-12-26): `codebreaker compile PROGRAM.swift` makes a Windows program, with neither Swift nor Visual
  Studio installed. It takes ordinary Swift: classes, structs, enums, protocols, generics, closures, errors, optionals, property wrappers and the everyday
  parts of Swift's library. What it does not take yet, such as `async` and macros, it names with its place
  ([compiler-tools.md](docs/design/compiler-tools.md#the-swift-compiler)).
- **The Swift that CodeBreaker writes is checked on every Windows PC** (2026-12-26): it was built and run only where Swift was installed.
- **CodeBreaker builds on Linux again** (2026-12-26): a file of the C compiler and the rest of it disagreed on the size of a number there.
- **Swift written by CodeBreaker keeps the brackets Swift needs** (2026-12-26): Swift groups `&`, `|`, `^` and shifts otherwise than C, so `(a + b) & c`
  written as `a + b & c` meant something else; and `!(!a)` was written `!!a`, which Swift refuses.
- **Building a 32-bit program takes about half the processor time** (2026-12-26): WordPad 108 seconds before and 56 now, Paint 176 and 94, with the same
  results. Its thousands of small sources and objects stay in memory, so a virus scanner no longer reads each of them (Windows Defender spent about 20 seconds
  more on WordPad). `CB_BUILD_FILES=1` writes them to the build folder, to look at.
- **Rebuilt 32-bit files that hung or passed wrong arguments** (2026-12-26), found by running 38 Windows 95 files built with Microsoft's own tools in Windows 95:
  - an address in the code that happens to read as a text (`h@q@`) is no longer written as data; DDHELP.EXE waited forever because of it;
  - arguments a function reads before it sets its frame up, as Visual C++ 2.0 does for the Pentium, are counted;
  - `build --microsoft` keeps a function that runs on into the next one in one piece with it, and gives exports such as `_Name@4` their own names.

## 4.0.1 — 2026-12-26

- **The Windows XP version finds files asked for by their long path** (2026-12-26): XP's C runtime refuses a path that starts with `\\?\`, so there the updater
  saw none of its files, and long paths were "not found". Checked on a real Windows XP.
- A piece of work that uses its whole stack up is reported, and no longer now and then ends the program: 64 KB are kept back on the thread for handling it
  (Windows leaves 4 to 8 KB by itself).
- Checking on several threads no longer ends the program now and then: Unicorn registers no exception handler of its own for a machine, so none can be called after the machine is closed.
- **CodeBreaker has a kernel** (2026-12-25): `Core.dll` opens programs, keeps their analyses, decompiles, compiles, links, assembles and runs a processor's
  code, by one numbered list of functions. `CodeBreaker.dll` is the one door into it for the window, the commands and the SDK, and `Platform.dll` holds what
  belongs to the system. .NET is `DotNet.dll`, loaded when first asked for ([the design](docs/design/kernel.md)).
- **Only `Judge.exe` records that a function behaves like the original** (2026-12-25): it decompiles and compiles nothing itself. `Worker.exe` decompiles a
  module's functions in a process of its own.
- **Only what changed is judged again** (2026-12-25): after a small change to a 32-bit program, a function keeps its verdict while its code, its build and the
  data its runs read are the same. One changed function in MPR.DLL: 71 of 230 judged again, in 17 seconds rather than 36.
- **It starts in a third of the time and with a fifth of the memory** (2026-12-25): languages and consoles are looked for when needed.
- **`Discovery.exe` reports on an unknown computer** (2026-12-25): what it has, and which functions CodeBreaker needs that its Windows lacks. It changes nothing.
- **The C compilers and the linker run on Linux** (2026-12-25), as does the assembler, and the period toolchains are found under `toolchains/` on any system.
- **More of Windows 95's 32-bit programs run rebuilt** (2026-12-25): Paint, Imaging, Object Packager, the Java
  viewer, RealAudio Player and Internet Explorer among them. What C cannot hand on stays assembly, and a library that outgrows its place in memory gets another.
- **The version built with GCC, the one for Windows XP too, notices a file changed twice within a second** (2026-12-25): it kept using the first, and so a
  check could miss a broken function. A crash that would have put itself right is no longer reported as one; and the 64-bit version no longer hangs as a
  thread ends.
- **On Linux a crash costs one function, not the run** (2026-12-25), as on Windows: what crashed is given up and the rest goes on. A crash that does end the
  program says where it was, and a PicoFlasher on a USB port can be used.
- **Java and CMake are found on Linux** (2026-12-25): they were looked for under the names they have on Windows.
- **The Windows XP version runs programs that use logarithms, powers, sines and angles** (2026-12-26): CodeBreaker's own x86 processor did not know
  the x87 instructions for them, and gave up there.
- **Two 64-bit programs run side by side no longer crash CodeBreaker** (2026-12-26): the second one's machine could be put where a stray value was.
- **Reading a C++ program back takes a third less memory** (2026-12-26): what the compiler says of it is held once, without what is never
  looked at. The 32-bit version ran out of memory on a small program that uses the C++ library.
- **A folder deleted a moment before can be made again on Windows** (2026-12-25): "Access is denied" came up while a virus scanner still had it open.

## 4.0.0 — 2026-12-24

- **CodeBreaker tells you about new versions and can update itself** (2026-12-24): once a day the window asks GitHub for the newest release. When there is one, a
  box says what is new in it, with Update now, Later and Skip this version. `codebreaker update` does the same on the command line. The download is checked
  against the SHA-256 GitHub states, your settings, work and converted projects stay, and an update that fails is taken back. A switch in Settings turns
  the daily question off. The first 4.0.0 download, replaced the same day, does not have it.
- **No console opens with the window** (2026-12-24): `CodeBreaker.exe` at the top of each download opens the window and nothing else, and the compilers and tools
  the window runs open none either. `bin\codebreaker.exe` is the program for a command prompt; opened from Explorer it shows no console from Windows 11 24H2 on.
  On a USB stick the commands are `CodeBreaker.com`'s. The first 4.0.0 download, replaced the same day, flashed a console at each start.
- **Converted Xbox 360 games build again** (2026-12-24): with the first 4.0.0 download, replaced the same day, `recompile-project --build` and `--check` stopped at CMake's configure step, because the
  runtime's CMake files still looked for SIMDe and nlohmann JSON in the folders of before 4.0.0. The conversion itself was not affected. The shared build of
  the runtime is also kept apart by the runtime's folder, so one left by an older version is not picked up. Pacific Rim converted, built and presented
  2,400 frames in 60 seconds with it.
- **An Xbox 360 program whose sections lie in the file as in memory starts** (2026-12-24): its size was written without the last page's padding, and the
  runtime stopped with "does not match the recompiled".
- **`recompile-project --check` exits 1 when the title stopped or presented no frame** (2026-12-24); it exited 0 whatever the run did.
  `xenon-recompile --help` prints its help, and `xbox --help` names `image`, `sdk-import` and `nand` in its first line.
- **The documentation was audited against the code and condensed** (2026-12-24): 51 written pages and 129,000 words became 36 pages and about 80,000, one page
  a subject. The design, the engines and the architecture are one page; XEX, STFS, NAND and the cryptography are [one](docs/xbox360/formats.md); so are the
  [disassembler](docs/design/disassembler.md)'s two. The notices of the OpenWatcom compilers and linker name the folders their source is in now.
- **More of Windows 95's 16-bit code is C that matches** (2026-12-23): 1,667 of the 2,221 functions of 25 modules, was 1,435 with SHELL.DLL and TOOLHELP.DLL
  uncheckable (now 92 of 113 and 58 of 86). A module's data is checked with its pointers aimed at the rebuilt functions, `VERR` and `VERW` say which selector
  they test, a word of a long is used as a word, and `CallProc32W` removes the parameters it is told to. A data file that does not compile says so.
- **The solver is CodeBreaker's own; Z3 is gone** (2026-12-23): `emulate/bit_solver` finds the inputs that take each path of a function, or proves there are
  none. Asked 39,500 questions from real modules beside Z3 it never contradicted it, settled 187 that Z3 gave up on (Z3 settled 23 that it did not) and took less
  than half the time. The 32-bit program has it too, so a check on Windows XP explores paths as on Windows 11. It turns a zero test with 2 rather than 1 where
  it can: `x != 0` rebuilt as `x == 1` is caught. `libz3.dll` (17 MB) is no longer part of a download. Stored verdicts are judged again.
- **The window, the commands, the MCP server and the SDK open files through the kernel** (2026-12-23): put a format driver of your own
  (`Formats.<Name>.dll`, `CbDriver.h`) beside the program and `info`, the window and `cb_binary_open` read its files too. The window opens ZIP
  archives as it does discs and disk images. `CbCore_OpenImageBytes`, `CbCore_QueryDriverName` and `CB_OBJECT_UNIQUE_NAME` are new;
  the installed SDK's `bin` holds the kernel and the drivers.
- **32-bit code that loads a segment register is checked on the right stack** (2026-12-23): after `push ds / pop es` or LES, Unicorn wrote every push at the
  low 16 bits of the stack pointer. Stored verdicts of 32-bit programs and drivers are judged again.
- **Checking works in the 32-bit program, so on Windows XP too** (2026-12-23): where the Unicorn library cannot be loaded, 16-, 32- and 64-bit x86 programs and DOS
  programs run on an x86 processor of CodeBreaker's own (`subsystems/Emulator/src/cpu/own_x86.cpp`). It was compared with Unicorn on 144,000 random
  instructions.
- **Two processor descriptions loaded at the same moment no longer damage each other** (2026-12-23): a crash when several threads opened emulators at once.
- **Downloads work on Windows XP, and on every Windows before 10** (2026-12-23): CodeBreaker has a TLS 1.2 of its own (elliptic-curve key exchange,
  AES-GCM, certificates checked against Mozilla's list of authorities), used where Windows' own is too old for today's servers.
- **The window and all of the cryptography on every Windows from XP on** (2026-12-23): where Windows has no Direct2D the window is drawn with
  GDI+, every page of it, and where Windows has no AES, DES, 3DES or RSA of its own CodeBreaker does them itself.
- **Converting into a folder with a space in its path works** (2026-12-23), as does a file with one in its name. On a write-protected USB stick the
  results go into `CodeBreaker` in the user's own folder.
- **CodeBreaker is rebuilt as layers**: a platform layer, a kernel, drivers, subsystems, an SDK and shells ([the design](docs/design/architecture.md)). The code
  moved; what the commands do did not change. The rebuild was made in a repository of its own, CodeBreakerV2, whose history is joined with this one's.
  `src/<folder>` in the entries below is now a component (`docs/history.md`). The end-to-end tests are in `tools/tests`
  and the build is in `cmake`. A copy of the source without its tests, such as a release's, configures.
- **One program** (2026-12-22): `CodeBreaker.exe` has every command, the window and the servers, and the commands over the kernel, which
  were a second program: `open`, `list`, `processors`, `drivers`, `namespace`, `version`, `extract FILE --file PATH OUT` and
  `inspect FILE --instructions`. They go through five format drivers: Windows, Xbox, consoles, media and archives.
- **The disassembler is faster than Zydis at turning x86 code into text** (2026-12-21): 1.6 to 1.8 times as fast on code it has not
  seen, 2.1 to 2.5 times on code it has ([speed](docs/development/speed.md)). Every processor's descriptions are read the new way.
- **The x86 disassembler reads what Zydis reads** (2026-12-22): wrong registers, memory sizes, vector lengths and instruction lengths fixed,
  and XOP, FMA4, TBM, LWP, AMX, AVX-VNNI-INT8/16, Key Locker and others added.
- **x86's newest instructions: APX, AVX10.2 and the newest AMX** (2026-12-22), read and, for APX, decompiled. Invalid x86 encodings that used
  to be read as instructions are refused, `LOCK` where it cannot be among them.
- **Decompiling takes 26 to 30% less CPU time, and scales with threads** (2026-12-22): 1.8 to 2.4 times as fast with six.
- **Starting takes half the time** (2026-12-22): a processor's description is decoded as it is needed, not whole for each thread. One 64-bit
  function decompiles in 0.12 s, not 0.26; 40 of them on six threads in 0.44 s, not 1.04, in less memory.
- **Decompiling takes another 8 to 12% less processor time, and about 20% less in a released build** (2026-12-22): the release's decompiler is
  optimized by a profile of itself at work.
- **The gate, packaging, Linux build and SDK scripts work in the new repository** (`tools/Scripts`).
- **The SDK reads x86 again and installs its processor descriptions**: since the move, `cbsdk.dll` could not decompile, analyse or
  judge an x86 program.
- **Windows 95 installs to the desktop with SUWIN, Setup's main program, built from C** (2026-12-21, one run): 468 of its 473 functions.

## 3.1.0 — 2026-12-10

### Added

- **`capture`: decompile a program that decrypts itself.** `capture <program>` (or `capture --pid N`) runs a protected or
  self-unpacking Windows program inside a job it can't outlive, waits for its code to decrypt and settle, reads the module back
  out of memory and writes a PE that `decompile` reads like any other. Protections that need the original disc or a kernel driver
  (StarForce, SecuROM, SafeDisc) stop the program before its code is in memory; `capture` says so.
- **C++ one class per file.** `decompile <module> --out FILE --by-class` writes each recovered class to its own files, and
  `classes` lists a 32-bit Windows program's C++ classes.
- **`x360-nand`**, CodeBreaker's own Xbox 360 NAND tool: reads every image kind, its spare areas, ECC, bad blocks and file
  system, and converts a small-block image's spare layout. Also under `xbox nand`.
- **`xbox sdk-import`** reads an Xbox 360 SDK you own, in place, into JSON (exports, constants, structures) for the runtime's
  tables. Nothing from the SDK ships.
- **Windows 1.01 rebuilt.** Its boot modules and applications (WRITE, CARDFILE, CALENDAR, NOTEPAD, CLOCK and more) rebuild from
  C or from their instructions and boot or run as the originals. Their functions are named from the evidence, their variables,
  imports and stack structures are typed by the Windows 1.01 SDK, and the SDK's C libraries are identified.
- **MASM as well as NASM.** The PE, NE, LE and x64 source writers take `--dialect nasm|masm`.
- **`build --diverge NAMES`** writes how a 16-bit function's C differs from the original.
- **`identify` knows Visual C++ 2005 (8.0)**: 1,427 new signatures from its run-time libraries.
- **.NET programs packed with Costura.Fody** convert to C# that builds, from the program alone.
- **`dos-run` runs .COM programs.**
- **Linux:** CodeBreaker builds and runs natively, opens ZIP files and disc images too, and every unit test that can run there passes on Ubuntu 24.04.

### Changed

- **XenonRecomp is retired (2026-12-06).** The p-code translator is the only Xbox 360 recompiler. Its output matches XenonRecomp's
  function for function on the Dashboard's modules, but no game or the Dashboard has been run from it yet. Games that ran
  (2026-11-18) used XenonRecomp. `xenon-recompile` still reads XenonRecomp's TOML files, and `recompile-project --translator` is
  gone. On one thread it was 4 to 8 times slower than XenonRecomp; it now writes functions side by side, one worker per thread.
- **Xbox 360: the full runtime ships in CodeBreaker** (`src/xbox360/runtime`): the kernel and XAM, Xenos on Direct3D 12, XMA
  audio, input, storage, the system UI and the LIVE client (off unless a server is named; no server ships). Converted games
  build against it with no setting; `xbox360_runtime` still names another. Its build needs no Python. NOTICE lists what it
  carries.
- **A recompiled Xbox 360 game is one real exe, and reads no XEX** (runtime contract version 3). `recompile-project` writes
  each module's image into the project's source (its `module_info.cpp`: the fields, imports and exports as C++, the decoded
  image and the header copy the game reads compiled in from `image.bin` and `header.bin`), so the exe carries the game and
  `assets/` holds no XEX. `codebreaker x360-image <xex> <out.x3m>` writes a system module's data (xam.xex, huduiskin.xex) for
  the runtime. Games converted before must be converted again.
- **Xbox 360: the runtime contract has a version.** A runtime's `x360.cmake` may state `set(X360_CONTRACT <n>)`; one that states
  none is version 1, as every runtime so far is. A converted game's `CMakeLists.txt`, and `recompile-project --build` and
  `--check` before they start, stop with a clear message on a runtime for another version. The contract and the plan to ship a
  full runtime are in [docs/xbox360/runtime.md](docs/xbox360/runtime.md).
- **Xbox 360: a contract test with no game.** The tests write a small Xbox 360 title of their own, byte by byte (a
  PowerPC program in an XEX: `formats/xex_test_image.hpp`), and the slow test
  `recompile.x360.a_made_up_title_builds_and_runs_against_the_runtime` converts it, builds it against the runtime and runs it:
  it calls its kernel import and returns 42. Ports themselves read no XEX; the made-up one is only the recompiler's input.
- **Better 32-bit C++.** Functions are written by the names the namer recovers, a virtual method by its class, a method reached
  only through a vtable keeps its `this`, a float result is returned in ST0 and read there, and a class split into files compiles
  further (fields reached through a base class are qualified by the class that owns them).
- **Better 16-bit C.** Imports are called by name, switch tables inside a function are read as data, a register a function only
  preserves is no argument, and a word cast to a far pointer takes DS as the original did.
- **One emulator core.** ARM, Allegrex, the Emotion Engine, the 68000, the PlayStation's R3000A, the N64's R4300i, SuperH,
  AArch64, PowerPC and the RSP all run on the one p-code emulator; their older interpreters are gone.
- **Safer reading of untrusted files.** A path read from a file can't land outside its folder, a size read from a file is
  checked before memory is reserved for it, and the MCP server and `serve` limit what a client can send.
- **Commands exit with named codes**, `--help` works the same way everywhere, and silent fallbacks now say what they did.
- **The documentation was rewritten and audited against the code**, and every third-party part has its licence text and notice.
- **Tests count what they skip**, with the reason, and every command has gate cases.
- **About 33,000 lines of dead or duplicated code removed** with no change to what CodeBreaker writes; the libraries no longer
  form cycles.

### Removed

- **The C# to C++03 route** (`dotnet/cs2cpp`): no command ran it. C# reaches C++ through the C++17 back end.
- **XenonRecomp, XenonAnalyse and binutils' PowerPC decoder** (see above). The MIT notice for the files that came from
  XenonRecomp stays.

## 3.0.0 — 2026-11-28 (refreshed 2026-11-29 and 2026-11-30)

A major release: existing commands write different output (the 16-bit C in the period's own spellings, a 32-bit
program's C++ classes as their own files, C# from one new writer, C and C++17 translations as one file pair per Java
class, console programs from one writer), and several older engines are gone.

### Since the 2026-11-29 build (2026-11-30)

This is the same 3.0.0 release, refreshed again. It replaces the earlier downloads, which were withdrawn because they held a
private signing key. Some claims in the notes below were wrong or too broad, and are corrected.

#### Security

- **The Xbox 360 devkit private signing key is out of CodeBreaker and its programs.** Reading XEX files never needed it. To sign
  devkit files, put your own key in `keys\devkit_private.key`, beside the download's `bin` folder; it is checked before use.
  Without one, changing a devkit file keeps its old signature (the command says it no longer matches), and `xex machine`
  does not turn a retail file into a devkit one. The keys that open encrypted XEX files stay.
- **Xbox 360 games built by an earlier version can hold that key too.** Convert and build them again before sharing them.

#### Changed

- **The Xbox 360 runtime is not in the download (3.0.0 only; it is in the source tree since 2026-12-04).** A title is still converted to C++; building the program needs the
  runtime, in the folder the setting `xbox360_runtime` names. Without it, `recompile-project --build` and `--check` say what
  is missing.
- **`recompile` uses the p-code translator (3.0.0; XenonRecomp has since been retired).** It finds exactly the functions XenonRecomp finds. `--all -o` names a folder,
  because the program is several files; `--runtime FOLDER` writes the headers; `--check` needs clang-cl.
- The index of Microsoft's Xbox 360 SDK help is not included.

#### Removed

- `recompile-project --runtime rexglue`, with the rexglue SDK's kernel core and CodeBreaker's older PowerPC translator (1,168
  files, 17.4 MB). No title ran on them.

#### Fixed

- **A Java program written as C could crash when Windows GCC built it**, at its first caught exception. The crash came and went
  from run to run. In the test program 72 of 720 runs crashed before the fix, across clang and two GCC versions at four
  optimisation levels (all 72 with GCC at `-O1`, the level CodeBreaker uses), and none after it.
- **CodeBreaker builds with clang-cl and MinGW GCC again**, as well as MSVC.
- **The ARM and SH-4 emulators give the same floating-point results with each compiler** (fused multiply-add, which NaN an
  operation returns, and the sign of zero in max and min).

#### Known problems

- **CodeBreaker's own unit tests crashed once on GitHub** (an access violation) and once on the development machine. Neither
  has happened again, and the cause is not known. No crash of the released program is known, but the same cause has not been
  ruled out there.
- **The Java-to-C writer finds clang only in Visual Studio Community's usual folder** and otherwise uses gcc. Some other
  back ends look for Visual Studio in fixed folders too.
- **Java programs compiled for Java 9 or later:** methods that join text with `+` may not be recovered. They are marked
  `Couldn't be decompiled`, but `java fernflower` still exits with 0. `convert` does not take `.class` or `.jar` files.

### Since the first 3.0.0 build (2026-11-29)

The release was refreshed on 2026-11-29. The repository's history was rewritten to remove a product key and AI
attribution lines from old commits, so every commit id changed: old clones should re-clone.

#### Added

- **64-bit Windows programs judge better** (measured on Sea of Thieves' launcher, 6,009 functions): verified functions 981 to
  1,119, functions that do not compile 85 to 67. 3,168 are verified weakly and 1,217 are not verified. A program written in C++ (run-time type information, the MSVCP/C++ runtime
  imports, decorated names) is rebuilt and judged as C++: compiled `/TP`, with C++ conversion errors repaired. The demangler reads 64-bit (`__ptr64`) names, and runtime-library
  `operator new`/`delete` get their exact prototypes from them. 64-bit unsigned constants are written `8ULL`, so unsigned
  comparisons stay unsigned. A packed program is recognised by its entropy and said so, not decompiled as noise.
- **Test aids:** `CB_WIN64_TRACE` shows where each side of a win64 judgement faults; the native C++ test prints the
  compiler's first errors, and `CB_NATIVE_CPP_KEEP=<dir>` keeps the C++ it wrote.

- **A back end for each of these languages, written from L2** (docs/EMIT_ALL_LANGUAGES.md). Each writes part of its language
  and refuses what it cannot write: C, C++03, C++17, C#, Java, Go, Rust, Object Pascal (Delphi mode), VB.NET, VB6, Objective-C,
  Swift, D, Fortran, Ada, Zig, F#, Kotlin and Scala. Go, Rust, Pascal, D, Swift, Objective-C, Fortran, Ada and Zig take
  Java, C# and C; Kotlin and Scala take Java and C#; F# takes C# and C; C# also takes C (with pointers, as unsafe code);
  Java takes C and C#; C++17 takes Python as well. What each writes is checked by
  compiling and running the output with the real compiler and comparing what it prints; the scoreboard below says how much of
  the suite each one passes. `convert --to` offers 18 pairs of languages. VB6 is the exception: it is written and held by golden text, but no VB6 compiler
  is available to prove it, and the suite skips it until `VB6.EXE` is found.
- **Refusals say why.** A back end declines a construct it cannot write faithfully (a lambda in Go, generics in Rust,
  a `goto` that does not nest in Java ...) and prints the reason instead of writing wrong code.
- **`codebreaker translate conform`: the conformance suite.** A corpus of 73 small programs (30 Java, 20 C#, 13 C, 10
  Python), many of them one feature each (lambdas, method references, records, generics, anonymous classes, default
  interface methods, enums, structs), each frozen with the output the original prints. The suite writes every program
  through every back end that takes its language, builds it with that language's toolchain, runs it and reports `agrees`,
  `refused`, `wrong`, `no-compile` or `skipped`. Results are cached; `--backend`, `--construct`, `--details`, `--report`,
  `--list` and `--freeze` narrow or record a run. Scoreboard of a full run
  of the 2026-11-29 build (agrees / refused / wrong, then those that do not compile): C 33/17/0, C++03 8/0/6 and 16,
  C++17 56/3/0 and 1, C# 48/2/0, Java 15/18/0, Go 26/37/0, Rust 30/33/0, Pascal 8/55/0, VB.NET 12/49/0 and 2, F# 10/23/0,
  Kotlin 24/26/0, Scala 26/24/0, Objective-C 17/46/0, Swift 22/41/0, D 28/35/0, Fortran 13/50/0, Ada 15/48/0, Zig 17/46/0.
  VB6's 33 programs are skipped: there is no compiler for them here. The back ends have not been measured again since.
- **Toolchains under `toolchains/`**, found by the suite from any folder above the working directory (or `CB_TOOLCHAINS`):
  Free Pascal 3.2.2, Swift for Windows 6.4.3, LDC (D), Zig, Kotlin 2.4.21, Scala 3.10.1, and MSYS2 with gfortran, GNAT
  and clang with GNUstep's libobjc2. A test that needs a tool reports `skipped` where it is missing.
- **CodeBreaker detects the language a program was written in.** Of the native languages, only C++ comes back in its own
  language besides C. The others are named, but still come back as C for now. `formats/language` detects what a program was written in
  from the marks its compiler and runtime leave: MSVC, clang-cl and MinGW/GCC C and C++, Watcom, Borland, Delphi and Free
  Pascal, VB5/6, Go, Rust, Swift, Objective-C, D, Fortran, Ada, Nim, Zig, .NET (C#, F#, VB.NET, C++/CLI), the JVM
  (Kotlin, Scala, Groovy, Clojure), Xbox and Xbox 360, bundled Python. `describe`, `triage` and convert print the language
  and the evidence.
- **A C++ program can come back as C++ with its classes.** Classes, bases and virtual tables come from Visual C++'s
  run-time type information (x64 and x86); `try` and `catch` come from the exception tables (`__CxxFrameHandler3` and 4,
  /Od and /O2); `std::string` and `std::vector` are identified by signature and written as the library's own calls; the
  processor's vector instructions are written as C++ intrinsics (`cb_bytes<N>`). Functions are typed C++
  where the writer can, otherwise the decompiler's C in a companion unit. Some are missing: two functions of Sea of Thieves'
  launcher (`sub_0F2A70` and `sub_184480`) are used but not defined, and four more names have not been checked. A name
  that cannot be resolved falls back to `cb_raw_missing`, which stops the program if it is called; the launcher's output has
  618 such fallbacks, 352 of them Windows imports. A program is C++ by one decision shared by convert and the lane, and the
  win64 lane compiles it as C++. In the launcher, 35 functions are kept as C and none as the decompiler's raw text;
  before this work 599 were kept as C, 335 of them raw. In `msvc2017_mixed`, 3 and none (77 before, 49 of them raw). The
  launcher's C++ has only been compiled, never linked or run. The zoo, catches and strings test programs, built without
  optimisation, compile as C++ and print what the originals print. Optimised C++ that uses `std::string` and
  `std::vector`, and classes without virtual functions, are not finished.
- **The C runtime is identified, not decompiled, on x86.** 3,489 signatures learned from Visual C++ 14.16's libvcruntime,
  libcmt, msvcrt and the Universal CRT (9,142 32-bit rows, was 5,653; the 64-bit set is 10,418). `identify --learn-function
  "WHAT;FILE;RVA;SIZE;NAME"` makes a signature from one function of a linked program, for library code whose library file
  is not at hand; the Universal CRT's `pow` is identified this way and checked against the C library on 925 inputs.
- **`codebreaker unpack` and UPX.** CodeBreaker's own UPX unpacker (NRV2B, NRV2D, NRV2E and LZMA, the Windows filters,
  32- and 64-bit .exe and .dll) gives back what `upx -d` gives, byte for byte; `convert` unpacks a UPX file first. A packed
  64-bit program that is not UPX is refused at once with the reason.
- **SDK 0.3**: `cb/judge.h`, `cb/l2.h`, `cb/translate.h` and `cb/emulate.h` (about 35 more functions), their C++ wrappers,
  samples 4-7 (Emulate, JudgeTwoBuilds, WalkL2, Translate: a Python file to C++17, proved by running both) and Python
  bindings (`samples/FromPython`, over ctypes, no compiled extension). SDK 0.2 adds `cb_cancel`, progress callbacks and
  `CB_ERROR_CANCELLED`.
- **`measure --why`** (and `check FILE --why`): under each cause of unverified functions, the commonest first differences
  with an example function.
- **More translations.** C to C#, Java, Go and Rust; C# to Java, C, Go and Rust; Python to Java and C.
- **The format generator streams arrays** (`Options::each`); orbis reads its ELF through generated code, within 100-104%
  of the hand-written reader in thread cycles.

#### Changed

- **convert for a 64-bit Windows program goes straight to its source** (Opening, Decompiling, Checking). The whole-file NASM
  source it used to build first (353 MB for a 60 MB game) is only written by `convert --asm`. A 32-bit program is written
  whole as assembly only while its code is at most 2 MB.
- **convert prints each progress line as it happens** when its output is a file or a pipe; the lines used to be held until
  the program exited.
- **`build_msvc` compiles up to 32 functions per `cl.exe`**, one batch per worker, instead of one process per function.
- **Control Flow Guard's indirect calls are read as calls of what RAX holds**, so about 1,999 launcher functions that
  seemed to call nothing now call what they call (part of the launcher's verified 981 to 1,119).
- **Compiler middle on L2**: LZEXPAND's real build comes out the same in 45 of 46 functions (was 43), lz32's 39 of 39.
- **Track 1, LZEXPAND (16-bit)**: far pointers held in locals or as two words are one pointer; data-segment tables are
  arrays and the module's structure is declared once; Windows calls use the SDK's argument order, handle types and
  constants by name.
- **Java 9 and later class files** are read with the right bytecode version, and the decompiler reads the JDK's own
  class headers.
- **The decompile cache keeps what a program fails on** and each function's text per description; a process waiting for a
  decompile slot names who holds it.
- **Windows batch files are kept with CRLF** in the repository (`.gitattributes`).

#### Fixed

- **The emulator's vector shifts** (PSLL/PSRL/PSRA by an XMM count) ignore the count's upper quadword; they cleared every
  lane when it was not zero.
- **An x64 tail jump through an import slot** is a tail call, not a one-entry switch.
- **An x86 `main` returns what the source says** (a stack-cookie check's value is no longer its exit code); a decorated
  name's prototype is given only to a free function outside the C++ library.
- **Java as C#**: `Integer.MIN_VALUE / -1` and `% -1` wrap as in Java, and a char takes `+= int`. C# `[Flags]` enums keep
  their attribute. C++17 from Python and C# fixed on the suite's findings (string comparisons, checked arithmetic, the
  order of static constructors).
- **The CIL front end no longer depends on include order** in a unity build.
- **The settings test** masks machine-specific rows; 21 stale entries came off the exe gate's known-failures list.

### Added

- **The CodeBreaker SDK** (docs/SDK_DESIGN.md): use CodeBreaker as a library. `include/cb` is a plain C interface of 35
  functions named `cb_<noun>_<verb>` (open any binary and read its format, processor, sections, imports, exports and
  functions; disassemble with every processor CodeBreaker knows; decompile one function or a whole module as C), with
  C++ wrappers in `cb.hpp` (RAII, `std::string_view`, `std::span`, exceptions), over one versioned `cbsdk.dll` that exports
  only those names. `cmake --install build --component sdk` installs the DLL, the headers, `find_package(CodeBreaker)` and the
  data root `cb_init` finds beside `bin/`.
- **SDK samples and reference**: `samples/` holds HelloBinary (C), HelloDecompile (C++) and DisasmAnyCpu (C), built
  against the installed SDK and run by the gate against recorded output. `docs/sdk/reference` (an index, a page per header and
  per function, with the samples and tests that call it) is generated from the headers' comments, and a test fails when a
  function has no comment, is called by no sample or test, or drops a name of the 0.1.0 list.
- **64-bit Windows programs (x64 PE32+) convert.** Their assembly is NASM source that builds back byte for byte; the
  decompiler reads them (functions from `.pdata`, the Windows x64 convention) and writes C that builds with Visual C++ x64 and
  is judged against the original, function by function, in a new `win64` lane. Their Microsoft runtime is set aside (9,990
  signatures learned from Visual C++ 14.16-14.51 and the Universal CRT), Windows calls are typed from the computer's
  Windows SDK, and a C++ program comes back as C++ with its classes (Visual C++'s run-time type information gives the
  classes, bases and virtual function tables). notepad.exe: 386 functions judged, 141 verified, 90 weak; cmd.exe: 143
  verified, 230 weak. Convert gains a Checking stage that does this judging and fills the Functions list with each class.
- **A .NET program needs neither ilspycmd nor .NET installed.** CodeBreaker's own port of ILSpy (metadata reader, IL
  disassembler, type system, ILAst and its transforms, the C# syntax tree and writer, `ilspycmd` itself) decompiles to C# in
  the program: ILSpy's 112 Pretty test cases and real .NET 9, Framework 4, XNA and C++/CLI assemblies come out byte for byte as
  `ilspycmd` 11 writes them. Settings counts .NET as ready; the `ilspycmd` setting, if it names a program, still runs that one
  to compare. A .NET assembly, 32- or 64-bit, is no longer sent to a native lane.
- **One C# writer for Java and for .NET** (docs/JAVA_TO_CSHARP_L2.md): Java reaches C# through L2 (Fernflower's tree is
  lowered into L2, and a rule set restates Java's types, library, nested and anonymous classes, enums, lambdas, streams and
  nullable boxes in .NET's terms), and the same ILSpy back end writes it. The old C# writer is retired (see Removed).
- **C and C++17 translations mirror the Java program's files**: one header and one source per class, with Java's names and
  package folders, compiled in parallel (Minecraft Beta: 1,884 files, built in under 2 minutes instead of 5). Go joins as a
  target; Rust frees memory with its own collector and gains varargs, records, switch fall-through and boxed `==`.
- **Format readers generated from the `.fmt` descriptions** (docs/FORMAT_CODEGEN.md): `format_gen` writes a typed C++
  reader for every description at build time, at the speed of a hand reader (a reader moves to its generated code only
  when it is proved never slower). MZ, CAB, the 32-bit ELF readers, XBE, XDBF, PCK, XUR, XPR, XZP and the PS3 and Vita
  SELF readers read through them. New descriptions include ISO 9660, OMF, Orbis and the Switch NRO.
- **A file is told by its description**: `detect` rules in the `.fmt` files replace 20 of the 41 lane probes (Switch, 3DS,
  PS3, Vita, PSP, PS2, PlayStation, Neo Geo, Xbox One, Game Boy Advance, DS, NES).
- **One console writer**: every console's source is written from one description per platform
  (`config/platforms/<name>.json`) on a few shapes (z80-block, banked, cart6502, segmented, vectored, executable, flat), so
  adding a console is a file of data. The per-console writers are gone; the source they wrote is the same on their tests and
  samples. The Saturn and Dreamcast discs come from one minimal-disc writer.
- **PlayStation programs are read from their discs**: a raw `.bin` or a `.cue` opens like an `.iso`, and convert and check
  work on it under the disc's own name (CPUADD.exe: 50 of 50 verified). The Saturn and PlayStation 2 readers use the same disc
  layer. The Nintendo 64's RSP runs and its RDP lists are read.
- **One Xbox 360 recompiler** (docs/RECOMPILER.md): `recompile-project --translator pcode` (off by default; XenonRecomp stays
  the default) writes each PowerPC instruction from its p-code and leaves only what the translator cannot write to
  XenonRecomp, and reports what each wrote. On Minecraft (2,055,017 instructions) and Up (2,084,861) it declines nothing: both
  present 6,600 frames in a 120 s headless check, and the instruction tests give 0 mismatches. It writes C++ 3.4 times the
  size (Minecraft 465 MB against 137) and the programs 5% larger.
- **The compiler's middle on L2** (docs/L2_COMPILER.md; nothing uses it by default): a function held as an L2 tree compiles
  through the same front end as its C text to the same object. Statements, expressions, macros and casts' types are built from
  the tree; lz32's 87 of 93 functions and lzexpand's 22 of 46 give the same object, 0 different.
  `CB_L2CC_MEASURE=1` makes a module build compare each function this way as it builds.
- **A Windows 95 module's source form** (docs/WIN95_TRACK1.md): a 16-bit build writes `<build folder>/source`, the sources the
  link uses, each as it was compiled, with `m.h`, the `.def`, `.rc`, resources and a `makefile` for OpenWatcom's `wmake`.
  `build --check-source` makes it with `wmake` and compares the image: the same image for all 15 MINI.CAB modules. It writes
  `RECOVERY.md` (the original's size and SHA-256, how it was made and checked, every function with its form, where each
  name came from). Imports are called by name, as the SDK spells them (by number: 450 to 18, call sites 967 to 1 on the 15).
- **Windows 95 C in the period's spelling**: `WORD`, `DWORD`, `LONG`, `BYTE`, `MAKELONG` and `MAKEWORD` in place of the
  decompiler's `uint2`, `int4`, `CONCAT22` ...; a module's data-segment variables are `g_<offset>` of one type, and locals are
  named for what they hold (`hMem`, `lpMem`, `hf`, `hwnd`, `i`, `j`). Against LZEXPAND's curated C, type gaps fell from 992 to 36.
- **`source-score <curated folder> <source form>`** (also `compare ... --source-score`): counts a source form's gaps against
  curated C by kind (names, types, control, constants, expressions, comments, files).
- **Names for the functions the Windows API calls back** (window, dialog, thread, hook, timer and enum procedures, by window
  class and dialog title): `names MODULE --review` and `--accept-sure`, and the Proposed names tool. All 56 of Notepad's functions named.
- **Minecraft and Java on the PC** (docs/java/MINECRAFT_LATER_VERSIONS.md): all 87 versions from Indev to Beta 1.9 build and
  run on OpenGL and on Direct3D 7, 8, 9, 10, 11 and 12 (`java port --graphics d3d7 ... d3d12`) from one GL layer. Beta 1.7.3
  and Indev play, Indev with its sounds and music (a RetroMCP workspace's sounds ship with the game), converted programs
  collect garbage (a conservative mark-sweep collector, cycles included), and Convert takes a Java game's folder and builds
  it (a Building stage).
- **In the window**: Convert shows a running clock and the decompiler's progress; Tools hides its output pane until Show
  output and shows how long a run has taken; Settings, Advanced lists the tools CodeBreaker works with (24, from
  `config/tools/<id>.json`) with Scan this computer; the JDK, Visual Studio, MSBuild, CMake, ILSpy, the Xbox 360 SDK and
  OpenWatcom are found on the computer, and a missing or old Java says to install JDK 11 or newer.
- **Outside this machine**: `codebreaker mcp --setup` prints how to connect Claude Code, Claude Desktop or any MCP client to
  this copy; `codebreaker report MODULE` writes one self-contained HTML page about a program.
- **`codebreaker dos-run`** (also `check --dos-run`): a DOS program run on CodeBreaker's own DOS executive, no DOSBox-X: what it
  printed, each file it made or changed (`--save` writes them out), and with `--trace-calls` how often each address was called.
- **x86asm, CodeBreaker's own x86 assembler** (docs/X86ASM_DESIGN.md): NASM 3.02 with CodeBreaker's MASM mode ported to C++
  and built into the program (the `bin`, `obj` and `win32`/`win64` formats; no global state, so assemblies run at once, in
  memory). The same bytes as NASM for 234 of 234 captured runs and 15,000 instruction cases, and 6,236 more from the VxD
  corpus and 190 NE modules. `convert`, the Win95 boot floppy, the Win16 idioms and the VxD builds use it; `codebreaker nasm`
  runs it with NASM's own arguments.

### Changed

- **A 32-bit program's C++ classes are their own source files** (`<Class>.c`, each class's virtual functions), and its virtual
  functions are named by class and slot. A match builds with the declarations repair gives it (imports as `dllimport`,
  globals, `__fastcall` for methods taking ECX), so more functions come out identical.
- **`convert` writes a DOS program as the source files it was made of**, named by its version strings (`main1p.c`,
  `symbols.c` ...), each compiling alone with `wcc -ml`; every function is placed (C1.EXE: `c1.h` and 33 files, and all 444
  functions compile with OpenWatcom, from 350 compiling and 205 errors). A function its callers pass different numbers of words
  is variadic, and more of a program is told apart from its library: assembly inside a library function stays the library's,
  and a match whose code calls the program's own code is the program's.
- **One emulator, one assembler.** The Z80, Game Boy, 6502, 6809, 65C816, HuC6280, CP1610, 8048, F8, TLCS-900/H and V810
  lanes run only on the one p-code emulator. SuperH, PowerPC, ARM and Thumb, MIPS (PlayStation, N64), AArch64 and CP1610
  assemble through the one assembler's descriptions (`gas-sh`, `gas-ppc`, `gas-arm`, `gas-mips`, `gas-a64`, `as1600`).
- **One reader per format**: one PNG codec, ZIP reader and writer, zlib wrapper, EXEPACK module, ISO 9660 reader, XACT wave
  bank, and one C++ class reader for the PowerPC and x64 run-time type information.
- **The NID tables of the Vita, PS3, PSP and Orbis are data** (`config/nids/*.nids`, replacing 10,705 lines of C++ tables).
- **The code base is layered** (docs/SDK_DESIGN.md): layers point one way (a test fails on an include that points up), an
  area's headers are its face unless marked private, and the naming pipeline, the toolchain drivers and the function store
  are areas of their own. The L2 hub's C and C++17 back ends run on the typed tree.
- `tools\gate.cmd` tests what a change can affect (`--full` runs everything).
- The OpenWatcom tree lives in `toolchains/openwatcom`; x86asm's proof cases are in `test-inputs/x86asm/` and the scripts
  that made its generated tables in docs/history/x86asm-generators.

### Fixed

- A check's memory no longer climbs while it judges (the small-block allocator lost a thread's blocks when it ended): peak
  working set of `check` on ntdll 5,625 to 907 MB, user32 3,374 to 485 MB, kernel32 2,461 to 353 MB, with the same verdicts
  and kernel32's check 778 s to 317 s.
- A check no longer dies now and then with no output (a Unicorn 2.1.4 exception handler freed under another thread's throw).
- The 6809's `ROR`, `BLT` and `BGT` and the 6502's decimal `ADC` and `SBC` do what the chips do; the XBE reader reads the
  kernel image thunk where the header has it (0x158).
- A converted Java program's arrays free themselves (reference-counted `JArray`), and three Minecraft versions that did not
  build now do (in-20100104-2258, in-20100124-2310, in-20100125).
- A DOS program's C no longer calls the compiler's stack probe (`_chkstk();`, put there by stack checking): 105 of the 154 C
  functions that broke the C1.EXE behaviour check called it. A far access through a cast and a step steps the cast value,
  not the pointer under it.
- Library code carried unchanged from one compiler to the next is named as the compiler a program was linked with
  (`identify --learn` kept only the first library a routine was seen in).

### Removed

- The old C# writer (`translate/backends/csharp*`) and its goldens; its tests are the one C# back end's.
- The L2 core library `cb_l2` (16,569 lines): its back ends run in the program on the typed tree.
- The separate NASM and its `nasm` setting.
- The hand assemblers (SuperH, PowerPC, ARM, MIPS, AArch64, CP1610) and the emulator interpreters of the lanes named above.
- The per-console source writers (now descriptions), and the need for `ilspycmd` and .NET to decompile a .NET program.

## 2.1.0 — 2026-11-19

### Added
- Four things in the window (state/work/ui-mockup/more-*.png). **Tabs on the finished Source card:** Files (the preview), Functions and Check; Open folder and Convert another file moved to the header's right, the path row (output box, Copy path) stays on the Files tab. **Functions:** every function of the result with its address and a verdict chip (Behaves like the original, Differs, Not checked), a segmented bar with "38 of 42 behave like the original · 1 differs · 3 not checked", and a Show filter (All, Differs, Not checked). The data is `convert::Outcome::functions` (a typed `FunctionRecord`: name, address, verdict, source file and line, filled by a route through `Reporter::functions`); where a route names none the list is read from the output folder's C source, and the function store's latest verdicts (found by the SHA-256 of the program) fill in what a judge filed. Nothing is guessed: today most routes do not judge per function, so most functions read "Not checked". **Check:** the ring with the share of all functions that behave alike, the three counts, Show what differs (opens Functions filtered to Differs) and Check again (disabled with its reason: no route can judge again yet); with no verdicts it says "This conversion was not checked by running it." **Compare:** a function row opens its original disassembly (the `.asm`'s `sub_XXXXX:` or named label to the next label) beside its rebuilt source (the `.c` body), with a function drop-down, All functions and the chip; a click lights the matching lines, which for now means a `call` by name present on both sides (the decompiler records no addresses per line yet), else only the clicked line. **Command palette:** Ctrl+K anywhere opens it over a scrim; typing filters the tools (`tools::all()`), recent conversions and Go to items (Convert, Tools, Settings, Settings: Advanced, Ctrl+,), ranked by prefix, word start, then substring; arrows, Enter and Esc. New cross-platform modules `app/function_source`, `app/palette` and `app/window_functions` with 30 unit tests; `app --screenshot` gained `--state functions|check|compare|palette`, and the gate's screenshots cover them (17 states).
- A DOS program converted to C is C a compiler takes. **The compiler's library is identified, not decompiled:** Microsoft C 4.0's libraries (SLIBC, CLIBC, the floating-point and emulator libraries) are learned into `data/symbols/runtime_signatures.json` (`identify --learn --add` now adds to the table instead of replacing it), a real-mode program's functions are matched against every 16-bit library, and the ones that match are named, declared by their header (`#include <string.h>` ...: `data/symbols/c_library.json` says which header declares each function and what its arguments are) and called by name; `identify` takes DOS programs. **Each function's arguments are its callers':** Microsoft C's caller removes the words it pushed right after the call (`add sp, N`, `pop cx`), so the most any caller removes is the function's argument list, and every call of it is written with them. **The whole program is settled at once** (decompile/c_text_dos): the 16-bit header, a prototype for every function, far pointers as typed `codebreaker_far(segment, offset)` (a register-only inline, no code), the data segment's words named `g_5cd4`, memory outside the program (the interrupt vectors) named once, the structures the decompiler recovered declared, register declarations no statement uses dropped, a `void` function whose callers use its result returning a word, and a function whose callers disagree on its arguments defined the old way. **The program's own structure and names, from its own evidence:** where the same library code is in several compilers' libraries, a function is named as the compiler most of the program's library functions are from (`SignatureTable::match_all`); one only another compiler's library has is said to be "the same code as in" it. `main` and `_cinit` are named from Microsoft C's start-up code (CRT0.ASM calls `_cinit`, `_setargv`, `_setenvp`, then `main`): `main` with its `argc, argv, envp`, `_cinit` the library's. The source files a program carries version strings of (`@(#)lex.c:1.9`, in link order in its data) are its files: each code segment is the file whose data its functions read, the placements kept in link order, and the functions are written file by file (`/* ---- lex.c ---- */`). A pointer into the data segment that starts a string shows it (`getenv((xunknown1 *)0x31a /* "MSC_CMD_FLAGS" */)`). C1.EXE (Microsoft C 4.0's compiler, pass 1): 70 library functions identified, `main` and `_cinit` named, 15 of its 40 source files placed (main1p.c, symbols.c, p1_debug.c, esu.c, gramut.c, p1_init.c, io.c, ioin.c, to_dbil.c, the preprocessor's p0*.c), 77 strings shown, 350 of its 449 functions compile with OpenWatcom (`wcc -ml`), from none.
- A concise Settings page (state/work/ui-mockup/feat-settings-*.png). **General** is three rows, the words on the left and the control on the right: Theme, "Save converted source to" (the folder, with Change...) and "Keep the computer responsive". **What this computer can convert** is one "Ready" row naming what works now (Windows and DOS programs, game consoles, translation, and .NET, Java or Xbox 360 when their tool is found), then a row only for each kind of program whose tool is missing ("Xbox 360 games: Needs the Xbox 360 SDK") with Locate..., which writes the tool's file or folder into settings.json. Every other setting (tool locations, limits, developer options) moved behind the **Advanced** row, a page of its own with a Back arrow. `app --screenshot --state advanced`; the gate's screenshots cover it.
- Five things in the window, in the approved mock-ups (state/work/ui-mockup/feat-*.png). **Source preview:** the Source card of a finished conversion lists the output folder's files on the left (the main source first: `.c`, `.cpp`, `.cs`, `.java`, `.py` or `.asm`, then the other sources and headers, then build scripts and notes) and shows the selected file's first 128 KB on the right, read-only, in a monospace face with simple colouring for C, C++, C# and assembly (keywords, comments, numbers, strings; other files are plain), a note when the file is longer ("Showing the first 128 KB of 3.4 MB.") and "Binary file, 12 KB." for a binary one; the wheel, Up / Down, Page Up / Down, Home / End scroll it, Left / Right and Shift+wheel scroll sideways, Tab reaches the file list (arrows choose a file) and the code, Ctrl+C copies the file shown; the path row (the output box, Open folder, Copy path, Convert another file) sits above. **Recent conversions:** the idle Program card lists the last five conversions under the drop area (the drop area shrinks): the file, a chip with what it became (C, C++17, Assembly ...), how many files were written and when ("2 minutes ago", "today 11:52 PM", "yesterday", "3 days ago", "Nov 12"), kept per user beside the remembered language (`app.recent.json`); a click opens that conversion's Source card, a row whose folder has been moved or deleted says "folder moved or deleted" and offers Remove (Delete removes the focused row); Esc, or the rail's Convert item, goes from a Source card back to the Program card. **Batch:** dropping several files (or choosing several in the file dialog) converts them one after another; the Program card lists the queue (a state icon, the file, the running file's stage, a bar and Done / 62% / Waiting / Can't convert), "Cancel all", "Drop more files to add them to the list" and "n of m done"; files dropped during a run join the end; when all have finished the Source card shows the last one converted and Recent has them all; one file behaves exactly as before. **Drag the result out:** the output box on the Source card is a drag source (OLE `DoDragDrop`, a `CF_HDROP` of the folder, copy or link) with a dashed accent outline on hover and while dragging and the hint "Drag the folder anywhere: Explorer, VS Code, a USB drive." **Taskbar progress and a notification:** the taskbar button shows the run (a moving bar until there is a percentage, then the percentage of the whole queue; red on a failure until the window is looked at; nothing when done), and a conversion or batch that finishes while the window is not in front shows a Windows toast ("setup.exe is converted", "12 files written to Converted\setup", buttons Open folder and Show; none when Windows says not to disturb: a full-screen program, a presentation, notifications off for CodeBreaker; where the toast cannot be made, a balloon). `app --screenshot` gained `--state recent|batch|preview|dragout`. New cross-platform modules `app/source_preview`, `app/recent`, `app/batch_queue`, `app/notify` and `app/window_convert`, and 40 unit tests.
- The window opens with a welcome: "Welcome to CodeBreaker" fades in on the empty window, stays a moment, fades out, and the page fades in (about two seconds; a click or a key goes straight on; not when the window is opened on a file or Windows' "Animation effects" is off; `app --screenshot --state welcome`). The Convert page is now one card the page's whole width: Program (with the Language drop-down in its header) until a conversion is done, then the Program card fades out and the Source card fades in in its place: the finished file, where its source is, Open folder, Copy path and Convert another file (which fades back to Program).
- A character stream behind a running conversion: what CodeBreaker is producing at that moment is typed out one character at a time in the drop area, like an old home computer printing a listing, with a blinking block cursor: the file's first bytes as hex while it is identified, then the text of each source file as it is written (the assembly, the C, the translated code), then the names of the files moved into the output folder. It is real output, not decoration; it fades toward the top and behind the progress, so the file name, bar, stage and Cancel stay clear; it types faster when it falls behind, so it keeps up with the work; it runs only while a conversion is working (about 30 frames a second, the window's own timer) and stands still when Windows' "Animation effects" is off. `convert::Progress::lines` and `Reporter::preview` carry it; outputs are unchanged.
- The window and `codebreaker convert` translate source code to another language. A "Language" drop-down in the Source card (above Output; Original by default, remembered per user) lists every language the translator knows; those it cannot write for the chosen file are disabled with their reason ("Python output is not supported yet", "C# to Java is not supported yet", "needs the .NET SDK ..."). Drop or browse a C# or Python source file (the picker and the hint take source files now), choose C++17 (or C# for the round trip), and the run goes Identifying, Opening, **Translating** (functions written of the total), **Checking** (the translation is built and run beside the original, and what both print is compared), Writing. A run is Done only when both programs agree; otherwise it fails (or says the program cannot be translated yet) and nothing is kept. `codebreaker convert FILE [--to LANG] [--out DIR] [--languages]`: `--to` accepts ids and names (`cpp17`, `C++17`, `c#`), lists the choices when it does not know the name, and refuses an unsupported target before any work; `--languages` lists what the translator can write for FILE. Alt+Down or F4 opens the list from the keyboard, arrows choose, Esc closes; light and dark. `app --screenshot` gained `--state language` (list open) and `--state translating`.
- Every command is usable from the window. A 64 px navigation rail (Convert, Tools, Settings) and two new pages, in the approved design (state/work/ui-mockup/win11-tools.html): **Tools** lists the 76 commands of the table in seven groups under plain-word titles (`pe-source` is "Windows program", `ne-source` "Windows 3.x program", `info` "What is this file?", `judge-cs-cpp` "C# to C++"), with a search over title, command name and description, and a form built from each command's argument spec (`app/tools_catalog.inc`: file and folder fields with Browse, text, free words, drop-downs for choices, switches, lists; the spec is derived from the usage line where that is clear and written by hand where it is loose); Run (Stop while it runs) starts `codebreaker <command> <args>` as a child of the same program through `core/process`, streams its output into a monospace pane, follows the percentages it prints on a thin bar (a moving bar when it prints none) and ends exactly that child on Stop; a run continues while Convert is shown and the rail's Tools item shows a dot. **Settings** edits settings.json (paths with Browse, switches, text) and the theme (System, Light, Dark). `app` and `mcp` are the only commands left out (the window itself; a server that needs an assistant on its pipe). Text boxes are drawn and edited by the window (caret, paste, Backspace, Delete, arrows). `app --screenshot` gained `--state tools` and `--state settings`; the CLI, `help` and every command case are unchanged. New unit tests cover the catalog (every command has a title, group and description or is named as left out), the spec and usage parsers, search, form validation and the command line a form builds, running and stopping a child, the settings rows, and the layout of the rail and both pages.
- A faster gate: `tools\gate.cmd` runs 12 jobs at a time (`CB_GATE_JOBS` changes it), the unit tests in 24 shards balanced by how long each test took last time (`cb_tests --weights`, `--times`, `--area a,b`), and `cb_exe_gate --changed` (opt-in) runs only the cases and tests whose code changed since the last passing run, by a record of each file's content.
- Faster builds: each unity unit of native/cb is chosen by a hash of the source's path, not its place in the list, so adding or removing a file rebuilds only its own unit (a one-file edit rebuilds in about 24 s). The build and gate scripts no longer print "'vswhere.exe' is not recognized".
- The translator's capability API (`translate/capability.hpp`, docs/TRANSLATOR_DESIGN.md): ask for the targets of a file, a language or a decompiled program, derived from the tables of front ends, back ends and wired paths; `translate/translate_file.hpp` runs a path with the judge's steps and reports progress. The judges take an `Observer`. The command cases `convert-to-cpp17`, `convert-python-to-cpp17`, `convert-to-unsupported`, `convert-to-unknown`, `convert-source-as-original`, `convert-languages` and `convert-program-to-java` (the first two and the `--to` ones skip themselves where the .NET SDK, Python or a C++ compiler is not set up: `@needs=translator-cs|translator-py`), 12 unit tests, and the screenshot gate covers the two new states.

### Changed
- A condensed command line: nine verbs that pick their steps from the input, in place of 78 commands for single actions. `convert FILE` (any program to source; `--to LANG`, `--asm`, `--check`), `inspect FILE`, `extract FILE [OUT]` (`--list`), `build FOLDER`, `check FILE` (`--bytes`), `compare A B`, `corpus` (run, progress, scoreboard, place, coverage, reach, list), `lookup NAME` and `xbox` (xex, edit, crypto, config, match); `settings`, `cache` (now also `--tidy` and `--migrate`), `regress`, `serve`, `mcp` and `app` stay. A verb tells the kind of its input with the same detection `convert` uses (a file's format, a folder's contents, a word such as `?foo@@YAXH@Z`) and runs the matching step; a flag or a short word picks one when an input could mean several. Every older command name keeps working as a hidden alias with the same output (`decompile`, `pe-source`, `names`, `sweep`, ...); `codebreaker --help` lists only the verbs, `codebreaker VERB --help` says what a verb picks and ends with its old names. The window's Tools page groups by the verbs (Convert, Inspect, Extract, Build, Check, Compare, Collection, Look up, Xbox 360, Maintenance), with the same plain-word titles; the MCP `commands` and `command_help` tools list the verbs too, and every old MCP tool name works. New unit tests (`app/verbs_test.cpp`) cover that every old name resolves to a verb, that `help` lists exactly the verbs, and each verb's routing.

## 2.0.0 — 2026-11-18

### Added
- The Windows 11 app, and the conversion pipeline behind it. `codebreaker` with no command is now a native window (the old terminal interface is gone): drag a program onto it or press Browse (Ctrl+O), watch real progress, open the finished source folder. Plain Win32 with Direct2D and DirectWrite (no WinUI, .NET, Qt or web view; MSVC, clang-cl and MinGW GCC all build it): the Mica backdrop on Windows 11 (a solid colour elsewhere), the system accent colour and light or dark theme followed live, per-monitor DPI, snap layouts and the system menu on its own title bar, drag-and-drop with a highlighted drop area, Tab / Enter / Space / Esc, and a Fluent InfoBar for a file CodeBreaker cannot convert ("This looks like a PNG image") or a run that failed. From a terminal it starts a detached copy of itself and returns the prompt; from Explorer it hides its console. `codebreaker app --screenshot OUT.png [--state idle|working|done|unsupported|failed] [--theme light|dark] [--size WxH] [--scale N]` draws the real window to a PNG. `native/cb/app/convert` is the platform-neutral pipeline (no operating-system API): Idle, Identifying, [Unpacking], Opening, Disassembling, [Decompiling], Writing, then Done, Unsupported, Failed or Cancelled; stages shown depend on the file (Unpacking for discs, disk images and cabinets, Decompiling where the source is C), each with a weight and real counts (functions decompiled of the total, files written of the total), staged so a failed or cancelled run leaves nothing and an existing folder is never written into (`Converted/name`, `name_2` ...). Routes: Windows 32-bit x86, 16-bit, drivers and DOS programs (assembly source and C), every console lane's cartridges and executables (assembly source), containers of those. New command `codebreaker convert FILE [--out DIR]` prints the stages and percentages (exit 3 for a file it cannot convert). `Decompiler::set_progress` reports functions finished. 6 command cases, 20 unit tests, and a screenshot step in `tools\gate.cmd`.
- Names, phase 2 (roadmap track 7): `codebreaker names MODULE --measure` hides the names a module itself gives (exports, ordinal table, debug symbols) from the naming rules and scores what they say against them (recall, precision, exact and related matches, per rule; `--rules basic` is the phase 1 baseline), and a new rule, `function-forward` (a function that only passes its arguments on to one named function is `<Target>_thunk`, 70%, for review), grows as names are accepted. A rule built and measured first, `<Import>_wrapper`, was wrong in 62 of 64 cases on the Win95 exports and was dropped. Nothing the judge reads changes. See docs/NAMING.md section 5.
- The universal translator, phase 2 (roadmap track 4): the C# front end and the C++17 back end now carry iterators (`yield return` / `yield break`, as a stackful coroutine in `cs::Coroutine`), async/await (`Task`, `Task<T>`, `Task.Delay/Yield/Run/WhenAll/FromResult`, `async Task Main`, on a scheduler with a virtual clock), switch statements over patterns and `when` guards, `var` patterns, query expressions with `let`, `join`, `group by` and several `from` (the compiler's anonymous types become generated classes), and nullable arithmetic (lifted operators, unary minus, `+=`, `??` chains, `.Value` throwing `InvalidOperationException`, `GetValueOrDefault(d)`). LINQ in csrt.hpp is now lazy as .NET's is (generators and endless sources work). New L2 nodes `YieldReturn`, `YieldBreak`, `Await`; the C# back end writes them too (a second back end out of the same L2: the features round-trip to equivalent C#). `codebreaker judge-cs-cpp` on the 23 programs: all agree with g++, clang and MSVC. Fixed: `(a || b) && c` was written without its parentheses. The Python front end lowers generator functions too (`yield` to `YieldReturn`, a `py::generate` coroutine in the C++17 output), and the new `codebreaker judge-py-cpp` judges Python modules against CPython: its corpus agrees on g++, clang and MSVC. See docs/TRANSLATOR_DESIGN.md, "Phase 2 as built".
- Xbox 360 recompiled titles, round 4: `recompile-project` translates every PowerPC module a title ships (Terraria's `HostLoader.dll`, `RuntimeHost.xex`, `NetCFUserMode.dll`; Left 4 Dead 2's 21 engine DLLs; Forza 4's `XMediaFacade` and `SpeechFacade`) with its own configuration and symbol suffix and links it; `XexLoadImage` loads a module by name, binds its imports to other modules' exports and runs its entry. Exports are function roots of the recompiler, and an executable section counts as code. Also the 10-bit front buffer, `k_16_16_FLOAT` textures, `NtSignalAndWaitForSingleObjectEx`, exports found by ordinal name, named kernel objects opened by name (Top Spin 2 runs: 1 to 6000 frames), the XNA game-services event, an end to the relaunch loop of a title that cannot start, and the GPU harness (`CB_SHADER_TEST`) with Texture3D volumes and the new formats.
- Xbox 360 recompiled titles, round 5: shaders compile with the DirectX Shader Compiler (the Windows SDK's `dxcompiler.dll` and `dxil.dll`, copied next to every title's program; about three times faster than FXC, bit-exact on the GPU harness) and on worker threads by default, so the "stalls" of Catherine, Small Arms and Monopoly Plus are gone; Left 4 Dead 2 (the engine DLLs load and the intro movie plays) and Forza Motorsport 4 (its intro video plays) run, helped by render target `8_8_8_8_GAMMA`, the 10-bit front buffer through the display's piecewise-linear gamma ramp, `k_8_8_8_8_AS_16_16_16_16` textures, XEX import-name tables with stray bytes in their padding, reads past the end of a file, `NtQueryInformationFile` classes 26 and 27, `NtPulseEvent`, `RtlDowncaseUnicodeChar` and the thread-name exception; the whole 54-entry table is measured again (46 of 51 recompilable titles run the 120-second check) and Heavy Weapon's missing object is traced to a WMA Pro channel-transform frame (docs/RECOMPILE_STATUS.md)
- Xbox 360 recompiled titles, round 5: shaders compile with the DirectX Shader Compiler (the Windows SDK's `dxcompiler.dll` and `dxil.dll`, copied next to every title's program; about three times faster than FXC, bit-exact on the GPU harness) and on worker threads by default, so the "stalls" of Catherine, Small Arms and Monopoly Plus are gone; Left 4 Dead 2 (the engine DLLs load and the intro movie plays) and Forza Motorsport 4 (its intro video plays) run, helped by render target `8_8_8_8_GAMMA`, the 10-bit front buffer through the display's piecewise-linear gamma ramp, `k_8_8_8_8_AS_16_16_16_16` textures, XEX import-name tables with stray bytes in their padding, reads past the end of a file, `NtQueryInformationFile` classes 26 and 27, `NtPulseEvent`, `RtlDowncaseUnicodeChar` and the thread-name exception; the whole 54-entry table is measured again (46 of 51 recompilable titles run the 120-second check) and Heavy Weapon's missing object is traced to a WMA Pro channel-transform frame (docs/RECOMPILE_STATUS.md)
- The PlayStation 4, PlayStation 5 and Xbox One / Series lanes (x86-64, roadmap track 9): `info` and `reach` take an x86-64 ELF a payload SDK or OpenOrbis links (a PlayStation program is one that names the system's libraries; the console is told by the file name, since a payload does not say), OpenOrbis's fake SELF `eboot.bin` (read back into the ELF it holds; imports by NID, named by hashing a list of well-known function names), and the PE32+ of a dev-mode UWP app in its `.appx` / `.msix` / `.msixbundle` package (zip64 included) or loose. A `.pkg`, a PS5 SELF, a retail-typed SELF and an encrypted `.xvc` / `.msixvc` / `.eappx` are recognised and refused. There is no second x86 core: the decoder is Capstone's 64-bit mode, the runner Unicorn's x86-64 engine and the assembler NASM; the new `source/x64_writer` writes a whole file as one NASM source (a section per run with `vstart`, `[rel label]` for rip-relative operands, `mov_`-style macros for the register moves NASM encodes the other way, strings and `times` runs as data, the rest found out in rounds) and rebuilds it byte for byte. Functions come from the entry, symbols, initialisers, relocation pointers and an exception directory; imports are `got_<name>` / `__imp_<name>` slots and a PLT stub is named for its import (`call puts`). `reach --judge` runs each function on Unicorn with relocations applied and each import a stub that logs `name(args)`, `syscall` logged by FreeBSD name. Real open-source homebrew, all rebuilt identical and verified: OpenOrbis's hello_world and graphics (GPL-3.0; the ELF and the eboot.bin made by its own create-fself), ps5-payload-dev's ftpsrv, klogsrv and elfldr (GPL-3.0; PS4 and PS5 builds), and Moonlight UWP's x64 package (GPL-3.0; the 3.2 MB app executable, 8,771 functions, and one of its DLLs). Details and numbers in docs/TESTED_SOFTWARE.md and docs/LANES.md.
- The Nintendo Switch lane and the AArch64 core (roadmap track 9): `info` and `reach` take a homebrew `.nro` (header, segments, MOD0, the dynamic R_AARCH64_RELATIVE relocations, the asset section kept as data), a `.nso` (LZ4 segments inflated: the rebuilt file is the decompressed program) and the AArch64 ELF devkitA64 links; an NSP, XCI or NCA is recognised and refused. The A64 core is CodeBreaker's own: one table of about 1,000 rows (`decompile/a64`, with `a64_table` and `a64_simd`) that the decoder, the text and the assembler (`build/a64_asm`, GNU as syntax with `:lo12:`, `.incbin`) read, so every decodable word assembles back to itself (60 million random words in the test, and about 98% agreement with Capstone's text), covering the integer groups, every load and store form (pairs, exclusive, ordered), branches, system instructions, scalar floating point and the common Advanced SIMD forms. The interpreter (`emulate/a64`, `a64_simd`) runs them with flags, models the Horizon kernel (SVCs logged by name, IPC commands and `sm:` service names decoded, the homebrew loader ABI) and stops, with its reason, at what it cannot run. `source/switch_writer` writes GNU as source (address pairs as `adrp x0, D_x` / `:lo12:`, relocated words as labels, the relocation table, the header and MOD0 field by field) that rebuilds a NRO byte for byte; `codebreaker reach --judge` verifies all 956, 2,357 and 14,580 functions of ftpd-classic, ftpd and NX-Shell (docs/TESTED_SOFTWARE.md). Left: SVE/SME, the crypto extensions, LSE atomics, half-precision arithmetic (and `fcvtn` / `fcvtl` of half precision).
- The Neo Geo Pocket lane and the Toshiba TLCS-900/H core (roadmap track 9): `info` and `reach` take a `.ngp` / `.ngc` / `.npc` cartridge. The TLCS-900/H is one table (`decompile/tlcs900`: the first byte picks register, source-memory, destination-memory or single-byte rows, the second byte the operation; registers of every bank and part, all addressing modes) read by the disassembler, the assembler (`build/tlcs900_asm`, over `build/byte_asm`, whose new `converge` option sizes an absolute address by its value) and the interpreter (`emulate/tlcs900`: flags, register banks, mul / div, block moves; `swi` and the BIOS vector table are stubs logged by number). The writer (`source/ngp_writer`) writes the whole cartridge with the interrupt handlers a program stores into the BIOS vector table as functions and hardware registers by name; the K2GE register names follow NgpCraft's reference. ASTEROIDS (MIT) rebuilds identical and 60 functions verify.
- The PlayStation 3 lane (Cell PPU, roadmap track 9): `info` and `reach` take a PSL1GHT ELF (ELF64 big-endian PowerPC) or an unencrypted SELF (an encrypted one is recognised and refused); the program is written back as GNU as source (function descriptors found in the data, imports named from PSL1GHT's published NIDs, `sc` annotated with the lv2 system call) and rebuilt byte for byte, and `reach --judge` runs each function in the PowerPC interpreter the Xbox 360 and GameCube lanes share. `decompile/ppc` gained the 64-bit rows (LD, STD, the rotates, DIVD, MULLD, EXTSW, CNTLZD ...) behind a `wide` flag, so the GameCube, Wii and Wii U decoding is unchanged. No open-source PS3 homebrew with plain segments was found, so the lane is proved on ELF files the tests build
- The PlayStation Vita lane (Cortex-A9, ARMv7-A, roadmap track 9): `info` and `reach` take an unencrypted SELF (a `.vpk`'s `eboot.bin`, zlib-compressed segments inflated; an encrypted one is recognised and refused) or its ELF; the program is written back as GNU as Thumb source (imports named from VitaSDK's NID database, `bl sceCtrlPeekBufferPositive`) and rebuilt byte for byte, and `reach --judge` runs each function in the ARM interpreter (now with Thumb-2's branches, IT, CBZ, the common 32-bit integer instructions and the VFP). The 32-bit Thumb-2 instructions without an assembler encoding are written as `.word` with the disassembler's text as a comment
- The Nintendo 3DS lane (ARM11, roadmap track 9): `info` and `reach` take a homebrew `.3dsx` (header, relocation tables, segments) or the ARM ELF devkitARM links it from; the file is written back as GNU as source (pointer words as their target's label, kernel calls named: `@ svcSendSyncRequest`) and rebuilt byte for byte, and `reach --judge` runs each function in CodeBreaker's ARM interpreter (now with ARMv6K and the VFP) over the process's memory. Encrypted `.cia` / `.3ds` are recognised and refused. The ARM core gained `decompile/arm_ext`, a table of ARMv6 and VFP instructions read both ways
- The Vectrex lane and the Motorola 6809 core (roadmap track 9): `info` and `reach` take a `.vec` / `.bin` / `.gam` cartridge (the `g GCE` header read field by field, the program at the byte after it). The 6809 is a table, assembler (`build/m6809_asm`, with ORG, FCB, FDB, FCC, FILL, RMB and EQU) and interpreter of its own: every opcode of the three pages round-trips (disassembled text assembles to the same bytes, indexed forms and indirect ones included) and the interpreter runs them all (flags, MUL, DAA, EXG/TFR, PSH/PUL, every indexed mode). The program comes back as 6809 source with the BIOS routines (Wait_Recal, Moveto_d, Draw_VLc ...) and the VIA 6522 registers by name; the lane runs functions over the Vectrex's memory with the system ROM as stubs whose entries are logged. 4 open-source cartridges rebuild identical (docs/TESTED_SOFTWARE.md).
- The Virtual Boy lane and the NEC V810 core, and the Intellivision lane and the CP1610 core (roadmap track 9): `info` and `reach` take a `.vb` cartridge (header, vector slots, reset slot) and an Intellicart `.rom` / raw `.int` (segments, CRC-16, the header at $5000). The V810 is a table, assembler (`build/v810_asm`) and interpreter of its own: every bit pattern that decodes round-trips through the assembler, the interpreter runs all of it (flags, the 64-bit multiply, floating point, the bit-string instructions). The CP1610 likewise (10-bit decles, SDBD, every addressing mode; `build/cp1610_asm` writes the .rom with its CRCs). Programs come back as source with the VIP / VSU / hardware registers, and the STIC / PSG registers, by name; the lanes run functions over each machine's memory with every device access logged. 4 VUEngine demos (522 functions) and Space Versus (54) rebuild identical and verify (docs/TESTED_SOFTWARE.md).
- The Odyssey 2 lane (Intel 8048) and the Channel F lane (Fairchild F8), roadmap track 9: `info` and `reach` take a `.o2` cartridge (at $0400) and a `.chf` (or a `.bin` starting $55 $2B, at $0800). Each core is a table, assembler and interpreter of its own, every opcode round-tripping (`decompile/i8048`, `decompile/f8`, `emulate/i8048`, `emulate/f8`), over a shared directive layer (`build/byte_asm`: ORG, DB, DW, FILL, EQU, labels). The programs come back as source and rebuild identical; the lanes run functions with every port, data-space and BIOS access logged. Verified on hand-made cartridges only: no open-source homebrew was found for either.
- The Philips CD-i lane (68070, the 68000 core): `info` and `reach` take a disc image (`.iso` / `.bin` / `.cdi`, 2048-byte sectors, found by the Disc Label) or a CD-RTOS module file; the executable modules (OS-9/68000: header parity checked) come back as Motorola-syntax source with the header field by field, `TRAP #0` + call word written as the system call's name (F_Exit, I_Write ...), and a disc is rebuilt with the modules put back. The lane runs functions in the 68000 interpreter with every system call stubbed and logged. The filesystem (path table, directories) is not read.
- Four more console lanes (roadmap track 9): the Atari 5200 (6502: `info` and `reach` take a `.a52` or a raw `.bin` of 4, 8, 16 or 32 KB ending at $BFFF with the start address in its last two bytes; GTIA, ANTIC and POKEY registers named and logged, the BIOS window stubbed; dasm source), the Atari Jaguar (68000: `.j64` / `.jag` / `.rom` cartridges at $800000 and COFF executables `.cof` / `.abs`, Tom's and Jerry's registers named and logged, the GPU and DSP code kept as data; Motorola-syntax source), the Bandai WonderSwan and WonderSwan Color (NEC V30MZ: `.ws` / `.wsc`, the footer with the reset far jump, the I/O ports named and logged, run on Unicorn's 16-bit x86; NASM source found out in rounds against NASM) and the 3DO (ARM60, big-endian: an Opera disc `.iso`'s LaunchMe, or a bare AIF; the ARM interpreter gained `Bus::set_big_endian`; GNU as source, Madam and Clio registers named, the operating-system SWIs logged). `platforms::Id` gained `Atari5200`, `ThreeDo`, `Jaguar` and `WonderSwan`.
- The Sega Dreamcast lane (SuperH SH-4, roadmap track 9): `info` and `reach` take a Dreamcast disc: a GD-ROM dump's `.gdi` (the track files beside it; IP.BIN is in the last data track, whose volume is numbered from the start of the disc), a DiscJuggler `.cdi` (the boot track is found by its content: IP.BIN's ID at a sector start with an ISO 9660 volume 16 sectors on, in 2048, 2336 or 2352-byte sectors), or a plain `.iso` / raw `.bin`. IP.BIN's header is read field by field (hardware ID, maker, device information, areas, peripherals, product number, version, release date, boot file, software maker, title), the file it names (1ST_READ.BIN) is found and loaded at $8C010000 right behind IP.BIN's 32 KB, and a scrambled 1ST_READ.BIN (homebrew on a CD-R) is detected by what the scramble does to delay slots, descrambled, and scrambled again in the disc the lane rebuilds. The SH-4 is a variant of the SH-2 core (`decompile/sh2`, `build/sh_asm`, `emulate/sh2` + `emulate/sh4`): little-endian words, the FPU (single and double operations by FPSCR.PR, pair moves by SZ, FIPR, FTRV, FSCA, FSRRA, FMAC, FLOAT/FTRC, FCNVSD/FCNVDS, FSCHG, FRCHG), SHAD/SHLD, PREF/OCBI/OCBP/OCBWB/MOVCA.L/LDTLB, SSR/SPC/SGR/DBR and the banked registers, and every decodable word assembles back to itself. The interpreter runs register banks (SR.RB), RTE through SPC/SSR, SR.FD, the store queues (PREF flushes to the address QACR gives), and holds the P4 area's registers (cache, MMU, bus controller, DMAC, timers, serial ports) as logged state; the machine model (`engine/machine_dreamcast`) names and logs the Holly's system, Maple, G1/GD-ROM, G2 and PowerVR registers, the AICA and the tile accelerator's FIFOs, and stubs the BIOS's system calls (each entry logged). The disc comes back as GNU as source (IP.BIN's header field by field, physical addresses with the cache bits written `label + 0x80000000`, registers by name, little-endian data) that the lane's own assembler builds back byte for byte.
- The GameCube, Wii and Wii U lanes (PowerPC 750: Gekko, Broadway, Espresso): `info` and `reach` take a GameCube or Wii DOL (`.dol`), a PowerPC ELF (`.elf`) and a Wii U RPX / RPL (`.rpx`, `.rpl`; the compressed sections are inflated and the file laid out again), and tell the consoles apart by what the program touches (MEM2 and the Hollywood registers mean the Wii). The program comes back as GNU as source (the header field by field, each section at its load address, functions found by calls, prologues and pointers, an ELF's symbol names, hardware registers by name, `name@ha` / `name@l`) that CodeBreaker's own assembler builds back into the same file, byte for byte, and its functions are judged in the Xbox 360's PowerPC interpreter extended with Gekko's paired singles, the quantization registers and logged hardware registers. `decompile/ppc` is a table of every 750 instruction read both ways. Eleven open-source programs rebuild identical (docs/TESTED_SOFTWARE.md).
- `codebreaker` builds on Linux (roadmap track 8, phase 2): the service, the MCP server and the QEMU monitor client use `core/socket.hpp` (which gained send timeouts and `timed_out()`); the service's job processes and its detached launch use `core/process.hpp` (`Capture::ToFile(path, append)`, `ProcessSpec::terminal` for the Python terminal interface, `Process::pid()`, `start_detached`); the Xbox crypto takes random bytes, AES/DES/3DES and RSA keys and signatures from `core/crypto.hpp` (CNG on Windows, OpenSSL's libcrypto elsewhere); the allocator stays a Windows-only link-time choice. Windows behaviour is unchanged. The Linux test run (Capstone 5 and Unicorn 2.1.4 built from source, the L2 library built for Linux): 6,572 tests pass, 5 fail, no crash; tests of Windows tools mark themselves `CB_WINDOWS_ONLY`, `testing::rooted()` replaces drive paths, and `CB_CHECK_EQ` keeps the temporaries of both sides alive while it compares. docs/LINUX.md has the state.
- The Sega 32X and Sega Saturn lanes (SuperH SH-2, the first SuperH lanes): `info` and `reach` take a 32X cartridge (`.32x`; the Genesis ROM with the add-on's header at $3C0: the SH-2 program's ROM offset and length, the master and slave start addresses and vector bases) and a Saturn disc (`.iso` 2048-byte sectors, raw `.bin` 2352-byte sectors, or the `.cue` sheet naming one; IP.BIN's header, its four area-code entries and initial program, and the first program the root directory names, at the load address the header gives). The SH-2 is a decoder/disassembler table, a GNU as assembler (`build/sh_asm`: `.long` and `.word` big-endian, `.align n` as 2^n) and an interpreter of its own (`decompile/sh2`, `emulate/sh2`: every SH-1 and SH-2 instruction, delay slots, MAC.W/MAC.L with saturation, DIV0S/DIV0U/DIV1, the multiplies, the divide unit on the chip, a bus of RAM regions and logged devices). The programs come back as GNU as source: a PC-relative `mov.l @(disp,pc),rn` is followed to its constant, which is named (`K_<address>`, written by what it holds: a label of the program, a register of the machine such as `MARS_SYS_COMM0` or `SCU_IST`, a variable in RAM, a number), functions called only through a pointer are found from those constants and from the bytes that follow another function's end, and the header and the vector tables are written field by field. A 32X cartridge is two sources, the SH-2 program (`<stem>.sh2.s`) and the 68000 side (`<stem>.asm`, the Genesis writer's), and the lane runs each side in its own interpreter; a Saturn disc's system area and first program are one source with an `.org` per part. The genesis lane no longer takes a 32X cartridge. Registered through `engine/machine_sh2` (`register_sh2_lanes`), as the Nintendo DS and Neo Geo lanes are. The 32X cartridges and the Saturn disc images of open-source homebrew rebuild identical and are judged (docs/TESTED_SOFTWARE.md). Not done: Dreamcast (SH-4: the FPU, pair moves, FTRV/FIPR; `.cdi`/`.gdi`, 1ST_READ.BIN) is the next session's.
- The PlayStation 2 and PSP lanes (MIPS R5900 and Allegrex, roadmap track 9): `info` and `reach` take a PlayStation 2 Emotion Engine `.elf` (or an `.iso` whose SYSTEM.CNF BOOT2 program is one) and an unencrypted PSP program (`.elf`, `.prx`, `EBOOT.PBP`; an encrypted `~PSP` module is recorded as not handled). The MIPS decoder and assembler gained the R5900 (128-bit LQ/SQ, the multimedia instructions, the second multiplier, the EE FPU, VU0 moves and macro mode's first function group) and the Allegrex (CLZ MAX MADD EXT INS SEB WSBH ROTR, the VFPU's loads, stores and main arithmetic). The ELF is written whole as GNU as source (headers, sections, symbols, a PRX's relocations and a PBP's other files as data) and rebuilt byte for byte; PSP imports are named by NID from pspsdk's published lists. Functions run in one little-endian interpreter over each console's memory map with the hardware registers named and logged and the EE kernel's calls / the PSP's imports logged. Rebuild identical on open-source homebrew: three PlayStation 2 ELFs, nine PSP modules and three EBOOT.PBPs (docs/TESTED_SOFTWARE.md).
- The Nintendo 64 lane (MIPS R4300i): `info` and `reach` take a `.z64`, `.v64` or `.n64` ROM (the three byte orders read as one; the 64-byte header field by field, the boot code IPL3 as data with its CIC chip named, the header's checksums recomputed from the program and compared, the program at the entry point the boot code copies it to); the program comes back as GNU as source (every function, branch likely, doubleword and FPU instructions, hardware registers by name: MI_INTR_MASK, VI_ORIGIN, PI_STATUS ...) that CodeBreaker's own big-endian MIPS assembler builds back into the same ROM, byte for byte, in the byte order the file had, and its functions are judged in CodeBreaker's own R4300i interpreter (64-bit registers, the TLB, the FPU with its rounding modes and MIPS's NaNs, RDRAM, the cartridge with PI DMA, the RCP's registers logged; the RSP and the RDP are not run). The MIPS decoder, assembler and data directives take an R4300 variant, and the PlayStation's behaviour is as it was. 79 open-source N64 programs rebuild identical (docs/TESTED_SOFTWARE.md).
- The TurboGrafx-16 / PC Engine lane (HuC6280): `info` and `reach` take a `.pce` / `.tg16` HuCard (8 KB banks, with or without a 512-byte copier header). The HuC6280 is a table, assembler and interpreter of its own on the 65C02 core (the Rockwell bit instructions, the block transfers TII TDD TIN TIA TAI, TAM / TMA, ST0 ST1 ST2, SET, SAX SAY SXY, CSL / CSH, TST, BSR, and page zero and the stack at $2000 / $2100). The program comes back as ca65 source (`.setcpu "HuC6280"`) and an `ld65` configuration, one segment per bank: code is what flow reaches from the five vectors, with the eight mapping registers followed through `LDA #n; TAM #mask` so a jump into a page lands in the bank it is mapped to, the VDC / VCE / PSG / timer / joypad / interrupt registers carry their hardware names, zero-page operands are `zp_20`, and an instruction that would not assemble back into its bytes is written as data. CodeBreaker's own assembler builds it back into the same card, byte for byte, and each function is run beside the original's in the HuC6280 over the console's memory (MPR mapping, RAM, chips logged by register name, the VDC register ST0 selected shown) when the source is edited.
- The Super Nintendo lane (65C816): `info` and `reach` take a `.sfc` / `.smc` cartridge (a 512-byte copier header is stripped and kept; LoROM or HiROM found from the internal header at $7FC0 / $FFC0 by its checksum pair, map mode, title and vectors). The 65C816 is a table, assembler and interpreter of its own (all 256 opcodes; the accumulator and index registers 8 or 16 bits wide by REP / SEP / XCE; direct page, data and program banks, long, stack-relative and block-move forms; decimal ADC / SBC). The program comes back as ca65 source (`.p816`, `.a8` / `.a16` / `.i8` / `.i16` before an immediate whose width changes, the internal header field by field, PPU / APU-port / WRAM-port / CPU / DMA registers by name) and an `ld65` configuration, one segment per bank; the register widths and emulation mode are followed through the code from the reset vector, so each instruction is decoded at the length the path to it leaves. CodeBreaker's own assembler rebuilds the cartridge byte for byte, and each function is run beside the original's in the 65C816 over the console's memory (LoROM / HiROM map, 128 KB of RAM, the chips logged by name, DMA run and HDMA logged) in the widths it starts in. The SPC700 sound program stays data.
- The 65xx assembler (`build/m6502_asm`) understands the 65C816's `.a8` / `.a16` / `.i8` / `.i16` and takes the encoder's branches that are not two bytes (the HuC6280's BBRn / BBSn, the 65C816's BRL and PER); the 6502 interpreter can move page zero and the stack (the HuC6280's are at $2000 / $2100).
- The Nintendo DS lane (ARM946E-S + ARM7TDMI): `info` and `reach` take a `.nds` ROM; both programs come back in one GNU as source (`.cpu arm946e-s` and `.cpu arm7tdmi` parts, ARM and Thumb state, literal pools under labels, hardware registers by libnds name), with the header field by field, the file name table, the file allocation table (a `.word file_N, file_N_end` pair per file, the files named from the FNT), the overlay tables and the banner (icon and UTF-16 titles) as data, and CodeBreaker's own assembler builds it back into the same ROM, byte for byte. The ARM decoder, assembler and interpreter gained the ARMv5TE additions behind an `Arch` parameter (BLX in both states, CLZ, QADD/QSUB/QDADD/QDSUB, SMLAxy and the other 16-bit multiplies, LDRD/STRD, PLD, BKPT, MCR/MRC; `.cpu` in the assembler picks the set), with the Game Boy Advance behaviour unchanged. The interpreter has the DS memory maps for each processor (main RAM, TCMs, shared and ARM7 WRAM, I/O, video memory) and coprocessor 15; functions are judged in the interpreter of their own processor. Open-source DS homebrew rebuilds identical (docs/TESTED_SOFTWARE.md).
- The Neo Geo and Sega CD lanes (68000): `info` and `reach` take a Neo Geo P-ROM (plain, with its words swapped, or a `.neo` container; two halves can be joined) and a Sega CD / Mega-CD disc image (`.iso` 2048-byte or raw `.bin` 2352-byte sectors; a Genesis probe no longer takes a disc for a cartridge). A Neo Geo program comes back as Motorola-syntax source: the vector table, the header at $100 field by field, the four callbacks the BIOS calls (`user`, `player_start`, `demo_end`, `coin_sound`), the security code, the vertical blank and raster handlers, the LSPC / system ports, the BIOS's calls (`SYSTEM_IO`, `FIX_CLEAR` ...) and variables by name, the second megabyte at the bank window; a `.neo` container's Z80 sound program (and a raw `.m1`) comes back as Z80 source beside it. A Sega CD disc's 32 KB system area comes back as one source holding the boot header, the main CPU's security code and IP (at $FF0000) and the sub CPU's SP (at $6000, entries from its jump table), the gate array and the CD BIOS's calls (`CDBIOS` ...) by name. CodeBreaker's own 68000 assembler builds each back byte for byte, and the functions are judged in the 68000 interpreter over each machine's memory map: the Neo Geo's work and palette RAM, system ports and memory card logged, the LSPC's video RAM modelled, the BIOS stubbed with each call logged; the Sega CD main CPU's Genesis map with the gate array and word RAM, the sub CPU's PRG-RAM, word RAM, PCM and gate array with each CD BIOS call logged. Open-source Neo Geo and Sega CD homebrew rebuilds identical (docs/TESTED_SOFTWARE.md). Not done: the Neo Geo's S / C / V ROMs, the Z80 sound program is not judged, code reached only through function pointers is not followed, Sega CD files after the system area (the programs the IP loads) are not read.
- The ColecoVision, SG-1000 / SC-3000 and Amstrad CPC lanes (Z80): `info` and `reach` take a ColecoVision `.col` cartridge (or a `.rom`/`.bin` with the `$AA55` header), an SG-1000 / SC-3000 `.sg` / `.sc` cartridge and an Amstrad CPC `.dsk` (standard and extended CPCEMU images: the AMSDOS directory is read and the best binary taken), `.sna` snapshot or AMSDOS `.bin`. Each program comes back as sjasmplus / pasmo source (WLA-DX for the SG-1000) with the machine's names (ColecoVision BIOS entry points, VDP and sound ports; the CPC firmware jumpblock) that CodeBreaker's own Z80 assembler builds back byte for byte, and its functions are judged in CodeBreaker's own Z80 with the machine's memory map: the firmware stubbed with each call logged by name, RAM where the machine has it, ports logged (the CPC's with all 16 bits), and no Sega mapper on an SG-1000. Open-source homebrew rebuilds identical (docs/TESTED_SOFTWARE.md).
- The Atari 2600 and Atari 7800 lanes (6502 family): `info` and `reach` take a raw 2600 cartridge (`.a26`; a bare `.bin` only if its reset code is plausible) of 2, 4, 8, 16 or 32 KB with the usual F8 / F6 / F4 bank switching, and a 7800 `.a78` (header versions 1 to 4; linear ROMs of 4 to 48 KB and SuperGame banks; the Activision, absolute, banked-RAM, POKEY and YM2151 boards and the 7800's 2600 mode are not modelled). The 6502 table, assembler (`dasm` syntax: `ORG` / `RORG` per bank, `.w` for an absolute zero-page form) and interpreter are shared with the NES lane; the interpreter's bus gained address masks (the 6507's 13 address lines), quiet RAM ranges and write-only ranges. Each program comes back as dasm source with the hardware's own names (TIA, RIOT, MARIA: `WSYNC`, `COLUBK`, `INTIM`, `BACKGRND`, `CTRL` ...; a TIA address is named by whether it is read or written) that CodeBreaker's own dasm-syntax assembler builds back byte for byte (the 7800's 128-byte header included), and its functions are judged in a model of each machine: the 2600's 128 bytes of RAM with the stack in its mirror, TIA and RIOT registers logged, bank switches logged as accesses; the 7800's 4 KB of RAM with its zero-page and stack windows, TIA, MARIA and RIOT logged, the SuperGame bank select logged. Open-source 2600 homebrew rebuilds identical (docs/TESTED_SOFTWARE.md); a 7800 jump from the fixed bank into a switchable bank is not followed (which bank is selected is a run-time fact), so SuperGame banks are mostly data.
- The Atari Lynx lane (65SC02): `info` and `reach` take a `.lnx` cartridge or a BS93 `.o` object (the homebrew loader format). The 65SC02 is a decoder table, assembler and interpreter of its own (BRA, STZ, TRB/TSB, PHX/PHY/PLX/PLY, INC A / DEC A, `(zp)` and `JMP (abs,X)`; BRK clears D; the indirect JMP does not wrap). A cartridge's boot ROM is modelled as "the loaded image": its encrypted first stage is decrypted (the published public key) and the loaders it starts are run, the ROM's shift routine and the cartridge register RCART0 played, to find which stretches of the cartridge are copied to which RAM, and where the loaders jump; those are the program, the rest of the file (the 64-byte header, the encrypted bytes, the directory, padding) is data. The program comes back as ca65 source with an `ld65` configuration, Suzy's and Mikey's registers by name (`SPRGO`, `DISPCTL`, `GREEN0` ...), that CodeBreaker's own assembler builds back into the same file byte for byte, and its functions are judged in the 65SC02 over the Lynx's memory (every Suzy / Mikey access logged). Open-source BLL demos and cartridges rebuild identical (docs/TESTED_SOFTWARE.md). Not modelled: the boot ROM itself (a loader that ends in it, such as loader.lnx, comes back as data), headerless `.lyx` files and the second cartridge bank.
- The Game Boy Advance lane (ARM7TDMI): `info` and `reach` take a `.gba` cartridge; the program comes back as GNU as source (`.syntax unified`, `.arm` and `.thumb` where the processor changes state, literal pools under labels, the header field by field, hardware registers by libgba name) that CodeBreaker's own ARM/Thumb assembler builds back into the same ROM, byte for byte, and its functions are judged in CodeBreaker's own ARM7TDMI interpreter (both states, banked registers, the console's memory map, the BIOS calls logged). Open-source GBA test ROMs and homebrew rebuild identical (docs/TESTED_SOFTWARE.md).
- The PlayStation lane (MIPS R3000A): `info` and `reach` take a PS-X EXE; the program comes back as GNU as source (every function, the
  header field by field, strings, tables and hardware registers by name) that CodeBreaker's own MIPS assembler builds back into the
  same executable, byte for byte, and its functions are judged in CodeBreaker's own R3000A interpreter (delay slots, the BIOS calls,
  the GTE's registers and its commands that need no division). 58 open-source PS1 programs rebuild identical (docs/TESTED_SOFTWARE.md).

### Fixed
- A fresh clone builds and passes the gate: `tools\build_native.cmd` builds every engine the program calls (the
  decompiler, XEX and NASM included); tests that need copyrighted or out-of-repo inputs find them in
  `binaries/test-inputs/` or in checkouts beside this one, and are skipped where those are absent.
- `dos-build` and `driver-build` write a link script that names the program relative to its folder, so a build
  leaves the source folder the same on every machine.
- `tidy-state` knows the `origin`, `oss` and `setup` folders as CodeBreaker's own.

### Changed
- CodeBreaker has no Python at all. Removed: the terminal interface (`codebreaker/ui`, the `ui` command, its Python launcher in `codebreaker_main.cpp`), its tests (`tests/test_ui.py`, `test_ui_thin.py`, `ui_seed.py`), `requirements.txt`, `pyproject.toml`, the Python-only `tools/check_imports.py`, `tidy.py`, `prune.py` and `make_api_table.py` (the table it generated stays in `data/symbols`), and the "UI tests (python, Textual)" section of `tools\gate.cmd`. `codebreaker.exe` carries its own icon and version information (`native/cb/app/codebreaker.rc`) and is per-monitor DPI aware.
- A platform lane is one plug-in (roadmap track 6): its registration object (`register_lane({...})` in the lane's own `engine/machine_<name>.cpp`: name, platform
  descriptor, probe, machine spec, the `info` text, the extensions `reach` takes) is named once in `engine/lane_list.cpp`, and the places that listed lanes by hand -- the
  platform enum and its probes, `reach`'s probes and extensions, `info`'s detection blocks, the lane kit's chains and name lists, the tests' counts and name lists --
  iterate the registry instead. All 45 console and home-computer lanes moved; `codebreaker info` and `reach` say what they said. `docs/LANES.md` section 5 is the new
  checklist. A lane written against the old enum (`Id::<Name>`, `Probes::is_<name>`, a `case` in `Registry::recognises`) uses `MachineSpec::name` and `register_lane` instead.
- Console-lane source writers are much faster (roadmap track 5): the ARM, MIPS and 68000 assemblers no longer copy the whole label table for every forward reference (PSP DOSBox EBOOT.PBP 185 s -> 3.4 s, 3DS Universal-Updater 102 s -> 3.2 s, Wii U SuDokuL 528 s -> 5.5 s), the Switch writer's search for uncalled functions no longer re-walks found code (NX-Shell 44 s -> 10 s), and `CB_PROFILE=1` times the 3DS, Switch and MIPS writers' stages. Rebuilt files and `reach --judge` tables are byte-identical; numbers in docs/SPEED.md.
- CodeBreaker builds with any modern compiler on Windows: MSVC 2022 and 2026, Clang (clang-cl) and GCC (MinGW-w64).
  Compiler flags are chosen per compiler, Windows libraries are linked by name, MSVC-only intrinsics and CRT calls
  have portable forms, and CI builds and tests with all three compilers.
- Builds need no Python: the engines take Capstone's and Unicorn's headers from `native/third_party/include`.
- Python-era design notes moved to `docs/history/`; the current docs give `codebreaker <command>` and the native
  source paths.

## 1.0.0 — 2026-11-14

The first official release: CodeBreaker as one native C++20 program.

- Every command (75) runs in `codebreaker.exe`; the only Python left is the terminal interface (`codebreaker ui`).
- Lanes: 32- and 16-bit Windows (C, or assembly where it was written in assembly), VxD drivers and DOS programs
  (whole-file assembly, rebuilt byte for byte), Xbox 360 (C per function, or whole titles recompiled to C++), XNA
  (C#, content, HLSL), Java (C++03), NES / Master System / Game Gear / Game Boy / Genesis / ZX Spectrum / MSX
  (assembly source), and the universal translator (Java, Python, C# to C / C++17 / C++03).
- Proven: `tools\gate.cmd` (5,450 unit tests, 155 command cases, the interface's tests); `codebreaker regress`
  all15 2/2, setup 2/2, install 2/2 (Windows 95 to the desktop on 22 rebuilt modules), slow (Minecraft Xbox 360
  Edition recompiled and run headless).
- Release package `CodeBreaker-1.0.0-win64.zip`: the program, its engines and data, no tests.
