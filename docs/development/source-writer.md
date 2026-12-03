[Documentation](../README.md) / Development

# The source writer

One writer turns a console program back into source, for every console. A platform is a description in a JSON file; the writer reads it
and writes the program through the **shape** the description names. This page is for people who add or change a console's source.

## At a glance

| Question | Answer |
|---|---|
| What reads a description? | `console_writer::reconstruct`, in `source/console_writer.{hpp,cpp}` |
| Where is a description? | `config/platforms/<name>.json`: 46 files (45 lanes and the Neo Geo's sound program) |
| How many shapes? | Seven: `z80-block`, `banked`, `cart6502`, `segmented`, `vectored`, `flat`, `executable` |
| What stays code? | The loaders, a few rules that are the hardware's own, and the non-console writers |
| What proves it? | A synthetic image per platform, golden files, and real homebrew rebuilt byte for byte |

**Jump to:** [How it works](#how-it-works) · [The shapes](#the-shapes) · [What a description says](#what-a-description-says) ·
[What stays code](#what-stays-code) · [Adding or moving a platform](#adding-or-moving-a-platform) · [How it is proved](#how-it-is-proved) ·
[Status](#status)

## How it works

Every console writer reads its code through the one disassembler and builds through the one assembler, in the platform's period
dialect (`config/dialects/*.json`: RGBDS, WLA-DX, ca65, dasm, vasm, GNU as ...). It takes its hardware names from the knowledge base
(`config/knowledge/<platform>/registers.json`).

What differs per console is not code but a description:

- What the file is, where code starts, and the head comment.
- The header's fields and the vectors.
- Which hardware tables apply, the banks and how each is introduced.
- The build recipe.

```cpp
image_writer::Written r = console_writer::reconstruct("coleco", "game.col", "out");
// r.source   out/game.asm, in the platform's dialect
// r.same     the source, built again, is the program byte for byte
```

`reconstruct` reads `config/platforms/<platform>.json`, asks the platform's **loader** for the program (its image, its origin, its entry
points and the named values of its header) and writes it through the shape. The writer is `source/console_writer.{hpp,cpp}`.

A shape or a processor that needs code of its own has a file `source/console_<name>.cpp`:

| File | What it holds |
|---|---|
| `console_writer.cpp` | The description reader, the head templates, the `z80-block` shape (over `source/z80_writer`) |
| `console_banked.cpp`, `console_cart6502.cpp`, `console_segmented.cpp`, `console_vectored.cpp` | The shapes of the same names |
| `console_pce.cpp`, `console_snes.cpp` | Flow that needs state (bank mapping, register widths), given to `segmented` as a `SegmentCode` |
| `console_mips.cpp`, `console_arm.cpp`, `console_v810.cpp`, `console_risc.hpp` | The `vectored` shape's RISC processors |
| `console_executable.cpp` and the container files (below) | The `executable` shape and its containers |
| `console_flat8.cpp`, `console_tlcs900.cpp`, `console_m6809.cpp`, `console_cp1610.cpp`, `console_v30.cpp` | The `flat` shape's processors |
| `console_platforms.cpp` | Every platform's loader, and the table `kLoaders` |

- **RISC processors:** delay slots, `%hi`/`%lo` pairs, ARM and Thumb states, literal pools; `console_risc.hpp` holds the data rows and header
  fields they share.
- **Container files:** `console_ps3`, `gekko`, `vita`, `n3ds`, `switch`, `nds`, `segacd`, `sega32x`, `threedo`, `cdi`, `orbis`, `xboxone`.
  `mips-elf` and `sh2` are `source/mips_elf_writer` and `source/sh2_writer`.

The shared machinery is `image_writer`'s `CodeModel` and `Listing`. A processor reaches a shape through `z80_source`,
`described_source` (with a `processors::Processor`), `m6502_source` or `risc_source`. The CPU is not the shape.

## The shapes

A shape is one way a program sits in memory, shared by every platform that sits that way.

| Shape | How the image lies | Platforms |
|---|---|---|
| `z80-block` | One block at one address, flow from the entries | ZX Spectrum, MSX, ColecoVision, Amstrad CPC, the Neo Geo's sound CPU |
| `banked` | Fixed-size banks, the first N mapped at power-on, a header range that is data, vectors at fixed places | Game Boy, Master System, Game Gear, SG-1000 |
| `cart6502` | A 6502 cartridge's banks, each seen in a window; its last bytes data; the chips' read and write names | Atari 2600, 5200, 7800 |
| `segmented` | The file cut into pieces, each a ca65 segment in an ld65 memory area: code linked where it is seen, the rest bytes by role | NES, Atari Lynx, PC Engine, Super Nintendo |
| `vectored` | An image with a vector table or entry header, its pieces each at an `.org` | Genesis (and the 32X's 68000 side), Jaguar, Neo Geo, PlayStation, Nintendo 64, Game Boy Advance, Virtual Boy |
| `flat` | A cartridge ROM written whole by its processor's engine (`flat.cpu`) | Odyssey 2, Channel F, Neo Geo Pocket, Vectrex, Intellivision, WonderSwan |
| `executable` | A loader-format executable (ELF, 3DSX, NSO, SELF, DOL, PE, a boot program) with sections, written by its container's engine | PS2, PSP, PS3, PS4, PS5, Vita, 3DS, DS, Switch, GameCube, Wii, Wii U, Xbox One, Saturn, Dreamcast, Sega CD, 32X, 3DO, CD-i |

## What a description says

Every description has `platform` (the knowledge base's name), `title`, `description`, `shape`, a `machine` section for
[the platform's descriptor](adding-a-platform.md#the-platform-description), `dialect`, `head`, and the section of its shape. The
ColecoVision's, abridged:

```json
{
  "platform": "coleco",
  "title": "ColecoVision",
  "shape": "z80-block",
  "dialect": "sjasmplus",
  "ports": "ports",
  "fixed": "bios",
  "head": [
    "ColecoVision cartridge {file}; {kb} KB at $8000; {title_screen?$AA55: the BIOS shows its title screen first|$55AA: the game starts at once}",
    {"line": "title: {title}", "when": "title"}
  ]
}
```

`ports` names the knowledge section for IN and OUT ports; `fixed` the table of fixed addresses outside the image (BIOS entry points,
system RAM).

A head line is a template:

- `{name}` is a value; `{name:04X}` is a number in `std::format`'s spec.
- `{name?yes|no}` is a choice on whether the value is set (non-zero, non-empty), the branches being templates too.
- A line object may say `when` (written only when that value is set) or `each` (once per element of a list, the element as `{it}`).
- The writer gives every program `file`, `stem`, `size`, `kb` and `origin`; the loader gives the header's values by name.

What each shape adds, in its own section of the file (`banked`, `cart`, `segmented`, `vectored`, `executable`, `flat`); the structs are
in `source/console_writer.hpp`.

### banked

- `cpu`, `assembler`, `bank_size`, `slots` (where each bank is seen), `power_on`.
- `bank_blocks` (the dialect blocks that open a bank), `header_fields` (`{at, size, what}`, written as data rows with names).
- `vectors` (a function at a vector is named for it), `data` ranges, `data_floor` (below it an operand is not a data pointer),
  `no_data_labels`.
- Hardware tables (`{section, digits, as: port|constant}`), and `variants` for a system that differs (the Game Gear's ports, the SG-1000's
  missing mapper).

### cart (the 6502 cartridges)

- `ext`, `prologue`, `bank_block`, `part`.
- `tail` and `tail_lines` (the vectors), `chips` (read and write names).

### segmented

- `cpu`, `assembler`, `built` (the rebuilt file's name, a template), `registers`, `data_floor`, `tail`.
- `roles`: what the loader's pieces become (`rows`, `row` or `incbin`).
- The loader cuts the file into pieces (segment, memory area, role, offset, size, the address it is linked at) and says which image offset
  each address shows, so an instruction or a label is written only in the piece the address shows.
- Where flow keeps state, the loader gives a `SegmentCode`:
  - **PC Engine:** it follows the mapping registers (`LDA #n` / `TAM`) and links each bank at the page it was first found mapped at.
  - **Super Nintendo:** it follows the register widths and emulation mode (`REP`, `SEP`, `CLC; XCE`) and writes `.a16` / `.i8` where the
    assembler's widths change.

### vectored

- `cpu` (`m68k`, `mips`, `r4300`, `arm`, `v810`), `immediate_floor`, `org_digits`, `vector_names`, `vectors_plain`.
- Header `fields`: `{at, size, what, as, when}`, with `as` one of `ascii`, `text`, `number`, `rows`, `byte_rows`, `long`, `pointer`, `word`,
  `address`, `bytes`, `byte`, `padded`, `comment`, `zeros`, `items`.
- For MIPS: `endian`, `prologue`, `bare_region`, `other_suffix`, `variables` and `built_what`.
- The loader gives the pieces (each with or without an `.org`), the code ranges and the entries by name. Where the file is not the
  assembled image (a Jaguar COFF), it also says how the image is put back.

### executable

- `container` (the engine), `cpu`, `variant`, `description` (a template), `extension`.
- `views` (a mask or an offset to a physical address), `ram` ranges, `registers` (the knowledge section), `built`, `prologue`, `fields`.
- `chip_registers` and `sh4` for the SuperH containers.
- The loader gives the program in `Loaded::contained` (`std::any`; `console_shapes.hpp`, `contained_as<T>`).

### flat

- `flat.cpu` names the processor's engine, with `built` the rebuilt file's name.

## What stays code

- **The loaders.** Reading a file is the format's job (`formats/<x>`); the loader says only which bytes are the image, where it sits,
  the entry points and the header's values. A dozen lines each, in `console_platforms.cpp`.
- **A rule that is really the hardware's** and appears once (the SG-1000 has no memory control port; a Game Boy write into ROM space goes
  to the bank controller) is a named rule the shape offers and a description switches on, not a branch on the platform's name.
- **DOS, drivers, NE, LE, PE, x64, Java and the class writers** are not console writers and keep their code (`dos_writer`,
  `driver_writer`, `ne_writer`, `le_writer`, `pe_writer`, `pe64_writer`, `x64_writer`, `java_writer`, `classes_writer`).

## Adding or moving a platform

To add a console whose program sits like one already written, write `config/platforms/<name>.json`, the loader, and the lane
([Adding a platform](adding-a-platform.md)); no writer code is needed.

To add a new shape or container, add `source/console_<name>.cpp` and the line that dispatches to it in `console_writer.cpp` (shapes) or
`console_executable.cpp` (containers). Keep it over `image_writer`'s `CodeModel` and `Listing` so the processor stays a parameter.

To move an old per-console writer into a description:

1. Keep the old writer's output on every sample (its tests' programs and the homebrew samples).
2. Write the description and loader, and run the same samples through `console_writer::reconstruct`.
3. The source, the functions and the rebuilt bytes must come out byte for byte the same. The area's tests (`source.console_writer.*`,
   `source.writers.homebrew.*`, `engine.machine_<x>`) must pass.
4. Then delete the old writer; its callers call `console_writer::reconstruct`, and its tests become `console_writer_<name>_test.cpp`.

## How it is proved

- Each platform has `source/console_writer_<name>_test.cpp`: a synthetic image written back as source that builds the same bytes
  (`r.same`), with the text it must contain.
- Some platforms have a golden file read through for correctness (`source/testdata/writers/gb.golden.asm`, `genesis.golden.asm`,
  `neogeo.golden.asm`).
- `source.writers.homebrew.*` and the per-console homebrew tests (`engine.machine_<x>.homebrew`) write real programs and rebuild them;
  the rebuild must be the original. They need the samples in [Tested software](../guides/tested-software.md) and skip a program that is
  not on the machine (set `CB_HOMEBREW_SAMPLES` to the samples' folder).
- A shape moved from an old writer was proved byte-identical on every homebrew program of its consoles (for example 5 PC Engine and 67
  Super Nintendo programs, 58 PlayStation and 79 Nintendo 64, 41 Game Boy Advance, 48 dumps for the last twelve platforms).

## Status

All console platforms are described: 46 files in `config/platforms/` (45 lanes and the Neo Geo's sound program), written through the
seven shapes. The move from one writer per console (56 files, about 18,000 lines) to the description was finished 2026-11-28: the old
writers are deleted and every console writer runs through `console_writer::reconstruct`. Open points:

- The Atari 5200 writes its source in the neutral text and says it in DASM at the end (`whole`); the 2600 says each line as it goes.
  The two differ (data rows break differently around strings), so `whole` stays a description field until one way is chosen.
- A third party cannot add a shape without editing `console_writer.cpp`.
- The writers' known limits are the platforms' limits ([Platforms](../guides/platforms.md)).
