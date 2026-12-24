# C++ guide

How CodeBreaker's C++ is written, tested and built. Read this before changing any code. Comments in the code cite these
sections by number, so keep the numbers when you edit the page.

## On this page

- [The short version](#the-short-version)
- Writing code: [1 Language](#1-language-compilers-and-flags) · [2 Text](#2-text) · [3 Bytes](#3-bytes) ·
  [4 Integers](#4-integers) · [5 Containers](#5-containers-and-ownership) · [6 Errors](#6-errors) ·
  [7 Regular expressions](#7-regular-expressions) · [8 JSON and settings](#8-json-and-settings)
- The system: [9 Files](#9-files) · [10 Processes](#10-processes) · [11 Threads and state](#11-threads-and-state) ·
  [12 Commands and output](#12-commands-and-output) · [13 Names and layout](#13-names-and-layout)
- The project: [14 Tests](#14-tests) · [15 Build](#15-build) · [16 Decisions](#16-decisions)
- [Review checklist](#review-checklist)

## The short version

1. Write ordinary, typed C++20 that also builds with clang-cl and MinGW GCC.
2. Use `kernel/Runtime` for files, processes, text and libraries. Don't call Windows directly.
3. Treat every input file as untrusted: check each offset and size before using it.
4. Keep state in objects that are passed down. Don't use mutable globals.
5. Put tests beside the code. A change must not make anything slower, or change the judge's results unless that's its purpose.
6. Fix wrong behaviour. Don't keep it for compatibility.

## 1. Language, compilers and flags

- The language is **C++20**. Code must build with MSVC, clang-cl and GCC (MinGW-w64). `Build.cmd all Release` builds all three.
- MSVC builds with `/W4 /WX`, so its warnings are errors. Fix warnings instead of hiding them. A `#pragma warning` that's really
  needed has a comment saying why.
- Programs use the static C++ runtime. `migration/Build.cmake` sets the flags for each compiler (`CB_FLAGS_STRICT`).
- `std::expected` (C++23) isn't used. `cb::Result<T>` does that job ([section 6](#6-errors)).
- For a closed set of kinds, use `std::variant` with `std::visit`. Use virtual functions only for real extension points. Don't
  build designs on chains of `dynamic_cast`.
- MSVC doesn't allow `#if` or `#ifdef` inside a macro's arguments, and a `CB_TEST(...)` body is one. Put them outside it.

## 2. Text

- Text is **UTF-8 in `std::string`**. Functions take `std::string_view`, or `const std::string&` when they need a terminating NUL.
- Text functions work on **bytes**, because most text here is ASCII: code, names and paths. For the width of text on screen,
  use `text::display_width` and `text::utf8_prefix`.
- Wide strings belong only where Windows needs them, through `core/win.hpp`.
- Decode text from a binary **once, in its reader**, with `from_latin1`, `from_cp437`, `from_cp1252` or `from_utf16le`. Names that must be
  written back byte for byte stay as `Bytes`.
- `core/text.hpp` has the everyday functions: `trim`, `split`, `join`, `replace_all`, `lines`, `is_identifier` and more. Upper and
  lower case are ASCII-only.
- Turn numbers into text with `std::format`, and text into numbers with `text::parse_int<T>`, which returns an empty optional on failure. Use
  `text::format_double` for floating-point numbers.
- `split` and `lines` return views, so the original string must outlive them. They don't accept a temporary `std::string`.

## 3. Bytes

- `Bytes` owns data, `ByteView` reads it and `ByteSpan` changes it in place (`core/bytes.hpp`). Never keep binary data in a `std::string`.
- Read and write binary values with `io::ByteReader` and `io::ByteWriter`. They use little-endian order unless you call a big-endian function.
- **Every input is untrusted.** Use `io::checked_range` or `io::try_range` before using an offset and size. Their overflow checks are done in 64 bits.
- A read past the end throws `TruncatedError`. A reader that should still give a partial answer for a damaged file uses the `try_` functions, and its
  header says so.
- Open large files with `fs::MappedFile`, and read small ones into `Bytes`.

## 4. Integers

Choose a fixed width that fits the value:

| Value | Type |
|---|---|
| 16-bit or 32-bit address, RVA or operand | `std::uint32_t` (`std::uint16_t` for a 16-bit offset or selector) |
| 64-bit address or image base | `std::uint64_t` |
| File offset or file size | `std::uint64_t` |
| Size or index in memory, or a count | `std::size_t` |
| Displacement or other value that can be negative | `std::int64_t` |
| Hash or checksum | The exact width its algorithm uses |

- Convert between signed and unsigned **once, where the value comes in**. Check untrusted values first.
- `/` and `%` round toward zero. If a negative value must round down, use `floor_div` or `floor_mod` from `core/intmath.hpp`.
- Check untrusted sums and products with `checked_add` and `checked_mul`.
- Shift only by less than the type's width. Use `std::rotl` to rotate.
- There is no general big-integer library. Code that needs a large number uses a fixed-size type of its own.

## 5. Containers and ownership

Choose a map by how it's used. Wrong choices here can make output change from run to run:

| Use | Container |
|---|---|
| Lookup only | `std::unordered_map` |
| Read through, in sorted order | `std::map` or a sorted `std::vector` |
| Read through, in the order items were added | `cb::OrderedMap` (`core/ordered_map.hpp`) |

**Never loop over an unordered map or set to make output or a decision.** The same rule covers sets: `std::set` if you loop
over it, `std::unordered_set` if you don't.

- Use `std::vector<T>` for lists, with `std::span<const T>` as a parameter.
- Use `std::optional<T>` for a value that may be missing, not `-1` or an empty string. File formats that define such a value are the exception.
- Use a `struct` with named members, not a tuple. Use `std::variant` only when a value can truly be one of several kinds.
- Use plain values by default and `std::unique_ptr` for trees. Use `std::shared_ptr` only when ownership is really shared. Large trees that are
  freed together can use `core/arena.hpp`.
- Work on L2, the shared program tree, through its typed nodes (`translate/ir.hpp`). Convert JSON only when reading or writing it. See [L2](../design/l2.md).
- For names that ignore case, use `text::IMap<V>`.

## 6. Errors

Every exception comes from `cb::Error` in `core/error.hpp`. Code relies on the **type**. The message is for people.

| Type | Meaning |
|---|---|
| `IoError`, `NotFoundError`, `AccessError` | A file or system call failed |
| `FormatError`, `TruncatedError`, `UnsupportedError` | A file is damaged, cut short, or of a kind that isn't supported |
| `ParseError` | Source or other text couldn't be read |
| `ToolError`, `TimeoutError` | An outside program failed or took too long |
| `EmulationError` | Emulated code failed in a way the run can't continue from |
| `UsageError` | A command or function was used incorrectly |
| `InternalError` | CodeBreaker has a bug. `CB_ASSERT(condition, "why")` throws it |

- **Throw** when the caller usually can't deal with the problem itself.
- Return **`Result<T>`** when failure is normal, such as when trying file formats. `CB_TRY` and `CB_TRY_ASSIGN` pass the error on.
- Return **`std::optional<T>`** when no reason is needed. Don't use `try` and `catch` for ordinary decisions.
- Catch everything only where one failure must not stop the rest: one function in a batch, a worker's job or the command
  dispatcher. Record the error, and never hide it.
- A new error type includes `CB_ERROR_BOILERPLATE(Type)`, so it keeps its type when it's copied.

| Exit code | Meaning |
|---|---|
| `0` | Success |
| `1` | The command ran and reports a failure |
| `2` | Incorrect use |
| `3` | Something requested wasn't found |
| `70` | A bug in CodeBreaker |

## 7. Regular expressions

Use the first choice that fits:

1. **Ordinary code**, which is usually faster and easier to read. Look in `core/text.hpp` first.
2. **A small lexer or parser**, if the pattern would really be splitting text into tokens.
3. **`cb::Regex`** (`core/regex.hpp`), for the few patterns that need one.

`cb::Regex` works on bytes, and `\w`, `\d` and `\s` match only ASCII. Each search has a step limit, so a bad pattern can't hang
the program: `try_search` returns an error at the limit, and `search` throws one. Compile each pattern once:

```cpp
static const cb::Regex re(R"(^\s*DESCRIPTION\s+'([^']*)')");
```

Don't use `std::regex` in new code. It's too slow for this work.

## 8. JSON and settings

- JSON uses nlohmann's library. `cb::Json` keeps keys in order, so saved files don't change for no reason.
- Read JSON into typed structs, and write it from them, in the module's `.cpp` file. Don't include `json.hpp` in a public header, because it
  makes builds slower. `CB_JSON_STRUCT` (`core/json_struct.hpp`) writes the conversion for simple structs.
- `base/config.hpp` reads the settings. Most modules get plain values from their caller instead of reading settings.
- A cache file has its own versioned binary format. Its key covers everything that can change the result.

## 9. Files

- Use `std::filesystem::path` for paths and join them with `/`. Convert them with `fs::to_text` and `fs::from_text`.
- `core/fs.hpp` adds reading, safe writing (`write_file_atomic`), mapped files, long paths, environment variables and temporary folders.
- Use `fs::ScopedTempDir` for temporary files. It's deleted when its scope ends, even after an error.
- File errors are reported as an `IoError`.
- CodeBreaker's working files stay in its state folder. Programs people study belong in their own work folders, so don't put a path to
  one in the code. See [What isn't in the repository](not-in-repo.md).

## 10. Processes

Start programs through `core/process.hpp`:

```cpp
process::ProcessResult r = process::run({.argv = {"wasm", "-zq", source},
                                         .cwd = work,
                                         .err = process::Capture::Merge,
                                         .timeout = std::chrono::minutes(5)});
std::string log = text::from_latin1(r.out);
```

- Pass a list of arguments, never one shell command. `quote_arg` follows Windows' quoting rules.
- Output is bytes. Decode it once, with the encoding that program uses.
- `run` throws only if the program can't start. `run_checked` also throws if it fails or times out.
- Each program runs in a group made just for it: a Windows job object, or a process group on Linux. A timeout stops only that group. **Never search for processes
  to stop, and never stop one by its name.**

## 11. Threads and state

- **Don't use mutable globals.** Keep state in an object that's created by the caller and passed down. Constant tables are fine.
- Use `ThreadPool`, `parallel_for` and `parallel_map` from `core/parallel.hpp`.
- `workers()` sets how many jobs run at once. It follows `CB_JOBS` and the `workers` and `low_load` settings, and CodeBreaker processes
  share the computer's job slots.
- One thread owns each emulator.
- Use a separate process when isolation matters: code that could crash its host, a memory limit, or an engine that can't
  safely share a process.

## 12. Commands and output

- Declare a new command with `core/cli.hpp`, which also writes its help. List it in `app/commands_catalog.inc`, which the command line and
  MCP server both use. Some older commands still read their own arguments.
- **Results go to stdout, and everything else goes to stderr.** Write results with `cb::out` and messages with `cb::log`.
- Output that other programs read is a promise: keep it byte for byte.
- `CB_LOG` sets how much is logged (`error`, `warn`, `info` or `debug`), and `CB_LOG_TIME=1` adds times.

## 13. Names and layout

| Item | Style |
|---|---|
| Types, and the values of an `enum class` | `PascalCase` |
| Functions, variables and struct members | `snake_case` |
| Private class members | `snake_case_` |
| Constants | `kPascalCase` |

- Each area is a folder in `src`. A module is usually `name.hpp`, `name.cpp` and `name_test.cpp`. Includes start from `src`:
  `#include "formats/pe.hpp"`.
- Namespaces follow folders, as in `cb::formats::pe`. Put helpers used by one file in an unnamed namespace.
- Includes must follow the layers described in the [SDK guide](../sdk/README.md). The `app.layers` test checks them.
- Start headers with `#pragma once`, and include only what their declarations need. Don't use `using namespace` in a header, or put
  large headers such as `json.hpp`, `<windows.h>`, Unicorn or SQLite in a public one.
- Split a large file by job, and keep one public header.
- Comments say **what the code does and why**, not what it used to be. Start each header by saying what the module is.
- `migration/.clang-format` sets the layout.

## 14. Tests

Tests sit beside the code and are all built into `cb_tests`:

```cpp
CB_TEST("formats.pe.exports", [] {
    CB_CHECK_EQ(image.exports().size(), 3u);
    CB_CHECK_THROWS_AS(TruncatedError, pe::Image::parse(short_file));
});
```

- Name a test `area.module.case`, and put its files in the `testdata` folder beside it.
- Test damaged input for each file reader: cut-short files, offsets past the end and very large counts.
- A golden file records the expected output. **Read every change to one before you accept it.**
- If a test needs a file that isn't in the repository, it skips itself when the file is missing. Find such files with `testing::local_input` or
  `beside_checkout`. A test never just returns when it can't run: it calls `testing::require(path, "what it is")` or throws
  `testing::Skipped("needs ...")`, so it is counted as skipped, with the reason. `cb_tests --strict` (or `CB_TEST_STRICT=1`) fails such a
  skip, to prove a machine has everything.
- `CB_REQUIRE_INPUTS` makes chosen skips fail on a machine that must have what they need. It lists phrases (comma-separated) that
  appear in a skip's reason: with `CB_REQUIRE_INPUTS="needs a JDK"`, a test that skips with "needs a JDK ..." fails. CI sets it
  (.github/workflows/build.yml) to what its runners provide: the JDK 21 on every job, and on the Linux job also the .NET SDK, g++ and
  objdump. The corpora, the games and the period toolchains are not on a runner, so their skips stay skips. Add a phrase there when a
  job gains a tool, and name a test's need the same way each time (`needs a JDK`) so one phrase catches them all.
- A proof or benchmark that runs only when asked reads its input with `testing::opt_in("CB_...", "what to set it to")`. The summary counts
  these apart from the missing ones, and `--strict` doesn't fail them.
- Use `fs::ScopedTempDir` for files, `testing::CapturedStd` to check output, `testing::rooted` for a path that only needs the right shape, and
  `CB_WINDOWS_ONLY("why")` for a test that only makes sense on Windows.
- If a result differs on purpose from the code it replaced, explain it in a `// DIVERGES:` comment in the test.
- Compare the speed of anything that runs often before and after a change. See [Speed](speed.md).

Run only what a change can affect:

| Command | What it does |
|---|---|
| `Build.cmd msvc Release cb_tests` | Builds the tests and what they need |
| `build\msvc\Migrated\bin\Release\cb_tests.exe --filter formats.pe` | Runs the tests whose names contain this text (`--filter formats.` is one area) |
| `Build.cmd msvc Release` | Builds everything, checks the rules and runs the components' tests |
| `python migration\Measure.py test --shards 8` | Runs every test of `cb_tests` in eight parts at once |

Only one build runs in a build folder at a time. A second one prints `waiting for another build in ... to finish` and starts when the
first ends. Two at once would cut ninja's log short, and the next build would then rebuild everything. The lock is in
`migration/build_lock.cmake`, and `cmake --build` takes it. Calling `ninja -C build` directly skips it, so don't.

> [!IMPORTANT]
> Check that your filter ran some tests. "0 passed, 0 failed" means it matched none. An empty filter runs everything.

Unit tests can't prove everything. Check a change to the decompiler, builder or judge on real programs too: results must stay the same, or
improve in the way you intended. Changes to the Windows 95 build also need the boot tests in [Making a release](releasing.md).

## 15. Build

`migration/Build.cmake` builds the whole program:

- Each area becomes a static library, such as `cb_core` or `cb_formats`. The libraries are linked into `codebreaker` and `cb_tests`.
- **To add a module,** put its files in an area's folder. CMake finds new files the next time it configures the build.
- **To add an area,** add a `cb_area(<folder>)` line and place it in the layers.
- Sources are compiled in batches (unity builds) with shared precompiled headers. If a file's names clash with another's, mark it
  `// cb-unity: alone`.
- `Build.cmd msvc Release codebreaker` builds the program alone, as `build\msvc\Migrated\bin\Release\codebreaker.exe`.
- Libraries from other projects are in `thirdparty/Bundled`, whose README lists their versions and licences.
- Tools to install and the first build are in [Contributing](../../CONTRIBUTING.md#setting-up).

Delete extra build folders when you've finished with them. Each one can be several gigabytes.

## 16. Decisions

Most were made on 2026-11-11, when CodeBreaker moved to C++. The numbers are cited in the code.

1. **Unicorn and Capstone are prebuilt DLLs**, kept beside `codebreaker.exe` and opened by one loader (`core/dynlib.hpp`).
2. **The solver is CodeBreaker's own**, `emulate/bit_solver` (2026-12-23). Until then it was Z3, a prebuilt DLL.
3. **The app is native C++** (2026-11-18): Win32, Direct2D and DirectWrite (GDI+ on older Windows), in `shells/CodeBreaker.App/src/app/window_*`. It doesn't use .NET, Qt or a web view. The app and
   `codebreaker convert` use the same conversion code, `app/convert`.
4. **PCRE2 isn't used.** Adding it would need measurements showing that `cb::Regex` is too slow.
5. **nlohmann's JSON types are forward-declared by hand**, in `core/json_fwd.hpp`.
6. **Saved files use CodeBreaker's own versioned formats.** The old Python formats aren't read.
7. **The code is C++20.**
8. **The source is in components** under `kernel`, `drivers`, `subsystems`, `sdk` and `shells`, and its namespace is `cb`.

The program doesn't use Python. The Python files that remain are test inputs, one-time generators and the SDK's Python sample.

## Review checklist

Send a change back if it adds any of these:

- A binary read without bounds checks, or an offset calculation that can overflow
- Output or a decision that depends on the order of an unordered map or set
- Mutable global state, or a cache with no clear owner
- A hidden error, or an exception that isn't a `cb::Error`
- `std::regex`, or a `cb::Regex` built in a loop
- A shared pointer without shared ownership, or an integer type that doesn't fit the value
- A direct Windows call in portable code
- A changed golden or result that nobody has reviewed or explained
- Code that's slower without a good, measured reason
- A fixed path to a program being studied, or a private or copyrighted file

The full record, including the move from Python, as of 3.0.0:
[CPP_DESIGN.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/CPP_DESIGN.md).
