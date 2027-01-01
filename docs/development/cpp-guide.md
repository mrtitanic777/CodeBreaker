[Documentation](../README.md) / Development

# C++ guide

How CodeBreaker's C++ is written, tested and built. Read this before changing code. [RULES.md](../../RULES.md) governs layout, components and
dependencies. Code comments cite these sections by number, so keep the numbers when you edit the page.

- Writing code: [1 Language](#1-language-compilers-and-flags) · [2 Text](#2-text) · [3 Bytes](#3-bytes) ·
  [4 Integers](#4-integers) · [5 Containers](#5-containers-and-ownership) · [6 Errors](#6-errors) ·
  [7 Regular expressions](#7-regular-expressions) · [8 JSON and settings](#8-json-and-settings)
- The system: [9 Files](#9-files) · [10 Processes](#10-processes) · [11 Threads and state](#11-threads-and-state) ·
  [12 Commands and output](#12-commands-and-output) · [13 Names and layout](#13-names-and-layout)
- The project: [14 Tests](#14-tests) · [15 Build](#15-build) · [16 Decisions](#16-decisions) · [Review checklist](#review-checklist)

## The short version

1. Ordinary, typed C++20 that also builds with clang-cl and MinGW GCC.
2. Use `kernel/Runtime` (headers `core/...`) for files, processes, text and libraries. Don't call Windows directly.
3. Treat every input file as untrusted: check each offset and size before using it.
4. Keep state in objects that are passed down. No mutable globals.
5. Put tests with the component. A change must not make anything slower, or change the judge's results unless that's its purpose.
6. Fix wrong behaviour. Don't keep it for compatibility.

## 1. Language, compilers and flags

- **C++20**, built with MSVC, clang-cl and GCC (MinGW-w64): `Build.cmd all Release` builds all three.
- MSVC builds with `/W4 /WX`. Fix warnings; a `#pragma warning` that's really needed has a comment saying why.
- Programs use the static C++ runtime. `cmake/Build.cmake` sets the flags (`CB_FLAGS_STRICT`).
- `std::expected` (C++23) isn't used; `cb::Result<T>` does that job ([section 6](#6-errors)).
- For a closed set of kinds use `std::variant` with `std::visit`. Virtual functions are for real extension points. No chains of `dynamic_cast`.
- MSVC doesn't allow `#if` inside a macro's arguments, and a `CB_TEST(...)` body is one.

## 2. Text

- Text is **UTF-8 in `std::string`**; parameters are `std::string_view`, or `const std::string&` when a terminating NUL is needed.
- Text functions work on **bytes** (most text here is ASCII). For width on screen use `text::display_width` and `text::utf8_prefix`.
- Wide strings belong only where Windows needs them, through `core/win.hpp`.
- Decode text from a binary **once, in its reader** (`from_latin1`, `from_cp437`, `from_cp1252`, `from_utf16le`). Names that must be written
  back byte for byte stay `Bytes`.
- `core/text.hpp` has `trim`, `split`, `join`, `replace_all`, `lines`, `is_identifier` and more. Case changes are ASCII-only.
- Numbers to text: `std::format` (`text::format_double` for floating point). Text to numbers: `text::parse_int<T>`, which returns an optional.
- `split` and `lines` return views, so the string must outlive them; they don't accept a temporary.

## 3. Bytes

- `Bytes` owns, `ByteView` reads, `ByteSpan` changes in place (`core/bytes.hpp`). Never keep binary data in a `std::string`.
- Read and write binary values with `io::ByteReader` and `io::ByteWriter` (little-endian unless you call a big-endian function).
- **Every input is untrusted.** Use `io::checked_range` or `io::try_range` (64-bit overflow checks) before using an offset and size.
- A read past the end throws `TruncatedError`. A reader that should give a partial answer for a damaged file uses the `try_` functions, and
  its header says so.
- Map large files with `fs::MappedFile`; read small ones into `Bytes`.

## 4. Integers

| Value | Type |
|---|---|
| 16-bit or 32-bit address, RVA or operand | `std::uint32_t` (`std::uint16_t` for a 16-bit offset or selector) |
| 64-bit address or image base, file offset or size | `std::uint64_t` |
| Size or index in memory, count | `std::size_t` |
| Displacement or other possibly negative value | `std::int64_t` |
| Hash or checksum | The algorithm's exact width |

- Convert between signed and unsigned **once, where the value comes in**, after checking untrusted values.
- `/` and `%` round toward zero; use `floor_div` / `floor_mod` (`core/intmath.hpp`) to round down.
- Check untrusted sums and products with `checked_add` and `checked_mul`.
- Shift only by less than the width; rotate with `std::rotl`.
- There is no general big-integer type; code that needs one uses a fixed-size type of its own.

## 5. Containers and ownership

| Use | Container |
|---|---|
| Lookup only | `std::unordered_map` |
| Read through in sorted order | `std::map` or a sorted `std::vector` |
| Read through in insertion order | `cb::OrderedMap` (`core/ordered_map.hpp`) |

**Never loop over an unordered map or set to make output or a decision** (output would change from run to run).

- `std::vector<T>` for lists, `std::span<const T>` as a parameter.
- `std::optional<T>` for a value that may be missing, not `-1` or an empty string (unless a file format defines one).
- A `struct` with named members, not a tuple.
- Plain values by default, `std::unique_ptr` for trees, `std::shared_ptr` only for really shared ownership. Large trees freed together can
  use `core/arena.hpp`.
- Work on L2, the shared program tree, through its typed nodes (`l2/ir.hpp`); convert JSON only when reading or writing it
  ([L2](../design/l2.md)).
- For names that ignore case, use `text::IMap<V>`.

## 6. Errors

Every exception derives from `cb::Error` (`core/error.hpp`). Code relies on the **type**; the message is for people.

| Type | Meaning |
|---|---|
| `IoError`, `NotFoundError`, `AccessError` | A file or system call failed |
| `FormatError`, `TruncatedError`, `UnsupportedError` | Damaged, cut short, or an unsupported kind |
| `ParseError` | Source or other text couldn't be read |
| `ToolError`, `TimeoutError` | An outside program failed or took too long |
| `EmulationError` | Emulated code failed in a way the run can't continue from |
| `UsageError` | A command or function was used incorrectly |
| `InternalError` | A CodeBreaker bug; `CB_ASSERT(condition, "why")` throws it |

- **Throw** when the caller usually can't deal with it. Return **`Result<T>`** when failure is normal, such as trying file formats (`CB_TRY`,
  `CB_TRY_ASSIGN`), and **`std::optional<T>`** when no reason is needed. No `try` / `catch` for ordinary decisions.
- Catch everything only where one failure must not stop the rest (one function in a batch, a worker's job, the command dispatcher). Record it.
- A new error type includes `CB_ERROR_BOILERPLATE(Type)`, so it keeps its type when copied.

| Exit code | Meaning |
|---|---|
| `0` | Success |
| `1` | The command ran and reports a failure |
| `2` | Incorrect use |
| `3` | Something requested wasn't found |
| `70` | A bug in CodeBreaker |

## 7. Regular expressions

In order: ordinary code (look in `core/text.hpp` first); a small lexer or parser if the pattern is really tokenising; `cb::Regex`
(`core/regex.hpp`) for the few that need one.

`cb::Regex` works on bytes, and `\w`, `\d`, `\s` are ASCII only. Each search has a step limit, so a bad pattern can't hang: `try_search`
returns an error at the limit and `search` throws. Compile each pattern once:

```cpp
static const cb::Regex re(R"(^\s*DESCRIPTION\s+'([^']*)')");
```

Don't use `std::regex` in new code; it's too slow. (A few old uses remain in the decompiler.)

## 8. JSON and settings

- JSON is nlohmann's library. `cb::Json` keeps keys in order, so saved files don't change for no reason.
- Read JSON into typed structs and write it from them in the `.cpp` file. Don't include `json.hpp` in a public header (build time).
  `CB_JSON_STRUCT` (`core/json_struct.hpp`) converts simple structs.
- `base/config.hpp` reads the settings. Most modules get plain values from their caller.
- A cache file has its own versioned binary format, and its key covers everything that can change the result.

## 9. Files

- `std::filesystem::path`, joined with `/`; convert with `fs::to_text` and `fs::from_text`.
- `core/fs.hpp` adds reading, safe writing (`write_file_atomic`), long paths, environment variables and temporary folders.
- Use `fs::ScopedTempDir` for temporary files.
- File errors are `IoError`.
- Working files stay in the state folder. Programs people study belong in their own work folders: never put a path to one in the code
  ([what isn't in the repository](not-in-repo.md)).

## 10. Processes

Start programs through `core/process.hpp`:

```cpp
process::ProcessResult r = process::run({.argv = {"cb_asm", "-zq", source},
                                         .cwd = work,
                                         .err = process::Capture::Merge,
                                         .timeout = std::chrono::minutes(5)});
std::string log = text::from_latin1(r.out);
```

- Pass a list of arguments, never a shell command (`quote_arg` follows Windows' quoting).
- Output is bytes; decode it once, with that program's encoding.
- `run` throws only if the program can't start; `run_checked` also throws on failure or time-out.
- Each program runs in its own group (a Windows job object, a Linux process group), and a time-out stops only that group. **Never search for
  processes to stop, and never stop one by name.**

## 11. Threads and state

- **No mutable globals.** State lives in an object the caller creates and passes down. Constant tables are fine.
- Use `ThreadPool`, `parallel_for` and `parallel_map` (`core/parallel.hpp`).
- `workers()` sets how many jobs run at once (`CB_JOBS`, the `workers` setting, else processors minus two that the memory carries; `low_load` holds it to four).
  CodeBreaker processes share the computer's job slots (`base/budget`).
- One thread owns each emulator.
- Use a separate process when isolation matters: code that could crash its host, a memory limit, an engine that can't share a process.

## 12. Commands and output

- Declare a new command with `core/cli.hpp`, which writes its help, and list it in its part's `src/part.cpp` (`base/part.hpp`; the program's own in `app/commands_catalog.inc`), which the command line and MCP
  server both use. Some older commands still read their own arguments.
- **Results go to stdout (`cb::out`), everything else to stderr (`cb::log`).**
- Output other programs read is a promise: keep it byte for byte.
- `CB_LOG` sets the level (`error`, `warn`, `info`, `debug`); `CB_LOG_TIME=1` adds times.
- `cb::log::record` writes to `codebreaker.log` only: what happened in a run (`app/run_log.hpp`), not what the user must read. Warnings and errors
  go there by themselves.

## 13. Names and layout

| Item | Style |
|---|---|
| Types, `enum class` values | `PascalCase` |
| Functions, variables, struct members | `snake_case` |
| Private class members | `snake_case_` |
| Constants | `kPascalCase` |

- A component (`<group>/<name>/`) has `include/<area>/`, `src/` and `tests/`; a module is usually `name.hpp`, `name.cpp`, `name_test.cpp`.
  Includes are by area: `#include "formats/pe.hpp"`.
- Namespaces follow areas (`cb::formats::pe`). File-local helpers go in an unnamed namespace.
- Includes follow the component layers ([RULES](../../RULES.md)) and the `app.layers` test.
- Headers start with `#pragma once` and a line saying what the module is, include only what their declarations need, have no
  `using namespace`, and keep large headers (`json.hpp`, `<windows.h>`, Unicorn, SQLite) out of public ones.
- Split a large file by job and keep one public header.
- Comments say **what the code does and why**, not what it used to be.
- `.clang-format` sets the layout.

## 14. Tests

Tests are in each component's `tests/` and all built into `cb_tests`:

```cpp
CB_TEST("formats.pe.exports", [] {
    CB_CHECK_EQ(image.exports().size(), 3u);
    CB_CHECK_THROWS_AS(TruncatedError, pe::Image::parse(short_file));
});
```

- Name a test `area.module.case`; its files go in `tests/testdata/`.
- Test damaged input for every file reader: cut-short files, offsets past the end, huge counts.
- A golden file records expected output. **Read every change to one before you accept it.**
- A test that can't run never just returns: it calls `testing::require(path, "what it is")` or throws `testing::Skipped("needs ...")`, so it
  is counted as skipped with the reason. Find files outside the repository with `testing::local_input` or `beside_checkout`.
  `cb_tests --strict` (or `CB_TEST_STRICT=1`) fails such skips.
- `CB_REQUIRE_INPUTS` (comma-separated phrases from skip reasons) makes matching skips fail. CI sets it to what its runners provide
  (`.github/workflows/build.yml`), so name a need the same way each time (`needs a JDK`).
- A proof or benchmark that runs only on request reads its input with `testing::opt_in("CB_...", "what to set it to")`; `--strict` doesn't
  fail these.
- Use `fs::ScopedTempDir`, `testing::CapturedStd` for output, `testing::rooted` for a path that only needs the right shape, and
  `CB_WINDOWS_ONLY("why")`. A stand-in for a tool is no reason: `write_stand_in` takes its text for cmd.exe and for `/bin/sh`.
- A result that differs on purpose from the code it replaced gets a `// DIVERGES:` comment in the test.
- Compare the speed of anything that runs often before and after ([Speed](speed.md)).

Run only what a change can affect:

| Command | What it does |
|---|---|
| `Build.cmd msvc Release cb_tests` | Builds the tests (`cb_tests_<area>` builds one area's alone) |
| `build\msvc\Migrated\bin\Release\cb_tests.exe --filter formats.pe` | Runs tests whose names contain the text |
| `Build.cmd msvc Release` | Builds everything, checks the rules, runs the components' tests (not `cb_tests`) |
| `python tools\Scripts\src\Measure.py test --shards 8` | Runs all of `cb_tests` in parts at once |

Only one build runs in a build folder at a time (the lock is in `cmake/build_lock.cmake`; a second build waits). Calling `ninja -C build`
directly skips the lock, and two builds then cut ninja's log short and the next one rebuilds everything. Don't.

> [!IMPORTANT]
> Check that your filter ran some tests: "0 passed, 0 failed" means it matched none.

Unit tests can't prove everything. A change to the decompiler, builder or judge is also checked on real programs: results must stay the
same, or improve as intended. Changes to the Windows 95 build also need the boot tests in [Making a release](releasing.md).

## 15. Build

`cmake/Build.cmake` builds the linked components:

- Each area is a static library (`cb_core`, `cb_formats` ...), linked into `codebreaker` and `cb_tests`.
- **A new module** goes in its component's folder; CMake finds it at the next configure.
- **A new component** follows [RULES](../../RULES.md), and `Build.cmake` gets its `cb_area(<area>)` line.
- Sources compile in unity batches with precompiled headers. If a file's names clash, mark it `// cb-unity: alone`.
- `Build.cmd msvc Release codebreaker` builds the program alone.
- Other projects' libraries are in `thirdparty/Bundled`, whose README lists versions and licences.
- Setting up: [Contributing](../../CONTRIBUTING.md#setting-up).

Delete extra build folders when done; each can be several gigabytes.

## 16. Decisions

The numbers are cited in the code.

1. **Unicorn is a prebuilt DLL** beside `codebreaker.exe`, opened by one loader (`core/dynlib.hpp`). (Capstone's API is answered by
   CodeBreaker's own disassembler.)
2. **The solver is CodeBreaker's own** (`emulate/bit_solver`).
3. **The app is native C++:** Win32, Direct2D and DirectWrite (GDI+ on older Windows), in `shells/CodeBreaker.App` (`window_*`). No .NET, Qt
   or web view. The app and `codebreaker convert` use the same conversion code (`app/convert`).
4. **PCRE2 isn't used.** Adding it would need measurements showing that `cb::Regex` is too slow.
5. **nlohmann's JSON types are forward-declared by hand** (`core/json_fwd.hpp`).
6. **Saved files use CodeBreaker's own versioned formats.** The old Python formats aren't read.
7. **The code is C++20.**
8. **The source is in components** under `kernel`, `drivers`, `subsystems`, `sdk` and `shells`; the namespace is `cb`.

The program doesn't use Python; the Python files left are test inputs, one-time generators and the SDK's Python sample.

## Review checklist

Send a change back if it adds:

- a binary read without bounds checks, or an offset calculation that can overflow
- output or a decision that depends on the order of an unordered map or set
- mutable global state, or a cache with no clear owner
- a hidden error, or an exception that isn't a `cb::Error`
- `std::regex`, or a `cb::Regex` built in a loop
- a shared pointer without shared ownership, or an integer type that doesn't fit the value
- a direct Windows call in portable code
- a golden or result change that nobody reviewed or explained
- slower code without a good, measured reason
- a fixed path to a studied program, or a private or copyrighted file
