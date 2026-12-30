[Documentation](../README.md) / Development

# Microsoft's code, as measured

[WinCompiler](own-compiler.md) makes, where it can, the instructions that Microsoft's compilers make: Visual C++ 1.52c (Microsoft C 8) for 16 bits
and Visual C++ 2.0 for 32. This page holds the rules it follows, for whoever changes its generators. Each rule was confirmed by compiling small
programs of our own with both compilers and comparing the bytes. The names in brackets are those programs, in
`subsystems/Build/tests/testdata/compiler16` and `compiler32`, or source files of `codegen16` and `codegen32` in
`kernel/Core.BuildTools/src/build`. "Ours" is WinCompiler.

**Jump to:** [In short](#in-short) · [C that is not the original's own](#code-for-c-that-is-not-the-originals-own) · [What made the originals](#what-made-the-originals) ·
[Not optimized](#code-that-is-not-optimized) · [Longs with /G3](#longs-with-g3) · [SI and DI](#which-variable-is-in-si) · [Loops](#loops) · [Visual C++ 2.0](#visual-c-20)

## In short

How Microsoft C 8 makes code:

- **Values, not variables.** A variable that holds several values one after the other is a variable for each; a number goes where it is used.
- **Registers.** DX for a value that is only looked at, CX for one that is the last argument of a call, SI and DI for one that lives across a call.
- **Ends.** Ends that do the same are there once. With `/Ox` one of 6 bytes or less is there each time; with `/Oxs` the limit is 3.
- **The frame.** Nearest BP are the variables whose address nobody has; of these and of the others, the small ones first, and of one size the one that is
  used more (`frame_and_addresses.c`).
- **`/Ox` beside `/Oxs`.** A place after a jump is even, the stack is mended with `add sp`, and a shift of 4 bytes is a loop, not a call.

## Code for C that is not the original's own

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
- A chain of tests of one value, `if (x == 1) ... if (x == 2) ...`, is the switch the original had (`rebuilt_switches.cpp`). The function is made with and
  without each chain, and the shorter code is taken. A switch on a byte tests the byte.
- Two arguments that are the halves of one long, `f(n + 1, (n >> 15) + (0xFFFE < n))`, are one long argument again (`rebuilt_longs.cpp`).
- A comparison without sign that is added or taken off, `high + (WORD)(low + n < low)`, is an `adc` or `sbb` of the carry (`lower.cpp`).
- An address worked out in a register for the next instructions goes into them, and a number that several of them hold comes from one free register
  (`shorter.cpp`, `shared_numbers.cpp`).
- The loops the decompiler writes for `rep movs`, `rep stos` and `repne scasb` become those instructions again (`rebuilt_strings.cpp`), a loop on words
  and the one on the odd byte behind it together. Such an instruction does nothing with a count of 0 and copies the lowest first, as the loops do, so
  this holds for places that lie over each other. The pointers and the count get their last values where something still reads them.

## What made the originals

How a far function loads DS, counted by its bytes in the 16-bit files of an installed Windows 95 (an entry of another shape is not counted):

| Entry | Where |
|---|---|
| `mov ax,ds; nop; inc bp; push bp; mov bp,sp`: Visual C++ 1.52c's with `/Gw` | nearly every file that has such entries: `NETDI` 30, `SETUPX` 25, `SYSDETMG` 46, `TWAIN` 49; linker 5.30 to 5.60 |
| `push ds; pop ax; nop; inc bp; push bp; mov bp,sp` | `OLECLI` 262, `LZEXPAND` 68, `OLESVR` 24, `OLE2CONV` 10, all of linker 5.10 or 5.20; and Windows 3.1's `SHELL` 54 |

Visual C++ 1.52c wrote the second with no switch tried, so an older Microsoft C probably made those; not confirmed. The entry fits 1.52c for the others but does not
prove it.

Visual C++ 1.52c has a second code generator, `Q23.EXE`, for `/f` and `/Od`. It ends functions with a jump to the next instruction (`E9 00 00`) before
`pop di; pop si`. `TWAIN.DLL` has that 212 times, `TWUNK_16.EXE` 136 and `CTL3DV2.DLL` 47; the other files with these entries, but for 2 in `STDOLE.TLB`, not once.
WinCompiler follows it in `quick.cpp` ([below](#code-that-is-not-optimized)).

Files CodeBreaker rebuilt itself must not be taken for originals: they hold `mov bp,sp` as `89 E5`, Microsoft's as `8B EC`.

## Code that is not optimized

With `/Od`, and without any `/O` at all, `generate` hands the tree to `quick_code` (`quick.cpp`). It follows `Q23.EXE`, whose rules were measured from what it
writes. The tree is walked once, statement by statement. Variables are in the frame (words of the `register` class in SI and DI), values in
registers until something else needs those, and then in new words of the frame, so it never runs out of registers. `quick_order.cpp` puts the test of a loop at its
bottom; the front end gives each switch a label at its end, where its tests stand, and a jump past each `else`. `quick_frame.cpp` makes the frame, the entry and the
exit and, for the 80386 alone, goes over the code once more. The machine code is written by the encoder of the other generator.
What it refuses (floating point, entries for Windows, calls with rules of their own) the adapter makes as with optimization: right, but not Microsoft's bytes.

Not as Microsoft's:

- The order of the variables in the frame is that of their declaration. Microsoft's depends on where in the compiler's memory each name was put when the file was read.
- The segment of a far variable is a number in the instruction, not a word of `CONST`.
- `/Od` with `/Oi` or `/f-`, for which Microsoft C uses its other generator without optimization.
- Which jumps are short with `/G3`: ours are all that can be.
- Floating point: right, but with the steps of the other generator (`floats.cpp`). Microsoft compares by a routine of the library and exchanges the two on top of the stack.
- Where a bit field is assigned to and its value is used as well: `Q23.EXE` gives that value without its sign, which is wrong; ours has it.
- A variable that assembly names is reached with 16 bits of displacement.

What Microsoft C recorded for the programs in `testdata/programs16` is also what their code does without optimization; the tests run them that way too.

## Longs with `/G3`

With `/G3` Microsoft C 8 makes the same code on words as with `/G2`, registers and all, and joins instructions as the last thing. `longs_of_386.cpp` does the
same: `mov ax,[g]; mov dx,[g+2]; add ax,[h]; adc dx,[h+2]` becomes `mov eax,[g]; add eax,[h]`. Every function is right without that pass, and nothing of it
runs for `/G2`. What was measured:

- A pair of registers begins with two loads that stand together, a word made longer (`movsx`) or a product or quotient of the library. It goes on
  over every step of two instructions that stand together, and over loads of other registers in between. A shift of an index or a jump ends it, so
  `arr[i] = g` stays in words.
- When the high half is not wanted any more, all of it is joined. When it is, only from two steps on, and it is made again: `mov edx,eax; shr edx,16`, or
  `mov dx,[g+2]` after a store. So `return x + y` stays in words and `return x + y + z` does not.
- A long that is shifted and used for its low half alone stays in words.
- The library's products, quotients and shifts are done where they stand (`imul`, `idiv`, `shl`): for size when something more is done with the result, for
  speed always. Memory is never changed by the library through its address.
- Comparisons of longs are one `cmp`; two `int` that stand side by side are compared by themselves, though they are stored and pushed together.
- For speed records are copied with `rep movsd`.
- `strlen`, `strcpy`, `strcat`, `strcmp`, `memcpy`, `memset` and `memcmp`, and the same with `_f` in front, are done where they are called
  (`library_in_place.c`, `library_in_place_more.c`), with `/Oi` (part of `/Ox`) or after `#pragma intrinsic`: `repne scasb`, then the words and the odd byte. A
  `#pragma function` holds for the calls behind it, and a function that the file has defined itself is called (`library_names_of_ones_own.c`,
  `library_functions_defined_later.c`). In a module's C (`-oh`) only `#pragma intrinsic` asks for it. Not done yet: a short text copied with plain
  stores, and a function that was never declared, which is called. Under `/AMw` Microsoft's near `strcpy` between a global and a local reads and writes the wrong segments;
  ours does not.

Microsoft's compiler makes a mistake here that ours does not: `*p * *q` of two `long *` in memory loads both pointers into BX and then multiplies
`*q` by itself. It also stops with an error, for speed, at a function that returns a long shifted by 2 or 3.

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
- With `-zmsc` the names are Microsoft's too: `_MSC_VER` is there and `__WATCOMC__` is not (`names_of_the_compiler.c`).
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
- Without `/Gs` and `/Ox` (and with `/Ge` after them) every function first calls a routine that makes room for its variables: `xor ax,ax` or `mov ax,n`,
  then `__aFchkstk` or `__aNchkstk`, after BP and DS are set up and before DI and SI are pushed. A `_fastcall` function gives the size in CX
  (`__aFrchkstk`, `__aNrchkstk`). A `_loadds` function then pushes DS above its variables and leaves as one with `/Gw` does
  (`stack_checks*.c`). For a link without Microsoft's library ours writes the four routines; they make the room and do not test the stack's end.
- The way out of a `switch` that ends a loop leads to the loop's test, not back to its start (`returns_and_breaks.c`).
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
  wrong for 0 (`n >= -v` with n = 303 and v = 0 is false for it); ours works the value out.
- Not done yet: the load for one of three places, where an `if` with an `else` follows, stands behind the function's end.

Not explained yet: 11 of the 163 cases with `if` and `else` and 2 of the 163 with a loop, where the other variable is in SI.

## Loops

In a function that calls nothing the registers of a loop's variables are chosen another way (`ranges.cpp`; `registers_in_loops.c`, `registers_in_order.c`). A
variable is several candidates: each is a run of neighbouring blocks that want it, and a loop begins and ends one. Each has a price, its uses times 4 for
every loop around it, shared by those beside it. The dearest gets a register first, and one that costs more in loads and stores than it saves goes back to
memory. Where a variable would have two registers, or one for a part of its life, the older choice is used.

Arrays in loops (`step_pointers.cpp`; `arrays_*.c`):

- `p[i]` with elements of two bytes and more is reached through a pointer that moves along; with bytes only for speed or where the loop
  just fills or copies. The pointer is set after the test in front of the loop. A counter that nothing else asks for then counts down to 0, by `loop` when it is in CX and the code is to be small.
- One array of the module and a known number of times: the pointer is compared with the array's end. Several: one index for all of them.
- The step after a statement that reads the pointer once goes into it: `mov ax,[bx]; inc bx; inc bx`. So does the counter's in `p[i] = i`.
- An array filled with a value that stays, or copied from one name to another, is `rep stosw` or `rep movsw` (`string_loops.cpp`; `arrays_filled.c`), with one
  byte more for an odd count. A copy through pointers stays a loop: the two may overlap.

Where ours keeps the index though Microsoft C 8 does not, because its way can go wrong: a pointer compared with the end when the array is not reached each time
round or the loop can be left early (it could go round the segment's end), the same downwards, and an array in the frame where SS is not DS.

Not followed yet: a sum that has its first value from before the loop often stays in the frame when the number of times is not known. Why was looked for and not
found: no set of live variables that was tried explains it. Also open: loops that step through far pointers, `lodsb`, fills downwards (`std`), `rep movsw` for longs
that are not 0, two loops filled as one, and with `/AL` the shorter way to an array's address (`mov di,offset t`).

## Visual C++ 2.0

- **Frame.** Arguments are reached by ESP. With `/O1` more than three references to the stack give an EBP frame; with `/O2` none was seen. 2.0 leaves out of the count a
  parameter that is only an operand or only loaded; what is pushed from memory and elements of arrays count. 4.0 counts them all.
- **Registers** are taken in the order EAX, ECX, EDX, ESI, EDI, EBX, EBP. The ones to be saved are pushed EBX, ESI, EDI, EBP.
- **Arguments.** `/O1`: `push [mem]`. `/O2`: loaded first. `add esp,N` after each call of a `__cdecl` function.
- **Returns.** `/O1`: one exit, the others jump there. `/O2`: a `ret` for each.
- **Multiplying by a number.** `/O1`: `imul`. `/O2`: chains of `lea`, `shl`, `add` and `sub` for every factor tried (2 to 66, and nine from 100 to 1024). Both: `shl` for powers of 2,
  `add eax,eax` for 2.
- **Dividing by a number.** `cdq; idiv`, never a multiplication; by a power of 2 `cdq; and edx,n-1; add; sar`.
- **Widening.** `/O1`: `movzx`. `/O2`: `xor r,r; mov r8,m`. Signed: `movsx` in both.
- **Numbers stored more than once.** With `/O1` 0 or 1 goes into a register for three stores through a pointer, 0 for two stores to globals.
- **Switches.** `/O1`: tests up to 7 values, from 8 a table when the last value less the first is at most 4 times their number, else it is split. `/O2`: a table from 4 values, up to a
  range of 255. A table of bytes stands before the table of addresses when that saves 4 bytes or more.
- **Library functions.** `/O2` writes `strlen`, `strcpy`, `strcmp`, `strcat`, `memcpy`, `memset` and `memcmp` out.
- **Order of operands.** Every name the C front end meets gets a number, one after the other: variables, types, tags, enumerators, named parameters, function bodies, strings, and
  some statements. Every tree gets a key from the numbers in it: a weight that grows with its size and four bits that spread equal ones. The operand with the larger key goes left, and chains
  of one operator are sorted by it. So other declarations in front of a function change its code. `front/declare/namenumbers.hpp` counts the names, `in_order` makes the keys. On 10,920 orders of
  `a * b` it is always right. Open: some sums of three and more terms with equal keys (10 of 153 tried).
- **Order of instructions.** Always for the Pentium: `/G3`, `/G4`, `/G5` and `/GB` gave the same code wherever they were tried. Pairs are looked for among the next few instructions.
- **Truth values.** What can be put in the carry becomes `sbb` or `adc` (`x == 0`, `x == y` by a subtraction, unsigned order); of the rest one value is loaded between the comparison and the jump.
- **Loops** are tested at their end, with the test copied in front.
- **A value loaded** and used once or twice takes EAX, ECX or EDX, the one written longest ago.

4.0 also changes memory in place more often, writes 64-bit shifts by a number out with `shld`, and tests for the faulty Pentium before `fdiv`.

How the versions differ on the set:

| | equal |
|---|---|
| 2.0 and 2.1, `/O1` and `/O2` each | 226 of 228 |
| 2.0 and 4.0, `/O1` | 196 of 228 |
| 2.0 and 4.0, `/O2` | 216 of 228 |
| 2.0: `/O1` and `/O2` | 134 of 228 |
| 2.0: `/O2` and `/Ox` | 223 of 228; the other five have jump tables and were not looked into |
| 2.0 `/O1` and 1.10 `/Oxs` | 111 of 207 |

So 2.0 and 2.1 are one target, 4.0 is that target with a few switches of its own, and 1.10 is another compiler.

### Where 4.0 differs, by kind

Of the 806 functions that both compilers are recorded for, 76 are not the same in 2.0 and 4.0. Our code follows 2.0. The kinds are sorted by the look of the code, and no rule of them is in the generators.

| What 4.0 does | Functions where ours is 2.0's | Where ours is neither |
|---|---|---|
| `/O1`: a parameter stays on the stack and is compared, pushed or changed there; more functions have a frame by EBP; `and`, `or` and `inc` on a global in place | 16 | 6 |
| `/O2`: the register is cleared before a byte or a word is loaded into it, and the address is in another one: `xor eax,eax; mov ecx,[p]; mov al,[ecx]`, not `mov eax,[p]; mov al,[eax]; and eax,255` | 8 | 7 |
| `/O1`: the same choice of another register before `movzx` | 4 | 2 |
| A test for the Pentium's faulty division around `fdiv` | 2 | 0 |
| Order of operands, registers in another order, a zero kept in a register for two stores, `shld` for a shift of 8 bytes by a number, others | 10 | 15 |

In six more functions ours is 4.0's.
