[Documentation](../README.md) / Development

# Adding a platform

How a platform plugs into CodeBreaker: the pieces it provides, how a file finds its lane, the one registration object, a worked example
(the Fairchild Channel F), the tests, and a checklist. Paths name the area and file, as an `#include` does: `formats/chf.hpp` is
in `drivers/`, and [the map](../MIGRATION.md) says which component holds each area. Paths that start with `config/` or `docs/` are as written.

## At a glance

| Question | Answer |
|---|---|
| What is a lane? | The path one kind of program takes from its file to judged source |
| Which kinds exist? | Machine lanes (45 platforms today, a spec for the shared `ImageLane`) and bespoke lanes (a `Kind` subclass) |
| What does a new console write? | A file reader, a processor description if the CPU is new, a machine model, a platform description and a lane |
| What does it edit in shared files? | The loader table, the lane list, and the processor table only for a new processor |
| What does it prove? | A rebuild-identical case and an edited-function case, over an open-source program when one exists |

**Jump to:** [The pieces of a machine platform](#the-pieces-of-a-machine-platform) · [How a file finds its lane](#how-a-file-finds-its-lane) ·
[The registration object](#the-registration-object) · [The platform description](#the-platform-description) ·
[Worked example: the Channel F](#worked-example-the-channel-f) · [Tests](#tests) · [Checklist](#checklist) · [Limits](#limits)

## Terms and the two kinds of lane

A **platform** is what a program was made for. A **lane** is the path one kind of program takes from its file to judged source: the
program is written back as source, rebuilt, and each function is run beside the original's. Two kinds exist, and the difference decides
how much a new platform has to write.

- **Machine lanes** are for programs written in assembly, which come back as assembly: cartridges, discs, snapshots, tapes. One shared
  class, `verify::lanes::ImageLane` (`verify/lanes/image_lane.hpp`), is the lane; a platform gives it a *spec*.
  - Forty-five platforms are machine lanes today.
  - This is the path for a new console or home computer, and most of this page is about it.
- **Bespoke lanes** (`pe`, `ne`, `le`, `powerpc`, `dos`, `java`, `win64`) are each their own `verify::lanes::Kind` subclass
  (`verify/lanes/win32.hpp`, `win16.hpp`, `driver.hpp`, `powerpc.hpp`, `dos.hpp`, `java.hpp`, `win64.hpp`).
  - They are wired in `engine/lane_kit*.cpp` with compilers, the decompiler and tools.
  - A new compiled-language platform writes a `Kind`. They are not registrations.

Every lane meets the contract in `verify/lanes/kind.hpp`:

- `name()`, `profile(path)`, `prepare(path, work)`.
- `build(prepared, path, work)` returning `Built{items, judge, missing}`, with `judge(name)` safe to call from several threads.

`Written` is what a platform's `Writer` returns: the source file, the function addresses and names, whether it linked, the build's notes,
whether the built program is the original (`same`), and the built file.

## The pieces of a machine platform

| Piece | Where | What it is |
|---|---|---|
| File reader | `formats/<name>.{hpp,cpp}` | `probe(path)`, `parse(ByteView)`, `read(path)`: the image the CPU sees at power-on |
| Processor description | `decompile/engine/languages/` | The SLEIGH description: `src/<cpu>/<cpu>.slaspec`, with `<cpu>.ldefs`, `.pspec`, `.cspec` and the compiled `.sla` |
| Processor row | `source/processors.cpp` | One row: name and aliases, description, whether code continues after halting instructions |
| Flow table | `decompile/<cpu>.{hpp,cpp}` | `decode`, `text`, `assemble` and the flow of each instruction (`Next`, `Branch`, `Jump`, `Call`, `Return`, `Indirect`) |
| Dialect | `config/dialects/<dialect>.json` | The period assembler's syntax as data: how a number, a directive, a label and a block are written |
| Knowledge | `config/knowledge/<platform>/registers.json` | The hardware's own names: registers, ports, BIOS entry points |
| Machine model | `emulate/<cpu>.{hpp,cpp}`, `emulate/cpu/pcode_cpu_<cpu>.{hpp,cpp}` | A `Bus` with logged device ranges, `RunOptions`, `RunResult`, and the p-code adapter |
| Platform description | `config/platforms/<name>.json` | What the platform is, and how its source is written, as data (below) |
| Loader | `source/console_platforms.cpp` | A function from file to `Loaded`: the bytes, where they sit, the entry points and the header's values |
| Lane | `engine/machine_<name>.{hpp,cpp}` | The `ImageLaneSpec` (starting states, `effects`) and `register_<name>_lane()` |
| The list | `engine/lane_list.cpp` | One include and one call |

Notes on the pieces:

- **File reader:** optionally add `config/formats/<name>.fmt`, a description of the layout and of how `info` tells the file.
- **Processor description:** it is the one source of how the CPU's instructions read, assemble and run. See
  [Decompiler fork](../design/decompiler-fork.md).
- **Processor row:** `codebreaker disassemble` and `assemble` are the same command for every row.
- **Flow table:** the writer and the function finder use it.
- **Dialect:** RGBDS, WLA-DX, ca65, dasm, GNU as and others. One printer and one parser read it.
- **Machine model:** the adapter runs the processor's description on the one p-code emulator (`emulate::pcode_cpu::run(bus, entry, options)`).
- **Loader:** a dozen lines.
- **Lane:** it is one `register_lane({...})`.

The writer itself is shared: `source/console_writer.{hpp,cpp}` reads the description and writes the program through the **shape** it
names, over `source/image_writer`'s `CodeModel` and `Listing`. A platform that sits in memory like one already written needs no writer
code; only a new shape or a new processor adds code. See [Source writer](source-writer.md).

The code lives in the area libraries `cb_formats`, `cb_platforms`, `cb_decompile`, `cb_build`, `cb_emulate`, `cb_source`, `cb_engine` and
`cb_verify`. `migration/Build.cmake` globs each area, so a new file in an existing area needs no CMake edit.

`source/image_writer.hpp` holds the machinery a writer shares:

- A `CodeModel<Insn>` says how to decode and where flow goes; a `Listing<Insn>` says how one stretch is written.
- Then `walk`, `name_functions`, `make_labels`, `emit`, `finish`, and `assembled`, which assembles and sets `same` when the bytes equal the
  original.

Code is what flow reaches; everything else is data.

`formats/code_scan.hpp` finds function starts without running anything. The format knows the vectors and the address layout
(`CodeSpace`), the caller supplies a `formats::Decoder` (a `std::function` giving a `DecodedInsn{size, flow, target}`), and
`find_functions` follows the code.

> [!NOTE]
> A `probe` must say false, never throw, for a file that is not the format (the platform registry also catches `IoError` and
> `FormatError`).

## How a file finds its lane

Every step is deterministic.

**`codebreaker corpus reach <path>`** (`coverage/reach.cpp`, `app/reach_command.cpp`):

1. `standard_registry()` calls `engine::register_all_lanes()`, adds the bespoke platforms' descriptors in a fixed order, then adds
   `engine::lane_platform(lane)` for every registered lane, in the order of `engine/lane_list.cpp`.
2. `Registry::identify(path)` tries the platforms in `kOrder` (Java, Xbox 360, original Xbox, the machines, 32-bit Windows, 16-bit
   Windows, drivers, DOS; the machines in list order).
   - The first platform whose probe takes the file is its platform. A file no platform takes is "unknown".
   - A platform with `lane.has_value()` has a lane.
3. With `--judge`, each program picked is checked by a process of its own, which runs `codebreaker measure <path>` (the same as `check`),
   stopped after `--timeout`. The tally comes from the function store.

**`codebreaker check <file>`** (also `convert`):

1. `LaneKit::add_lanes` adds every lane that can be made on this machine (the machine lanes need no external tools).
2. `LaneKit::reconstruct_services` supplies `kind_of_file`: the corpus's lane for PE, NE, LE and DOS files (a PE of x86-64 is `win64`, a
   PowerPC one `powerpc`); Java; otherwise `machine_of_file`, which asks each registered lane's probe in list order.
3. The lane is found by name; `prepare` writes the source, `build` assembles it, `judge` runs per function, and the verdicts go to
   the function store.

Judging also runs in worker processes (`engine/lane_kit_workers.cpp`): a worker makes its own `LaneKit` and finds a lane by name, so
the lane must be registered there too. `register_all_lanes()` is idempotent and every entry point calls it.

## The registration object

A lane is one `LaneRegistration` (`engine/lane_registry.hpp`), defined in the lane's own file, and the shared places iterate the
registry.

```cpp
void register_chf_lane() {                                                  // engine/machine_chf.cpp
    register_lane({
        .name = "chf",                                                      // results are filed under it; platform and lane share it
        .platform = [] { return platforms::described("chf"); },             // the descriptor
        .probe = [](const std::filesystem::path& p) { return formats::chf::probe(p); },   // is this file one of the lane's?
        .make_spec = chf_lane_spec,                                         // what ImageLane runs
        .detectors = {{.priority = 330, .detect = formats::detect::info_chf}},   // what `inspect` says of its files
    });
}
```

| Field | Meaning |
|---|---|
| `name` | lower-case letters and digits; unique; the platform's `name` and `lane`, and the lane's kind |
| `platform` | Makes the `platforms::Platform`: `platforms::described("<name>")`, or a function for a descriptor kept in C++ |
| `probe` | true for a file of the platform; false for any other, unreadable or damaged file |
| `make_spec` | the `ImageLaneSpec`; empty only for the ten machines the lane kit builds itself (`built_in_machine`) |
| `detectors` | what `codebreaker inspect` prints for the lane's files; `priority` lower is tried first (existing lanes hold 10 to 410; the default is 1000) |
| `program_extensions` | the extensions `reach` takes for programs found inside a container (`".gba"`), lower case with the dot |

`engine/lane_list.cpp` names each `register_<name>_lane` once, in the order the platforms are tried. The list is explicit on purpose: a
lane that registered itself from a static initialiser would be dropped, with its object file, by the linker of a static library that
nothing else refers to. Put a lane after the ones whose files it must not take.

What the registry fills, and who asks it:

| Place | Filled from | Asked by |
|---|---|---|
| platform registry (`platforms::Registry`) | `lane_platform(lane)`, with `recognise` set to the probe; kept in list order | `app/reach_command.cpp` (`reach`, the MCP server) |
| `formats::detect::identify` | `detectors`, in priority order | `inspect`, `reach` |
| machine lane table (`engine/machine_lanes.hpp`) | `make_spec` and the probe | `LaneKit::machine_lane`, `lane_named`, `add_lanes`, `machine_of_file` |
| `reach`'s program extensions | `program_extensions` | `coverage/reach.hpp` `Services` |
| verifier profiles, `written_as_assembly` | the name | `ui/mcp_standard.cpp`, `engine/pipeline_module.cpp` |

A detector is a function `std::optional<std::vector<Detected>>(const DetectInput&)` (`formats/detect.hpp`). `DetectInput` holds the
mapped file, its first 0x400 bytes, its size and its name; the helpers `one`, `name_ends_with` and `be32_or_zero` build the answer. It
returns `nullopt` for a file that is not the lane's. A detector may answer for a format its lane shares with another (the PlayStation
2's covers the PSP's ELF).

## The platform description

A `platforms::Platform` (`platforms/package.hpp`) is data: five records and a few names.

| Field | Meaning |
|---|---|
| `id` | the enum `Id { Java, Xbox360, Xbox, Machine, Win32, Win16, Vxd, Dos }`; every registered machine is `Id::Machine` and is told apart by name |
| `name` | what results are filed under in the function store ("pe" is 32-bit Windows, "ne" 16-bit, "le" drivers, "powerpc" Xbox 360, "gb") |
| `title`, `family` | for people and for `reach` ("Game Boy / Game Boy Color", "sm83") |
| `source`, `lane`, `steps` | what the functions come back as; the lane that judges it; the engine's steps |
| `cpu` | `Cpu`: SLEIGH language id, bits, endianness, decoder, the registers a run starts from and is compared on, the stack pointer |
| `loader` | `Loader`: the container name and what the stages read (`Readable::Itself`, `XexBasefile`, `XbeToPe`) |
| `convention` | `Convention`: how a function is called: argument count and word size, order, who pops, result registers, preserved registers |
| `emulator` | `Emulator`: the engine (`Unicorn`, `OwnInterpreter`, `Jvm`) and whether CodeBreaker can run this platform's code |
| `compiler` | `Compiler`: the language of the source and whose tools rebuild it |
| `recognise` | the probe; set for registered machines, while the others are told by the registry's `Probes` |

- **`platform`, in C++:** `platforms::wonderswan`, `ps4`, `ps5` and `xboxone` are descriptors kept in C++.
- **`cpu`, decoder:** Capstone or one of CodeBreaker's own.

The record names no function of another area; the layers that own the work key their own tables on `Id`. A descriptor costs nothing
and depends on nothing. `Registry::identify(path)` opens a file once and returns the one platform that recognises it; `named`, `of`,
`for_machine`, `readable`, `lanes` and `runners` answer the other questions stages ask.

A machine is described in **one file**, `config/platforms/<name>.json`.

- `platforms::described(name)` reads its `title` and `machine` section (`family`, `container`, `cpu`: `language`, `bits`, `endian`,
  `decoder`, `registers`, `stack`; `results`; `toolchain`).
- `platforms::machine(spec)` makes the descriptor: `source` assembly, `lane` the name, a register convention with the caller popping, and
  CodeBreaker's own interpreter.
- The rest of the file says how the source is written, for [the source writer](source-writer.md).

The Channel F's file:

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

`decoder` is a name from `OwnDecoder` (`z80`, `sm83`, `m6502`, `m68k`, `mips`, `arm`, `huc6280`, `w65816`, `sh2`, `sh4`, `m6809`, `v810`,
`cp1610`, `i8048`, `f8`, `tlcs900`, `a64`, `jar`, `powerpc`). A platform whose descriptor needs more than the data holds writes it in C++
(`platforms/wonderswan.cpp`, `ps4.cpp`, `ps5.cpp`, `xboxone.cpp`, `win16.cpp`, `vxd.cpp`, `dos.cpp`, `java.cpp`, and `package.cpp` for Xbox 360, the
original Xbox and 32-bit Windows).

## What the lane says to the judge

An `ImageLaneSpec` (`verify/lanes/image_lane.hpp`):

| Field | Meaning |
|---|---|
| `kind` | the name results are filed under (`Platform::name`) |
| `rev` | bump it when what a verdict depends on changes; it is part of the profile digest, and `reach --again` re-measures |
| `states` | where each run starts: a `State` is a map of register name to value, plus `fill`, a seed for RAM. At least three, one all zero, with different seeds |
| `effects(subject, entry, state)` | load the program, run the function at `entry`, return what it showed: an `Effects` vector of numbers, text, bytes or lines |
| `what` | a name for each place in the effects, so a divergence says which ("RAM", "flags") |
| `start(state)` | the state as a verdict's detail says it |
| `writer` | the platform's `Writer`: `(module, out_dir) -> lanes::Written`, normally one call to `source::console_writer::reconstruct("<name>", module, out)` |
| `subjects` | optional: the two programs `effects` runs (default: the original path and the built file) |
| `key_digits` | hex digits of an address in the store's keys (4 by default) |

Judging (`ImageLane::judge_function`) works in two cases:

- **Byte-identical rebuild:** every function is Equivalent ("the cartridge built from this source is the original").
- **Otherwise:** each function runs in both programs from every state, and the first differing place makes the verdict Divergent, with that
  place's name.

A machine, in the judge's terms, is exactly this: which memory is compared, which hardware answers, which accesses are logged. An `effects`
that does not show a place cannot catch a difference there.

## Worked example: the Channel F

The Fairchild Channel F (F8 CPU, cartridge at $0800, no header) is the smallest lane. It reuses the shared writer (`source/console_flat8.cpp`,
also the Odyssey 2's) and the one p-code emulator. **New** means the platform wrote it; **edit** means a line in a shared file.

| # | File | Role | |
|---|---|---|---|
| 1 | `decompile/engine/languages/src/f8/f8.slaspec`, and `f8.ldefs`, `.pspec`, `.cspec`, `.sla` in `languages/` | the CPU's description | new |
| 2 | `source/processors.cpp` | the `f8` row (`described_row("f8", ...)`, its `.sla`, its language id) | edit |
| 3 | `decompile/f8.{hpp,cpp}`, `decompile/f8_test.cpp` | `decode`, `text`, `assemble`, flow | new |
| 4 | `formats/chf.{hpp,cpp}`, `chf_test.cpp`, `chf_test_image.hpp` | `kBase`, `parse`, `read`, `probe`, `bios()` (the BIOS routines by address) | new |
| 5 | `emulate/f8.{hpp,cpp}`, `emulate/cpu/pcode_cpu_f8.{hpp,cpp}` and its test | `Bus` (64 KB, ports with a log), `RunOptions`, `RunResult`; `run` on the emulator | new |
| 6 | `config/dialects/asmf8.json` | the F8 source's syntax | new |
| 7 | `config/knowledge/chf/registers.json` | the hardware's names: the BIOS entries (`fixed: bios` in the description) | new |
| 8 | `config/platforms/chf.json` | the platform and how its source is written: `flat` shape, `cpu: f8` | new |
| 9 | `source/console_flat8.cpp` | the engine that writes an F8 cartridge whole | shared |
| 10 | `source/console_platforms.cpp` | `load_chf` (image, origin $0800) and its line in `kLoaders` | edit |
| 11 | `engine/machine_chf.{hpp,cpp}` | `chf_state`, `chf_effects`, `chf_lane_spec`, the detector `info_chf`, `register_chf_lane()` | new |
| 12 | `engine/lane_list.cpp` | `register_chf_lane();` and its include | edit |
| 13 | tests: `platforms/chf_test.cpp`, `source/console_writer_chf_test.cpp`, `engine/machine_chf_test.cpp` | descriptor, writer, lane | new |

`migration/Build.cmake` needs no change. The three shared files a new lane edits are the processor table (only for a new processor), the loader
table and the lane list.

For `codebreaker check game.chf` the flow is:

1. `machine_of_file` asks each lane's probe in list order (`formats::chf::probe`, row 4); the first to say yes gives "chf".
2. `Kinds::find("chf")` is the `ImageLane` made from row 11's spec.
3. `prepare` calls the writer (`console_writer::reconstruct("chf", ...)`):
   - The loader (row 10) gives the image and origin.
   - Flow starts at the cartridge's first byte; a DCI constant that points into the cartridge becomes a label, and BIOS routines are named
     from row 7.
   - The text of each instruction is read through the processor (rows 1 to 3), the dialect (row 6) prints it, and the assembler builds it back.
4. `build` records whether the bytes are the original.
5. `judge(name)` is either "identical" or runs the function in both programs with `chf_effects`.

What `chf_effects` models:

- **Cartridge ROM:** at $0800, writes dropped.
- **Cartridge RAM:** 2 KB at $2800 to $2FFF (state).
- **BIOS:** $0000 to $07FF as stubs, every byte a POP, so a `PI` into it returns, and each entry is noted by name.
- **Ports:** every `IN`, `OUT`, `INS` and `OUTS` is a logged port access; ports read $FF (no key down).
- **Call:** a function is called with A and R0 to R3 from the state and PC1 holding the return address.
- **Compared:** how it ended, A, W, ISAR, DC0, DC1, the scratchpad, the cartridge RAM, every port access in order and the BIOS entries.

A platform that brings a new processor also brings rows 1 to 3 and 5; one with a new container may bring a new shape or container
engine (see [Source writer](source-writer.md)). Particular cases the other lanes met:

- **Two instruction sets** (the ARM's Thumb): the state is carried in the address's lowest bit through the function finder and the assembler.
- **Instruction length that depends on flags** (the 65816's M and X): a memo of state is kept beside the walk.
- **Several programs in one file:** the Nintendo DS's two, the 32X's SH-2 and 68000.
- **Big-endian machine on a little-endian emulator:** it works on the image with each word reversed (the 3DO).

## Tests

Tests are in the tree (`core/testing.hpp`): `CB_TEST("area.module.case", [] { CB_CHECK(...); })` in a `<name>_test.cpp` beside the
code. `cb_area(<dir>)` in `migration/Build.cmake` globs each area into the library `cb_<dir>` and links every `*_test.cpp` into the one `cb_tests`
program, so a new test file needs no CMake edit. Run a module by name from the repository root:

```powershell
.\Build.cmd msvc Release cb_tests
build\msvc\Migrated\bin\Release\cb_tests.exe --filter engine.machine_chf
build\msvc\Migrated\bin\Release\cb_tests.exe --filter engine.      # one area's tests
```

A Channel F lane has these tests, and a new lane has the same:

- `formats.chf.*`: a synthetic image, so it runs without ROMs.
- `decompile.f8.*` and the processor's emulator tests.
- `platforms.chf.descriptor`.
- `source.console_writer.chf.*`: a cartridge comes back as source that builds the same file; an edited source builds a different one.
- `engine.machine_chf.*`: the lane is registered and takes its files; a cartridge comes back identical and an edited function diverges.

`engine/lane_registry_test.cpp` checks, for every lane in the list, that:

- Its name is unique and well formed.
- Its platform has that name as `name` and `lane`, a title and a family, and runs code.
- Its probe is set.
- A lane the table builds has a spec whose `kind` is the name, with starting states, `effects`, `what` and a `writer`.
- The platform registry built from the lanes keeps their order.

No test lists the lanes by name, so adding a lane edits no list. `verify/lanes/image_lane_test.cpp` tests `ImageLane` with a fake machine and
is the cheapest model of a lane test.

Work expected values out by hand from the processor's manual, not from the code under test. Programs that are not in the repository
(open-source homebrew) are found with `cb::testing::local_input(...)`, `beside_checkout(...)` or the folder `CB_HOMEBREW_SAMPLES` names;
a test skips them when they are missing. Record each program in [Tested software](../guides/tested-software.md).

## Checklist

1. **Processor.** If the CPU has no row in `source/processors.cpp`, add its SLEIGH description under
   `decompile/engine/languages/src/<cpu>/`, its row, and a flow table `decompile/<cpu>.{hpp,cpp}` with its test. Reuse the nearest
   existing processor first.
2. **File reader.** `formats/<name>.{hpp,cpp}`: `probe`, `parse`, `read`; test with an image built in the test.
3. **Hardware names.** `config/knowledge/<platform>/registers.json`; the dialect `config/dialects/<dialect>.json` if the platform's
   period assembler is new.
4. **Machine model.** `emulate/<cpu>` (`Bus`, `RunOptions`, `RunResult`) and its adapter in `emulate/cpu/` if the processor has none, with
   its test.
5. **Description.** `config/platforms/<name>.json`: the `machine` section, a `shape` and its section, `dialect`, `head`.
6. **Loader.** A function in `source/console_platforms.cpp` and its line in `kLoaders`. A shape the platform does not fit needs a new
   shape or container engine (see [Source writer](source-writer.md)).
7. **Lane.** `engine/machine_<name>.{hpp,cpp}`: the spec (`kind`, `rev`, at least three `states`, `effects`, `what`, `start`, `writer`,
   `key_digits`), a detector if the format can be told from its bytes, and `register_<name>_lane()`.
8. **The list.** One include and one `register_<name>_lane();` in `engine/lane_list.cpp`, after the lanes whose files this one must not
   take. Nothing else is edited: not the platform enum, `reach`'s probes or extensions, `inspect`'s detection, the lane kit's lists, or
   any test's name list.
9. **Lane test.** A rebuild-identical case and an edited-function case in `engine/machine_<name>_test.cpp`, over an open-source program
   when one exists.
10. **Verify.** `cb_tests --filter <area>.<name>` for each area; then `codebreaker inspect <sample>`, `codebreaker corpus reach <sample>
    --judge` and `codebreaker check <sample>`.
11. **Document.** Add the platform to [Platforms](../guides/platforms.md) and each program tried to [Tested
    software](../guides/tested-software.md), with its source and licence.

## Limits

- A third party's lane in another binary is not supported. The registration is a struct of `std::function`s and strings, so a DLL that
  calls `register_lane` would work only when built with the same compiler and runtime; a C interface would be the contract otherwise.
  Not started.
- Bespoke lanes are not registrations; each is a `Kind` wired in `engine/lane_kit*.cpp`.
- The specs of the lane kit's first ten machines (NES, Master System, Game Boy, Genesis, PlayStation, Game Boy Advance, ZX Spectrum, MSX,
  ColecoVision, Amstrad CPC) stay in `engine/lane_kit_machines.cpp`; they register without a `make_spec`.
- `reach`'s `--max-size` is one setting for all lanes; a per-lane default would be a field of the registration.
- `coverage/reach.cpp` `gap_of` still names some platforms that have lanes now (PlayStation, Nintendo 64, Game Boy Advance, DS, Super
  Nintendo) as "no lane yet"; it matters only for a file that no platform's probe takes.
