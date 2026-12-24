[Documentation](../README.md) / Development

# Adding a platform

How a platform plugs into CodeBreaker: the pieces it provides, how a file finds its lane, how its source is written, the tests and a
checklist. Platforms are built into CodeBreaker; they are not loaded as plug-ins (format drivers are: see [RULES](../../RULES.md)).

**Jump to:** [Lanes](#lanes) · [The pieces](#the-pieces-of-a-machine-platform) · [Finding a lane](#how-a-file-finds-its-lane) ·
[Registration](#the-registration-object) · [Platform description](#the-platform-description) · [The source writer](#the-source-writer) ·
[The judge](#what-the-lane-says-to-the-judge) · [Example](#worked-example-the-channel-f) · [Tests](#tests) · [Checklist](#checklist) · [Limits](#limits)

## Where files are

Paths below are written by area, as an `#include` writes them. An area's folder is a component:

| Area | Component | Area | Component |
|---|---|---|---|
| `formats/`, `platforms/` | `drivers/Formats*` | `source/` | `subsystems/Source` |
| `emulate/` | `subsystems/Emulator` | `engine/` | `subsystems/Engine` |
| `decompile/` | `subsystems/Decompiler*` | `verify/` | `subsystems/Verify` |

Headers are in the component's `include/`, sources in `src/`, tests in `tests/`. `config/` paths are as written.

## Lanes

A **lane** is the path one kind of program takes from its file to judged source: the program is written back as source, rebuilt, and each
function is run beside the original's. There are two kinds:

- **Machine lanes**, for cartridges, discs, snapshots and tapes written back as assembly. One shared class, `verify::lanes::ImageLane`
  (`verify/lanes/image_lane.hpp`), is the lane; a platform gives it a *spec*. There are 45. This is the path for a new console or home
  computer.
- **Bespoke lanes** (`pe`, `ne`, `le`, `powerpc`, `dos`, `java`, `win64`): each is its own `verify::lanes::Kind` subclass, wired in
  `engine/lane_kit*.cpp` with its compilers, decompiler and tools. A new compiled-language platform writes a `Kind`; it is not a
  registration.

Every lane meets `verify/lanes/kind.hpp`: `name()`, `profile(path)`, `prepare(path, work)`, and `build(prepared, path, work)`, which
returns `Built{items, judge, missing}`. `judge(name)` must be safe to call from several threads.

## The pieces of a machine platform

| Piece | Where | What it is |
|---|---|---|
| File reader | `formats/<name>.{hpp,cpp}` | `probe(path)`, `parse(ByteView)`, `read(path)`: the image the CPU sees at power-on. Optionally `config/formats/<name>.fmt` ([format readers](format-readers.md)) |
| Processor description | `decompile/engine/languages/` | SLEIGH: `src/<cpu>/<cpu>.slaspec` with `.ldefs`, `.pspec`, `.cspec`, `.sla`. The one source of how instructions read, assemble and run ([decompiler fork](../design/decompiler-fork.md)) |
| Processor row | `source/processors.cpp` | Name, aliases, description, whether code continues after halting instructions. `disassemble` and `assemble` work from the row |
| Flow table | `decompile/<cpu>.{hpp,cpp}` | `decode`, `text`, `assemble` and each instruction's flow (`Next`, `Branch`, `Jump`, `Call`, `Return`, `Indirect`) |
| Dialect | `config/dialects/<dialect>.json` | The period assembler's syntax as data (RGBDS, WLA-DX, ca65, dasm, GNU as ...) |
| Knowledge | `config/knowledge/<platform>/registers.json` | The hardware's names: registers, ports, BIOS entry points |
| Machine model | `emulate/<cpu>.{hpp,cpp}`, `emulate/cpu/pcode_cpu_<cpu>.{hpp,cpp}` | A `Bus` with logged device ranges, `RunOptions`, `RunResult`, and the adapter to the p-code emulator |
| Platform description | `config/platforms/<name>.json` | What the platform is and how its source is written |
| Loader | `source/console_platforms.cpp` (`kLoaders`) | File to `Loaded`: bytes, where they sit, entry points, header values |
| Lane | `engine/machine_<name>.{hpp,cpp}` | The `ImageLaneSpec` and `register_<name>_lane()` |
| The list | `engine/lane_list.cpp` | One include and one call |

`cmake/Build.cmake` globs each area, so a new file in an existing area needs no CMake edit.

`formats/code_scan.hpp` finds function starts without running anything: the format knows the vectors and address layout (`CodeSpace`), the
caller supplies a `formats::Decoder`, and `find_functions` follows the code.

> [!NOTE]
> A `probe` must say false, never throw, for a file that is not the format.

## How a file finds its lane

Every step is deterministic.

- **`codebreaker corpus reach <path>`:** `Registry::identify` tries the platforms in `kOrder` (Java, Xbox 360, original Xbox, the machines
  in lane-list order, 32-bit Windows, 16-bit Windows, drivers, DOS). The first probe that takes the file wins; a file none takes is
  "unknown". With `--judge` each program picked is measured by a process of its own, stopped after `--timeout`.
- **`codebreaker check <file>`** (also `convert`): `LaneKit` asks for the kind of file (PE, NE, LE and DOS by the corpus's lane, a PE of
  x86-64 being `win64` and a PowerPC one `powerpc`; Java; otherwise each registered lane's probe in list order). The lane `prepare`s the
  source, `build`s it and `judge`s each function, and the verdicts go to the function store.

Judging also runs in worker processes (`engine/lane_kit_workers.cpp`), which find a lane by name in their own `LaneKit`. So every entry
point calls `register_all_lanes()`, which is idempotent.

## The registration object

A lane is one `LaneRegistration` (`engine/lane_registry.hpp`), defined in the lane's own file:

```cpp
void register_chf_lane() {                                                  // engine/machine_chf.cpp
    register_lane({
        .name = "chf",                                                      // results are filed under it
        .platform = [] { return platforms::described("chf"); },             // the descriptor
        .probe = [](const std::filesystem::path& p) { return formats::chf::probe(p); },
        .make_spec = chf_lane_spec,                                         // what ImageLane runs
        .detectors = {{.priority = 330, .detect = formats::detect::info_chf}},
    });
}
```

| Field | Meaning |
|---|---|
| `name` | Lower-case letters and digits, unique: the platform's `name` and `lane`, and the lane's kind |
| `platform` | Makes the `platforms::Platform` |
| `probe` | True for a file of the platform; false for any other, unreadable or damaged file |
| `make_spec` | The `ImageLaneSpec`; empty only for the ten machines the lane kit builds itself |
| `detectors` | What `codebreaker inspect` prints for the files. Lower `priority` is tried first (existing lanes hold 10 to 410; default 1000) |
| `program_extensions` | Extensions `reach` takes for programs inside a container (`".gba"`), lower case with the dot |

`engine/lane_list.cpp` calls each `register_<name>_lane` once, in the order the platforms are tried; put a lane after the ones whose files it
must not take. The list is explicit on purpose: the linker would drop a self-registering object file that nothing else refers to.

The registry feeds everything else: the platform registry (`reach`, the MCP server), `formats::detect::identify` (`inspect`), the machine
lane table (`engine/machine_lanes.hpp`), `reach`'s program extensions, and the verifier profiles. No other list needs the lane's name.

A detector is a function `std::optional<std::vector<Detected>>(const DetectInput&)` (`formats/detect.hpp`), returning `nullopt` for a file
that is not the lane's. It may answer for a format its lane shares with another (the PlayStation 2's covers the PSP's ELF).

## The platform description

A `platforms::Platform` (`platforms/package.hpp`) is data, costs nothing and names no function of another area (the layers that own the
work key their own tables on `Id`). Every registered machine is `Id::Machine` and is told apart by `name`.

| Field | Meaning |
|---|---|
| `name`, `title`, `family` | What results are filed under; names for people and `reach` |
| `source`, `lane`, `steps` | What functions come back as; the lane that judges them; the engine's steps |
| `cpu` | SLEIGH language id, bits, endianness, decoder, the registers a run starts from and is compared on, stack pointer |
| `loader` | Container name and what the stages read |
| `convention` | How a function is called: arguments, order, who pops, result and preserved registers |
| `emulator`, `compiler` | Which engine runs the code; the source's language and whose tools rebuild it |
| `recognise` | The probe, set for registered machines |

A machine is described in one file, `config/platforms/<name>.json`. `platforms::described(name)` reads its `title` and `machine` section and
makes a descriptor with assembly source, a caller-pops register convention and CodeBreaker's own interpreter. The rest of the file is read
by the source writer. The Channel F's:

```json
{
  "platform": "chf",
  "title": "Fairchild Channel F",
  "machine": {
    "family": "F8",
    "container": "cartridge (.chf, or .bin starting $55 $2B; at $0800)",
    "cpu": { "language": "F8:BE:16:default", "bits": 8, "endian": "big", "decoder": "f8",
             "registers": ["A", "W", "ISAR", "DC0", "DC1", "R0", "..."], "stack": "ISAR" },
    "results": ["A", "W", "ISAR", "DC0", "DC1", "R0", "..."],
    "toolchain": "CodeBreaker's own assembler (F8 syntax)"
  },
  "shape": "flat",
  "dialect": "asmf8",
  "fixed": "bios",
  "head": ["{stem}.asm -- written by CodeBreaker from {file}", "Channel F cartridge, {size} bytes at $0800 (the F8's memory)", ""],
  "flat": { "cpu": "f8", "built": "{stem}.built{ext}" }
}
```

`decoder` is one of `OwnDecoder`'s names (`z80`, `sm83`, `m6502`, `m68k`, `mips`, `arm`, `huc6280`, `w65816`, `sh2`, `sh4`, `m6809`,
`v810`, `cp1610`, `i8048`, `f8`, `tlcs900`, `a64`, `jar`, `powerpc`). A descriptor that needs more than the data holds is written in C++
(for example `platforms/wonderswan.cpp` or `ps4.cpp`).

## The source writer

One writer turns every console program back into assembly: `source::console_writer::reconstruct("<platform>", module, out)` reads the
description, asks the platform's **loader** for the program and writes it through the **shape** the description names. It reads code through
the one disassembler, builds through the one assembler in the platform's dialect, and takes hardware names from the knowledge base. The
result (`image_writer::Written`) says whether the source builds back the original byte for byte (`same`). A platform that sits in memory
like one already written needs no writer code.

There are 46 description files: the 45 lanes and the Neo Geo's sound program.

### The shapes

| Shape | How the image lies | Platforms |
|---|---|---|
| `z80-block` | One block at one address, flow from the entries | ZX Spectrum, MSX, ColecoVision, Amstrad CPC, the Neo Geo's sound CPU |
| `banked` | Fixed-size banks, a header range that is data, vectors at fixed places | Game Boy, Master System, Game Gear, SG-1000 |
| `cart6502` | A 6502 cartridge's banks, each seen in a window | Atari 2600, 5200, 7800 |
| `segmented` | The file cut into pieces, each a ca65 segment in an ld65 memory area | NES, Atari Lynx, PC Engine, Super Nintendo |
| `vectored` | A vector table or entry header, pieces each at an `.org` | Genesis (and the 32X's 68000 side), Jaguar, Neo Geo, PlayStation, Nintendo 64, Game Boy Advance, Virtual Boy |
| `flat` | A cartridge ROM written whole by its processor's engine (`flat.cpu`) | Odyssey 2, Channel F, Neo Geo Pocket, Vectrex, Intellivision, WonderSwan |
| `executable` | A loader-format executable with sections, written by its container's engine | PS2, PSP, PS3, PS4, PS5, Vita, 3DS, DS, Switch, GameCube, Wii, Wii U, Xbox One, Saturn, Dreamcast, Sega CD, 32X, 3DO, CD-i |

The shapes and engines are `source/console_<name>.cpp` (the reader of descriptions and `z80-block` are in `console_writer.cpp`; loaders in
`console_platforms.cpp`). The shared machinery is `source/image_writer.hpp`: a `CodeModel<Insn>` says how to decode and where flow goes, a
`Listing<Insn>` how a stretch is written; then `walk`, `name_functions`, `make_labels`, `emit`, `finish` and `assembled`. Code is what flow
reaches; everything else is data. The processor is a parameter, not part of the shape.

### What a description says

Every description has `platform` (the knowledge base's name), `title`, `description`, `shape`, `machine`, `dialect`, `head`, and its shape's
section. `ports` names the knowledge section for I/O ports; `fixed` the table of addresses outside the image (BIOS entries, system RAM).

A head line is a template: `{name}` is a value, `{name:04X}` a number in `std::format`'s spec, `{name?yes|no}` a choice on whether the value
is set. A line object may say `when` (only if that value is set) or `each` (once per list element, `{it}`). Every program gets `file`,
`stem`, `size`, `kb` and `origin`; the loader gives the header's values by name.

The fields of each shape's section (the structs are in `source/console_writer.hpp`):

| Section | Fields |
|---|---|
| `banked` | `cpu`, `assembler`, `bank_size`, `slots`, `power_on`, `bank_blocks`, `header_fields` (`{at, size, what}`), `vectors`, `data`, `data_floor`, `no_data_labels`, hardware tables, `variants` |
| `cart` (6502) | `ext`, `prologue`, `bank_block`, `part`, `tail`, `tail_lines` (the vectors), `chips` (read and write names) |
| `segmented` | `cpu`, `assembler`, `built`, `registers`, `data_floor`, `tail`, `roles` (`rows`, `row` or `incbin`) |
| `vectored` | `cpu` (`m68k`, `mips`, `r4300`, `arm`, `v810`), `immediate_floor`, `org_digits`, `vector_names`, `vectors_plain`, header `fields` (`{at, size, what, as, when}`); for MIPS `endian`, `prologue`, `bare_region`, `other_suffix`, `variables`, `built_what` |
| `executable` | `container`, `cpu`, `variant`, `description`, `extension`, `views`, `ram`, `registers`, `built`, `prologue`, `fields`; `chip_registers` and `sh4` for SuperH |
| `flat` | `cpu`, `built` |

A `segmented` loader cuts the file into pieces and says which image offset each address shows. Where flow keeps state it also gives a
`SegmentCode`: the PC Engine's follows the mapping registers (`TAM`), the Super Nintendo's the register widths and emulation mode, writing
`.a16` / `.i8` where the widths change. An `executable` loader gives its program in `Loaded::contained` (`contained_as<T>`).

### What stays code

- The loaders (a dozen lines each). Reading a file is the format's job; the loader says which bytes are the image, where it sits, the entry
  points and the header's values.
- A rule that is really the hardware's and appears once (the SG-1000 has no memory control port): a named rule the shape offers and a
  description switches on, never a branch on the platform's name.
- DOS, drivers, NE, LE, PE, x64, Java and class writers are not console writers.

A new shape or container is a new `source/console_<name>.cpp` and a dispatch line in `console_writer.cpp` or `console_executable.cpp`.

## What the lane says to the judge

An `ImageLaneSpec` (`verify/lanes/image_lane.hpp`):

| Field | Meaning |
|---|---|
| `kind` | The name results are filed under |
| `rev` | Bump it when what a verdict depends on changes; it is in the profile digest, and `reach --again` re-measures |
| `states` | Where runs start: register values plus `fill`, a RAM seed. At least three, one all zero, with different seeds |
| `effects(subject, entry, state)` | Load, run the function at `entry`, return what it showed |
| `what` | A name for each place in the effects, so a divergence says which |
| `start(state)` | The state as a verdict's detail says it |
| `writer` | Normally one call to `console_writer::reconstruct` |
| `subjects` | Optional: the two programs `effects` runs (default: original and built) |
| `key_digits` | Hex digits of an address in the store's keys (default 4) |

A byte-identical rebuild makes every function Equivalent. Otherwise each function runs in both programs from every state, and the first
differing place makes it Divergent. So a machine is, to the judge, which memory is compared, which hardware answers and which accesses are
logged: **an `effects` that does not show a place cannot catch a difference there.**

## Worked example: the Channel F

The Fairchild Channel F (F8 CPU, cartridge at $0800, no header) is the smallest lane. It reuses the `flat` engine (`console_flat8.cpp`, also
the Odyssey 2's). Its own files are the processor description, `decompile/f8`, `formats/chf` (with `bios()`, the BIOS routines by
address), `emulate/f8` and its adapter, `config/dialects/asmf8.json`, `config/knowledge/chf/registers.json`,
`config/platforms/chf.json`, `engine/machine_chf` and their tests. The three shared files it edits are the processor table (only for a new
processor), the loader table and the lane list.

For `codebreaker check game.chf`: the lane probes pick `chf`; `prepare` writes the source (flow starts at the cartridge's first byte, a DCI
constant pointing into the cartridge becomes a label, BIOS routines are named); `build` records whether the bytes are the original; `judge`
says identical or runs both with `chf_effects`, which models:

- cartridge ROM at $0800 (writes dropped), 2 KB cartridge RAM at $2800;
- BIOS at $0000 to $07FF as stubs (every byte a POP, so a `PI` into it returns), each entry noted by name;
- every port access logged, ports reading $FF (no key down);
- compared: how it ended, A, W, ISAR, DC0, DC1, scratchpad, cartridge RAM, port accesses in order, BIOS entries.

Cases other lanes met: ARM and Thumb carry the state in an address's lowest bit; the 65816's instruction length depends on flags, so a memo
of state is kept beside the walk; the Nintendo DS and 32X hold several programs in one file; a big-endian machine on a little-endian
emulator works on the image with each word reversed (the 3DO).

## Tests

`CB_TEST("area.module.case", ...)` in a `<name>_test.cpp` in the component's `tests/`; all are linked into `cb_tests`, so a new file needs no
CMake edit.

```powershell
.\Build.cmd msvc Release cb_tests
build\msvc\Migrated\bin\Release\cb_tests.exe --filter engine.machine_chf
```

A new lane has what the Channel F has:

- `formats.chf.*`: a synthetic image, so it runs without ROMs.
- `decompile.f8.*` and the processor's emulator tests.
- `platforms.chf.descriptor`.
- `source.console_writer.chf.*`: a cartridge comes back as source that builds the same file; edited source builds a different one.
- `engine.machine_chf.*`: the lane takes its files; a cartridge comes back identical and an edited function diverges.

`subsystems/Engine/tests/lane_registry_test.cpp` checks every listed lane (names unique and well formed, platform matching, a probe, a
complete spec, order kept), so adding a lane edits no test list. `subsystems/Verify/tests/lanes/image_lane_test.cpp` tests `ImageLane` with a
fake machine and is the cheapest model of a lane test.

Work expected values out from the processor's manual, not from the code under test. Some platforms also have a golden file
(`subsystems/Source/tests/testdata/writers/`). Programs that are not in the repository are found with `cb::testing::local_input(...)`,
`beside_checkout(...)` or `CB_HOMEBREW_SAMPLES`; a test that lacks one is skipped. Record each in
[Tested software](../guides/tested-software.md).

## Checklist

1. **Processor.** If there is no row in `source/processors.cpp`, add the SLEIGH description, the row and the flow table with its test.
   Reuse the nearest existing processor first.
2. **File reader** (`formats/<name>`), tested with an image built in the test.
3. **Hardware names** and, for a new period assembler, the **dialect**.
4. **Machine model** (`emulate/<cpu>` and its adapter) if the processor has none, with its test.
5. **Description** `config/platforms/<name>.json`: `machine`, `shape` and its section, `dialect`, `head`.
6. **Loader** and its line in `kLoaders`. A platform no shape fits needs a new shape or container engine.
7. **Lane** `engine/machine_<name>`: the spec, a detector if the format can be told from its bytes, `register_<name>_lane()`.
8. **The list:** include and call in `engine/lane_list.cpp`.
9. **Lane test:** a rebuild-identical case and an edited-function case, over an open-source program when one exists.
10. **Verify:** `cb_tests --filter` for each area, then `codebreaker inspect`, `corpus reach --judge` and `check` on a sample.
11. **Document:** add it to [Platforms](../guides/platforms.md) and each program tried to [Tested software](../guides/tested-software.md),
    with source and licence.

## Limits

- A third party's lane in another binary is not supported: the registration is `std::function`s and strings, so it would need the same
  compiler and runtime. A third party cannot add a shape without editing `console_writer.cpp`.
- Bespoke lanes are not registrations.
- The specs of the lane kit's first ten machines (NES, Master System, Game Boy, Genesis, PlayStation, Game Boy Advance, ZX Spectrum, MSX,
  ColecoVision, Amstrad CPC) stay in `engine/lane_kit_machines.cpp`.
- `reach`'s `--max-size` is one setting for all lanes.
- `gap_of` in `subsystems/Verify.Coverage/src/reach.cpp` still names some platforms that have lanes (PlayStation, Nintendo 64, Game Boy
  Advance, DS, Super Nintendo) as gaps; it matters only for a file no platform's probe takes.
- The Atari 5200 writes its source in a neutral text and converts it to DASM at the end (`whole`); the 2600 writes each line as it goes.
  Data rows break differently around strings, so both stay.
- The writers' limits are the platforms' limits ([Platforms](../guides/platforms.md)).
