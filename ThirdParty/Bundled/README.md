# src/third_party

Everything here is somebody else's code, copied into the tree (nothing is downloaded by the build). The program
that needs each piece, its version and its licence. This is the one table of them: `NOTICE` and the other
READMEs link here instead of repeating it.

A licence text for each piece sits beside it, except nlohmann/json, whose MIT licence is in its header.

| Piece | Where | Version | Licence | Used by |
|---|---|---|---|---|
| nlohmann/json | `nlohmann/json.hpp` | 3.10.5 | MIT | `core/json` (the one JSON library; `cb::Json` = `ordered_json`) and the Xbox 360 LIVE client (`src/xbox360/runtime/system/live`) |
| Unicorn (prebuilt DLL) | `bin/unicorn.dll`, headers `include/unicorn/` | 2.1.4 (library reports 2.1) | GPL-2.0 (the project's `COPYING` at tag 2.1.4; the C headers say LGPL-2). Licence files, authors, source and written offer: `unicorn/` | `core/unicorn_api` -> `emulate` |
| Capstone (headers and tables only) | headers `include/capstone/`; tables generated from its source into `src/decompile/engine/capstone_*.inc` | 5.0.7 | BSD-3-Clause, with code under the LLVM Release License (`bin/capstone-LICENSE.txt`, `bin/capstone-LICENSE_LLVM.txt`, `bin/capstone-CREDITS.txt`) | `core/capstone_api` (answered by CodeBreaker's own disassembler, `decompile/capstone_provider`; no Capstone library since 2026-12-17) |
| SIMDe | `simde/` | 0.8.4 | MIT (`simde/COPYING`) | the runtime's `ppc_context.h` (src/xbox360/runtime/ppc_shared) and every program the Xbox 360 recompiler writes. Came with XenonRecomp; kept here when XenonRecomp was retired on 2026-12-06 |
| Z3 (prebuilt DLL) | `bin/libz3.dll`, headers `include/z3/` (the C headers only, not `z3++.h`) | 5.3.2 | MIT, Microsoft Corporation (`bin/z3-LICENSE.txt`) | `core/z3_api` -> `verify` |
| SQLite | `sqlite/` | 3.54.1 | Public domain (`sqlite/README.md`) | the program database (static library `cb_sqlite3`) |
| zlib | `zlib/` | 1.3.1 | zlib licence (`zlib/LICENSE`, and the notice at the top of `zlib/zlib.h`) | MSZIP and `crc32()` (`zlib/zcrc32.c`); static library `cb_zlib`, shared by the program and the decompiler engine |

## The prebuilt DLLs

`unicorn.dll` and `libz3.dll` were copied on 2026-11-11 from the folders of the Python packages
already installed on the build machine (`unicorn 2.1.4`, `z3-solver 5.3.2.0`; local copy, no
download). (`capstone.dll`, copied with them, was removed on 2026-12-17: CodeBreaker's own disassembler answers the Capstone API.) They are the official release builds the wheels carry. The decision (docs/development/cpp-guide.md, section 16,
items 1 and 2) is that the program ships them next to `codebreaker.exe` and loads them through `cb::DynLib`
(`core/dynlib.hpp`); nothing is ever read from Python's `site-packages` again. The CMake build copies them
beside every executable that loads them (`cb_copy_prebuilt_dlls`).

| File | SHA-256 |
|---|---|
| `bin/libz3.dll` | `52971ece5c1f5fb0ced6ff1d451f1f8e36320c29056d17dd76ef66cec5a8e8b2` |
| `bin/unicorn.dll` | `010d85dce84b8f6ffaec3d5420f1b5f7768f859eb831be574c7da23e656ee8f1` |

Notes:

* **Capstone's version changed.** The old native decompiler (WT_CAPSTONE) was written against Capstone 4.0.2; the
  headers in `include/capstone/` are the 5.0.7 ones, so `cs_insn` and the per-arch detail
  structs are the version-5 layout. Code ported from the 4.x era must be checked against these headers.
* **Unicorn is GPL-2.0.** Its README and `COPYING` at tag 2.1.4 say so; only its C headers say LGPL-2. An earlier version of this
  page called the DLL LGPL-2, which was wrong. CodeBreaker loads it as a separate DLL. It is shipped unmodified, with its licence
  beside it (`bin/unicorn-LICENSE.txt`) and its complete source, licence files and a written offer in `unicorn/`
  (`unicorn-2.1.4-source.zip`, the `git archive` of tag 2.1.4); both go into every download. Do not link it statically.
  If the DLL is ever replaced, replace the source archive and the README in `unicorn/` with the new version's.
* **Z3 needs the Visual C++ runtime** (`msvcp140*.dll`, `vcomp140.dll`); the wheel carries its own copies beside
  `libz3.dll`, but any machine with the VC++ redistributable has them. If the shipped folder must stand alone, copy
  those DLLs beside the exe as well (not done: the build machine has them).
* To update a library: replace the DLL and the matching `include/<name>/` headers together, update the table and
  the hashes above, and run `cb_tests --filter core.unicorn` (and `core.z3`): each runs one real
  job through the API table, so a header/DLL mismatch fails there.

## How a library is loaded

`DynLib::load_beside_exe("unicorn.dll")` looks in, in order: the executable's directory, its `third_party/bin`
subfolder, the directory in the `CB_THIRD_PARTY_BIN` environment variable, and this folder's `bin/` (compiled in,
so a test run from the build tree works). A missing DLL is a `NotFoundError` that lists the places searched; a
DLL older than the API table in `core/<name>_api.hpp` fails at load with the name of the missing function.
