# Contributing to CodeBreaker

Thank you for wanting to help. CodeBreaker takes programs back to readable source and proves the source right by
running it beside the original; every change is held to the same standard: it builds, it is tested, and it does not
change what the judge decides unless that is the point of the change.

## Before you start

- Everyone taking part is expected to follow the [Code of Conduct](CODE_OF_CONDUCT.md).
- Bugs and ideas go in the issue tracker. Say what helps: the file, the command, and what you expected.
- Read the [README](README.md) for what CodeBreaker does and how it is laid out, and
  the [roadmap](docs/development/roadmap.md) for where it is going. If you plan something large, open an issue first so it
  can fit the roadmap.
- New platforms: [Adding a platform](docs/development/adding-a-platform.md) is the lane interface, with worked examples and a checklist; a lane is one registration object
  (`register_lane({...})` in its own `subsystems/Engine/src/machine_<name>.cpp`) and one line in `subsystems/Engine/src/lane_list.cpp`.
- C++ style: the [C++ guide](docs/development/cpp-guide.md). Every other document is in the [documentation index](docs/README.md).

## Setting up

You need Windows 10 or 11 (x64), Git, CMake and Ninja, and a C++20 compiler: MSVC (Visual Studio 2022 or 2026),
Clang (`clang-cl`) or GCC (MinGW-w64). The Java lane needs JDK 21.
The program does not need Python. The Python files that remain are test inputs, one-time generators and the SDK's Python sample.

```powershell
.\Build.cmd msvc Release
```

This builds everything into `build\msvc`, checks [the rules](RULES.md) and runs the components' tests. The program is
`build\msvc\Migrated\bin\Release\codebreaker.exe`. To build one target, name it: `.\Build.cmd msvc Release cb_tests`.

Copy `settings.example.json` to `settings.json` and point it at your tools; `codebreaker settings` shows what was
found. Copyrighted inputs (original binaries, period compilers) are never in the repository: see
[what isn't in the repository](docs/development/not-in-repo.md). Tests that need them look in `test-inputs/` or in checkouts beside
this one, and skip themselves when they are not there.

CodeBreaker's changes to OpenWatcom are on the `codebreaker` branch of
[mrtitanic777/open-watcom-v2](https://github.com/mrtitanic777/open-watcom-v2); build OpenWatcom from that branch.

## Making a change

- **C++ only, idiomatic and typed.** CodeBreaker is C++20, with no Python in the program (the window is Win32 with Direct2D, or GDI+ on older Windows, in `shells/CodeBreaker.App/src/app/window_*`).
  New code uses the portable layer in `kernel/Runtime` (`cb::fs`, `cb::process`, `cb::dynlib`,
  ...), not the Windows API directly, so it can build on Linux too.
- **Every compiler.** Code must compile with MSVC (warnings are errors), clang-cl and GCC. `.\Build.cmd all Release` builds all three.
- **Tests with the component.** A change comes with `*_test.cpp` tests in its component's `tests/` folder; inputs go in
  `tests/testdata/`. Tests that need a file that is not in the repository skip themselves without it.
- **Comments say what the code does and why,** not its history.
- **Behaviour is proven, not assumed.** A change to the decompiler, the builder or the judge must leave verdicts the
  same unless changing them is the point; say which and show it (the same `measure` output before and after, or the
  milestone regression for the Windows 95 lane).
- **Fix bugs where they are.** A wrong behaviour is fixed, not preserved for compatibility.

## Before you open a pull request

```powershell
.\Build.cmd msvc Release
```

```powershell
python tools\Scripts\src\Measure.py test --shards 8
```

Read every failure. A test that failed before your change does not count against it, but say so. Commit `INDEX.md` and
`index.json` when the build rewrites them.
Changes to the Windows 95 modules also need `codebreaker regress all15 --runs 2` (and `setup` / `install` where they
are touched).

Add a line to `CHANGELOG.md` under **Unreleased** for anything a user would notice. Keep a commit to one change, with a
message that says what changed and why.

## Platforms and test programs

A new platform is proven with real programs: open-source software with published source and a licence that allows it
(homebrew for consoles), kept outside the repository and listed in
[tested software](docs/guides/tested-software.md) with its source and licence. Never add retail games or other
copyrighted binaries to the repository.

## Licence

By contributing, you agree that your contribution is licensed under the [Apache License 2.0](LICENSE), as the rest of
CodeBreaker is.
