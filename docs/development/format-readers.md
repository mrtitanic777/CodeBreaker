[Documentation](../README.md) / Development

# Format readers

A binary file layout is data: a description in `config/formats/<name>.fmt`. At build time `format_gen` turns each description into a typed
C++ reader. The rule: **a generated reader is never slower than the hand-written reader it replaces.**

The format engine (the language is described at the top of `drivers/Formats/include/formats/format_engine.hpp`) can also read a file into a
generic tree of nodes, which `format_check`, the probes and round trips need. As the front end of a reader that tree was 4 to 25 times
slower than hand parsing (a node and a string per field, names looked up at run time), which is why readers are generated.

**Jump to:** [Where it runs](#where-it-runs) · [What it writes](#what-it-writes) · [Behaviour](#how-the-engines-behaviour-is-kept) ·
[Adding a reader](#adding-a-reader) · [Proof of a switch](#proof-of-a-switch) · [Status](#status)

## Where it runs

All under `drivers/Formats`:

- `include/formats/format_desc.hpp`: the parsed description and `parse_description()`. Engine and generator share the one parser.
- `src/format_gen_main.cpp`: the generator, built from `format_engine.cpp` and `cb_core` only (not `cb_formats`, which it feeds).
- `src/generate_formats.cmake`: runs it over `config/formats/*.fmt` into `<build>/formats_gen/formats/gen/<name>.{hpp,cpp}` and
  `registry.cpp`, and adds them to `cb_formats`. A file is rewritten only when its text changes. Code includes `"formats/gen/<name>.hpp"`.
- `include/formats/format_gen_runtime.hpp`: what the generated code shares (context, loads, errors, `peek`, `scan`, `sum8` ...).

Every generated file starts with a comment that names this page.

## What it writes

Per description `F`, in `namespace cb::formats::gen::F`:

- One struct per description struct reachable from `F`, including those it `use`s (generated again in each format, because the default byte
  order and the errors' name are the reading format's). A member per field and `let`, plus `_offset` and `_size`. `str(n)` and `cstr` are
  views into the input, `T[...]` is a vector, a field not read on every path is `std::optional`, and a name that is a number in one branch
  and a structure in another is one member per type.
- `Options` with `parts` (a bool per `part`), `vars` (per `$name`) and `each`.
- **Streaming:** `Each` holds a `std::function<void(const T&)>` per array no expression names. An array given a function hands over each
  element in order and keeps none. What the function throws comes out as thrown, even from under a `try`.
- `File read(ByteView, const Options&)` for the root, `read_T(data, at, options)` for every struct, and `values(data)`, which gives the
  engine tree's (path, value) pairs.

Not generated: the tree itself (`label_Enum(v)` gives an enum's label), the `detect` rules (`formats/detect` runs them through the engine)
and writing.

## How the engine's behaviour is kept

The generated reader is the engine's `Reader` unrolled for one description.

- A struct is a function of `(at, end, index)` with its own cursor; `$start`, `$end`, `$remaining`, `$size`, `$index` work as in the engine.
  A pointer field (`@ expr`) reads to the end of the data and leaves the cursor; `size(n)` limits a field.
- A field cut short is `TruncatedError(format, offset, wanted, available)`. A wrong magic, failed assertion, negative length, division by
  zero, bad index or unknown name is `FormatError` with the engine's words. A damaged count over 2^24 is cut short when the data cannot
  hold it, else a format error.
- `try`: a `FormatError` leaves the field out; an array keeps the elements read before the failure; a number not in the data reads as 0, and
  the reader can tell it was absent.
- Names the engine looks up at run time through enclosing structs are resolved at compile time, per place the struct is read from, with the
  encloser as a template parameter. A struct read inside itself (OMF's `Block`) takes it through an interface. A name no encloser holds
  throws only when evaluated.
- `fn` definitions are expanded where called. Arithmetic is 64-bit, `+ - *` wrapping, shifts outside 0..63 giving 0, `&& ||`
  short-circuiting.

## Adding a reader

1. Write `config/formats/<name>.fmt`. The build embeds the folder and generates the reader; there is no list to edit.
2. Check it: `.\Build.cmd msvc Release format_check`, then `format_check --gen FILES-OR-FOLDERS` reads every file through every generated
   reader and through the engine and compares them (the same error class, or the same values at the same paths). The tests
   `formats.format_gen.*` do this on the test data and on cut and damaged copies.
3. Use it: include `"formats/gen/<name>.hpp"`, call `gen::<name>::read`. The hand code keeps what the format *means* (a texture's format
   word, which table is which); the layout is the description's.
4. To replace a hand reader, prove the switch and delete the hand parsing.

## Proof of a switch

Both must hold:

1. The same answers before and after over the corpora and cut and damaged copies of them. `format_check --readers` prints a digest per file
   for the PE, NE and LE readers only; other readers need their own comparison (`--gen`, their tests).
2. The generated reader is no slower (best of repetitions). Count thread cycles (`QueryThreadCycleTime`): the wall clock moves with every
   other build on the machine, cycles stay within about 3%. `format_check` has no benchmark option.

## Status

Generated readers are in use for xpr, xur, xzp, xdbf, mz, pck, cab, xbe, the ELF family (`mips_elf`, `ppc_elf`), ps3, vita and orbis.
Measured 2026-11-29 for orbis against the hand reader over the PlayStation 4 and 5 samples (110 million cycles a pass): minimum 103%,
median 100% to 104%; control readers (mz, xur) 100% to 102%.

Hand-written, because the generated version was slower:

- **OMF** (`read()` and `records()`): the same digest (27,784 files, 275,573 OMF objects and members) but 114% to 117% of the hand reader
  (60 MB, 783,000 records: 600 million cycles by hand, 670 to 700 generated) and 138% for a bare record split. Each record's `Body`
  (720 bytes, a member per record kind) is built and destroyed per record, and about half the extra is the arrays' vectors. Beating it
  needs a variant-like body and streamed arrays that know their encloser.
- **The ISO 9660 and NRO readers.**

Tried without a gain that holds: user-provided default constructors on generated structs, and `memcpy` loads for 2, 4 and 8 bytes (some
readers 4% faster, others 3% slower, within what a rebuilt binary moves by).

The full record as of 3.0.0: [FORMAT_CODEGEN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/FORMAT_CODEGEN.md).
