[Documentation](../README.md) / Development

# WinCompiler

WinCompiler is CodeBreaker's own C (later C++) compiler. This is its plan: it gives rebuilt programs what Microsoft's compilers of the time gave them:
the same calling conventions, segments, record layout and integer rules and, where possible, the same instructions.
It is developed on the branch `own-compiler`; the present compilers stay in use until this one is measured to be better.

## What it starts from

`kernel/Core.BuildTools/src/build/x86cc` is Open Watcom's C compiler as C++, for 16-bit and 32-bit code. Its two halves differ in worth here:

| Half | What it does | Decision |
|---|---|---|
| `front`, `asm`, `support` | Reads C, checks types, lays out records, knows `__far`, `_based` and the pragmas | **Stays.** Extended where Microsoft's C differs |
| `codegen/object`, `dwarf`, `owl` | Writes object files | **Stays** |
| `codegen` (the rest) | Chooses instructions and registers | **Replaced**, a kind of function at a time |

The code generator is replaced rather than tuned, because what differs is its method. The first count (27 December 2026) says so: of 681 results of
small functions 152 were Microsoft's, and nearly every other one differed in the same few ways:

- **Order.** Microsoft C 8 works out the right operand first and compares the other way round: `a + b` is `mov ax,[b]` / `add ax,[a]`.
- **Registers.** A value used often enough lives in DX, BX, CX, DI or SI for as long as it is needed; results move to AX at the end.
- **Shape.** A loop's test is at its bottom and written a second time before it; each `return` has its own way out.
- **Entry and exit.** `/Gw` gives every far function the Windows prologue.

What was measured of its method since, and is in `codegen16`:

- **Values, not variables.** A variable that holds several values one after the other is a variable for each; a number goes where it is used.
- **Registers.** DX for a value that is only looked at, CX for one that is the last argument of a call, SI and DI for one that lives across a call.
- **Ends.** Ends that do the same are there once. With `/Ox` one of 6 bytes or less is there each time; with `/Oxs` the limit is 3.
- **The frame.** Nearest BP are the variables whose address nobody has; of these and of the others, the small ones first, and of one size the one that is
  used more (`frame_and_addresses.c`).
- **`/Ox` beside `/Oxs`.** A place after a jump is even, the stack is mended with `add sp`, and a shift of 4 bytes is a loop, not a call.

Open Watcom's generator also joins the ends of different functions with jumps when it saves space, which makes one function depend on another.

## How it works

```
C source -> front (Open Watcom's) -> the function's typed tree -> codegen16 (ours) -> code and fix-ups -> object writer (Open Watcom's)
                                                       \-> codegen (Open Watcom's), when codegen16 does not take the function yet
```

- `codegen16` is new code with its own types. It knows nothing of the front end; one adapter, `front/output/own_code.cpp`, hands it the tree and puts
  its code into the object file.
- It takes a function whole or not at all. A function that uses something it does not know yet goes to the old generator, so every program
  compiles at every stage and each step can be measured alone.
- It is used only with `-zmsc`; without it the compiler is Open Watcom's, unchanged.

**Whose code it is.** Open Watcom's files keep their licence (Sybase Open Watcom Public License 1.0), their notices and their entry in
[NOTICE](../../NOTICE), and every change to them is in this repository. `codegen16` is written from scratch. Microsoft's compilers are studied from
outside: C goes in, the code that comes out is read, and a rule is written that gives the same. Nothing of theirs, source, program or decompiled
source, is in the repository.

## How a step is measured

`cb_compiler_compare` compiles C with our compiler and compares each function with what Visual C++ 1.52c made of it, byte by byte, the bytes the
linker fills in aside. It takes under a second.

```powershell
.\Build.cmd msvc Release cb_compiler_compare
```

```powershell
build\msvc\Migrated\bin\Release\cb_compiler_compare.exe subsystems\Build\tests\testdata\compiler16
```

- The functions are in `subsystems/Build/tests/testdata/compiler16`, all our own C. Microsoft's result for each is recorded beside them (`*.expected`), so
  neither the comparison nor the test needs Microsoft's compiler. `--record <folder of Visual C++ 1.52c>` makes the records again after the C changed.
- `agreed.txt` there names every result that is the same. The test `compiler_compare.` fails when one of them no longer is. `--agree` writes the list.
- `--run <first seed> <how many>` makes random C programs, compiles each with our generator and with Open Watcom's (which does not optimize then),
  runs both in the emulator and compares every result. The test `compiler_run.` does it with 40 programs and four sets of switches.
  `--judge <folder of Visual C++ 1.52c>` lets Microsoft's compiler decide where the two differ: Open Watcom's is wrong now and then, or does what
  Microsoft's does not (it takes `case -3` for an `unsigned char` of 253).
- A function our generator does not take yet goes to Open Watcom's. With `_fastcall` that is an error: Open Watcom's passes the arguments in other
  registers, and a caller made by another compiler would not agree with it.
  From seed 2,000,000 on some functions are `_stdcall`, and from 3,000,000 on some take arguments in the registers a `#pragma aux` names, as the C
  of rebuilt modules has them. From 4,000,000 on they take far pointers apart and copy parameters, as the decompiler's C does.
- The same program compares any folder of C files: the C of a rebuilt Windows 95 module, which stays outside the repository.

A step is done when the count went up or a named fault is gone, a test covers it, and the existing tests still pass. Two more checks belong to
every step, because the same bytes on small functions do not prove the others right: random programs must give the right results, and CodeBreaker's own check of rebuilt 16-bit modules must not find more differences than before.

## Whole modules

`CB_WINCOMPILER=1` has 16-bit builds (`CodeBreaker build FILE`, with and without `--module`) use WinCompiler. It is off by default. `CB_OWN_CODE_WHY=1` names each
function our generator does not take, and why.

The decompiler's C is not Microsoft's C: its functions are `__stdcall`, or have the registers of their arguments named by a pragma, and read SS and DS
through small functions made in place; some read their caller's frame from where SP was as they were entered. Our generator takes these as well: a named register gets its argument last, after those on the stack are pushed in the
convention's order.

| Module | Functions | By our generator | Exports that do what the original's do |
|---|---|---|---|
| `SHELL.DLL` of Windows 3.1 | 113 | 111 | 26 of 26 |

The exports are called with zeros only, so this says little about what they do with real arguments; the functions' own comparison does that.

Far pointers are ordered by their offsets alone, as Microsoft C does it. A variable `_based(_segname("X"))` is read through ES, loaded from `seg X`; Microsoft's
compiler loads ES from a word in the data segment where the variable is used once, which ours does not do yet.

### Code for C that is not the original's own

The decompiler's C has more variables than the original had, and far pointers taken apart into two words and put together again. Visual C++ 1.52c makes
longer code of it than ours (measured on 1,006 functions of `NETDI`, `SHELL`, `VER` and `LZEXPAND`), so following it closer does not bring the originals'
size back. With `-oh` beside `-zmsc -os` our generator goes further than Microsoft's. 16-bit builds have it on; without it nothing changes, and the comparison
with Microsoft's code is made without it. In `cb_compiler_compare` the switch is an `h` in `/Oxsh`, which is no switch of Microsoft's.

- A variable that only copies a segment register, or a parameter that nothing changes, gives way to it (`originals.cpp`). The function is made with and
  without the second, and the shorter code is taken.
- A far pointer made of two halves is reached through both, with numbers in the address; the halves of one pointer in memory are loaded with `les`.
- Two words each compared with 0 are put together with `or`, when nothing can go wrong by reading the second.
- At the end a register that only carries something one instruction further goes, and `les` loads what two instructions did (`shorter.cpp`).
- Any local may have a register when the code gets shorter by it.

| Module | Functions | The originals | Before | With `-oh` | The same as the original: before, now |
|---|---|---|---|---|---|
| `NETDI.DLL` | 812 | 192,888 | 223,643 | 209,157 | 25, 35 |
| `VER.DLL` | 49 | 6,923 | 7,869 | 7,422 | 3, 3 |
| `LZEXPAND.DLL` | 102 | 19,140 | 23,046 | 21,831 | 0, 0 |

(Bytes of code, without the padding after functions.)

### What made the originals

How a far function loads DS, counted by its bytes in the 16-bit files of an installed Windows 95 (an entry of another shape is not counted):

| Entry | Where |
|---|---|
| `mov ax,ds; nop; inc bp; push bp; mov bp,sp`: Visual C++ 1.52c's with `/Gw` | nearly every file that has such entries: `NETDI` 30, `SETUPX` 25, `SYSDETMG` 46, `TWAIN` 49; linker 5.30 to 5.60 |
| `push ds; pop ax; nop; inc bp; push bp; mov bp,sp` | `OLECLI` 262, `LZEXPAND` 68, `OLESVR` 24, `OLE2CONV` 10, all of linker 5.10 or 5.20; and Windows 3.1's `SHELL` 54 |

Visual C++ 1.52c wrote the second with no switch tried, so an older Microsoft C probably made those; not confirmed. The entry fits 1.52c for the others but does not
prove it.

Visual C++ 1.52c has a second code generator, `Q23.EXE`, for `/f` and `/Od`. It ends functions with a jump to the next instruction (`E9 00 00`) before
`pop di; pop si`. `TWAIN.DLL` has that 212 times, `TWUNK_16.EXE` 136 and `CTL3DV2.DLL` 47; the other files with these entries, but for 2 in `STDOLE.TLB`, not once.
WinCompiler does not follow it yet.

Files CodeBreaker rebuilt itself must not be taken for originals: they hold `mov bp,sp` as `89 E5`, Microsoft's as `8B EC`.

## Which variable is in SI

A variable that is wanted after a call is in SI or DI, or in memory. How Microsoft C 8 chooses was measured, not guessed: `kept_two.c`, `kept_three.c` and
`kept_in_blocks.c` hold every short order of reads of two and three variables, straight on and spread over branches and loops. `codegen16/kept.cpp` does the same:

- Each straight piece of code a variable is read in is worth its reads and one more; a variable that is no parameter gets two more. What is used in a
  loop is judged by the loop alone. The one worth most gets SI, the next DI.
- Of two worth the same, the one met last in the code goes first when both find a place; with three and more, the one met first.
- Two variables wanted in one straight piece of code never share a register, even when the first is done with before the second begins.
- A parameter is loaded where the piece of code begins that uses it, DI before SI. When several pieces do, it is loaded where the way to all of them
  still is one, after the last call there.

Whether a parameter gets a register at all, when it is only read (`kept_by_calls.c`, `kept_in_branches.c`, `kept_in_switches.c`):

- Read in one piece of code: when it is wanted after a call, or is read twice there, once to make an address, and something is called there too.
- Read in several pieces: when one of them comes before all the others, or in a loop; else when those that can follow each other are worth 6 together.
  The cases of a `switch` cannot follow each other, so a parameter that each of them reads once stays in memory.
- In one straight piece of code (`kept_beside_arguments.c` has every choice of up to four): of the variables wanted after a call the first two have SI and
  DI, in this order, also when AX serves the first after all. When the piece has just three variables and its first call has met them all, as an argument, as
  its result or before it, the last of those that would be kept stays in the frame.
- What such a variable is used for last is worked out in its register (`worked_out_in_place.c`): `add si,[b]; mov [g],si`. What is given back is worked out in
  AX, from the variable on.
- The sides of `+ * & | ^` and of a comparison are taken in one order, however the C has them (`in_order.cpp`; `sides_in_order.c`, `sides_of_all_kinds.c`,
  `sums_in_order.c`): what was declared last comes first, a local before a parameter and a parameter before a global. `a > b` and `b < a` are both
  `cmp b,a`. A chain of three or more is sorted whole. Values reached through pointers are sorted among themselves, by the place in the record first. The
  variable taken first is also the one that is met first, for the choice of SI and DI. `a *= b` stays as it is written.
- `for (i = 0; i < n; ...)`: the test before the loop asks for the number, `or di,di` where n has DI.
- A far pointer made of two numbers is pushed as two numbers, and one whose segment is a number other than 0 gets that in DX (`far_pointers_of_numbers.c`).
- A far pointer that a call gives, used at once: `mov bx,ax; mov es,dx`, but ES first when the memory is only compared with a number (`used_after_calls.c`).
- A long that is read from the frame has both halves stored, though nothing reads one of them, once a call has been given the address of a variable of the
  function's own (`longs_beside_addresses.c`); else only the half that is read is stored (`longs_kept_over_calls.c`).
- A loop whose body ends in `if (x) return 3;` goes back to its first test, which is made in one place (`returns_at_loop_ends.c`, `returns_in_loops.c`,
  `returns_and_breaks.c`). What ends the function stays there when the loop is `while (x)` or has two ways out or more; else a jump leads to it, behind all.
- Three variables or more for SI and DI, in a function where two ways meet again (`crowded_registers.c`, `crowded_and_called.c`): one that goes on over a
  call to another piece of code stays in the frame, unless it is read after a call inside a piece that has no more than two of them. Where each `if` only
  returns, the ways do not meet and it has its register (`crowded_and_returned.c`).
- A result of a call that is held over another call has SI or DI. A parameter that is read in several pieces of code, one of which works out such a result
  with it, has the other one instead of CX (`parameters_beside_results.c`); it goes first when no other parameter is read.
- A long of which only the low word is read (`low_words_of_longs.c`) is a word, but keeps the four bytes of its place in the frame. In SI or DI it is put
  after AX was pushed: `push ax; mov si,ax`.
- After `mov si,ax; or si,ax` another variable is still copied from AX, but SI is what is stored and pushed (`copies_of_results.c`).
- One that gets a new value (`changed_parameters.c`, `changed_two_parameters.c`, `changed_and_passed.c`, `changed_and_crowded.c`): in SI or DI when it goes on
  from a piece of code that calls something after its first use. Else the piece with the call that reads it decides: of the parameters read there two find a
  place, the last in CX and the one before it in SI; with three the first stays in memory, with four or more all do.
- A loop has its own register for a parameter (`kept_in_branches.c`, `loops_and_parameters.c`), loaded in front of it, when a loop or a block reads the
  parameter and just one block after that does, to which other ways lead too. What reads it outside loops goes to memory.
- `if (x) break;` at the end of a loop jumps back to the loop's test, which is then made in one place.
- A variable that has no use for its place in the frame may have the place all the same (`frame_places.c`): one that is given a number and read in
  another block, and a long that DX:AX serve but that is read in another block or by halves.
- What one block gives a variable and another passes to a call (`chosen_values.c`) is in SI after a plain `if (x) v = a; else v = b;`, else in CX.
- Where two ways meet, a register and a variable that are alike on both are known to be alike, unless a number is what they hold on one of them.
- With `-zmsc` the names are Microsoft's too: `_MSC_VER` is there and `__WATCOMC__` is not (`names_of_the_compiler.c`). Before, the header that SHELL is
  compiled with took `_fastcall` away, and those functions had their arguments on the stack.
- What ends the function inside a loop stands behind the loop (`loops_that_return.c`). A loop that begins with `if (x) return 0;` is entered at that test,
  which stands at its end; when the test itself gives a variable a value, only the `return` moves.
- Of two longs in memory the one loaded to be compared is a variable of the module, then a local, then a part of a record, and what a pointer leads to
  last (`compared_longs.c`). What had to be worked out is compared where it is.
- `sub ah,ah` stands behind `mov al,[bp+6]`, and in front of it only when the instruction before gives the register the memory is reached through
  (`cleared_halves.c`). It is left out while the half is still 0.
- An address in a parameter that one piece of code reads twice is in BX, but in SI when that piece also reads a byte, stores two bytes, or stores a byte
  after a long (`pointers_to_bytes.c`, `pointers_beside_bytes.c`, `fields_and_bytes.c`). `x & 0xff` of an `int` does not count as reading a byte.
- What a straight piece of code works out twice is worked out once (`repeated.cpp`, `repeated_values.c`, `repeated_pointers.c`), up to the next label or
  jump. An index is kept in BX, a value in AX, a pointer read through another pointer in DI. That pointer is read again after a call and after a store
  through any other pointer; a store to a variable of the module or through the pointer itself does not count.
- Between an instruction that loads a pointer and one that uses it, a number for another register is put when it comes next (`filled_gaps.c`).
  `xor ax,ax` stands just before AX is first needed.
- `or si,ax` after `mov si,ax` does not tell Microsoft C 8 that SI is 0 past the jump; `or si,si` does (`zeros_and_loops.c`).
- A loop entered at its test has a parameter's register loaded just before the jump there.
- Of two compared words, one that was worked out comes first, then a variable that a call gave its value in this piece of code, before a place in the
  frame (`compared_words.c`, `compared_with_results.c`). `-a < 5` is asked as `a > -5`, `a + 5 == 7` as `a == 2`, `a - b` as `a != b`
  (`tests_made_simpler.c`).
- What was copied from AX is used from AX while it is there. Where a label is, AX is known by one name only: the first variable in memory it was stored
  to, else the register it was copied to (`names_of_ax.c`). `or si,ax` gives SI a value of its own.
- A parameter whose own value is never read is a variable like any other (`replaced_parameters.c`).
- After `or ax,ax` and `jnz`, AX is known to be 0, so `return 0` there needs no `xor ax,ax`.
- Not followed, being mistakes: `(long)(p * -100) >> 16` is the constant 0 with Microsoft C 8, though it is -1 for a product below 0
  (`(long)(p * 32767) >> 16` is the sign of `-p` for it), and
  `0 <= -u` with `u` unsigned is asked as `u == 0`, though it always holds. Ours gives what C says.
- A word made of two bytes, `h << 8 | l`, is loaded byte by byte when at least one of them is a number or is in memory reached by name: `mov al,[l]; mov ah,[h]`.
  The high one goes first when it is a number, or when only the low one is in the frame. A high byte that was worked out makes room in CX first (`words_of_bytes.c`).
- `x + 0x5900` is `add ah,0x59`; `x - 0x5900` stays `sub ax,0x5900` (`high_byte_changes.c`).
- `/G0`: numbers are pushed through AX, shifts by 2 are two shifts and longer ones go by CL, and there is no `enter`, `leave` or `imul` by a number
  (`early_processor*.c`).
- Two words stored as one long: a half that is a register variable or a number is stored as it is, also when the long goes through a far pointer type.
- A difference that is no mistake of either: `-a < 15` is asked as `a > -15`, and Microsoft C 8 works it out ahead when it knows `a`. For -32768 the two
  differ, which C allows.
- Not done yet: the call of `__chkstk` that Microsoft C 8 makes in every function without `/Gs` and `/Ox`.
- A word that arrives in AX is copied to DX (BX, when DX is another parameter's) before a byte of it is taken or it is compared with a number. One that the
  function gives back stays in AX, unless a byte of it meets a byte in memory. With `/Gw` the copy goes by way of the frame: `push ax; mov dx,[bp-2]`.
  A byte that arrives in AX stays in the frame when it is compared with one in memory (`fastcall_bytes.c`, `fastcall_words*.c`).
  When the function also calls another one, the copy is in CX if what that gives is given back or there is no branch; a word that is only compared with a
  number ahead of a call stays in AX (`fastcall_words_and_calls.c`). A far `_fastcall` function has no Windows entry code, not even with `/Gw`
  (`fastcall_far.c`).
- What a far pointer in memory leads to, by an index: the index is in BX and the pointer in ES:SI, or the other way round when a number is added too
  (`far_pointer_indexes.c`).
- A place in the frame that nothing uses makes no frame by itself, unless a long is used by halves in one step, or with `/Ox` (`unused_places.c`). The half
  of a long that nobody reads is not stored (`unread_halves.c`).
- A long in memory that is multiplied, divided or shifted in place is changed by the routine that takes its address, also when its new value is used, when it
  is written `g = g * a`, and when it is an element of an array in the frame (`longs_changed*.c`). `x % -3` is done as `x % 3`.
- `-x > 15` is asked as `x < -15`, with the comparison's own sign (`negated_comparisons.c`). For an unsigned `-u > 15` Microsoft C 8 does the same, which is
  wrong for 0; ours works the value out.
- Not done yet: the load for one of three places, where an `if` with an `else` follows, stands behind the function's end.

Not explained yet: 11 of the 163 cases with `if` and `else` and 2 of the 163 with a loop, where the other variable is in SI.

## Order of work

1. **The comparison**, and SHELL's missing result. Done: SHELL's header named the data segment's selector twice and lacked a macro.
2. **16-bit, functions without loops:** integers, bytes, near and far pointers, records, globals, calls of every convention, branches, returns, every
   prologue (`/Gs`, `/Gw`, `_loadds`, `_export`).
3. **16-bit, the rest of the language:** 32-bit integers, `switch`, records as values, bit fields, `_based`, `_huge`, floating point, `_asm`.
4. **16-bit, registers and loops:** which value gets which register, and what `/Ox` does to loops.
5. **32-bit pointers in 16-bit code**, which about 500 functions of USER need.
6. **32-bit code** beside Visual C++ 1.10, 2.0, 2.1 and 4.0: the same generator with a second table of instructions and registers.
7. **C++**, after the C lanes hold.

When codegen16 takes every function of a lane, Open Watcom's generator for that lane is deleted.
