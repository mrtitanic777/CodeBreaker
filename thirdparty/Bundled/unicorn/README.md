# Unicorn 2.1.4: licence and source

CodeBreaker ships `unicorn.dll` (in `src/third_party/bin/` and in the downloads' `bin\`) unmodified. It is the
64-bit Windows build of [Unicorn](https://github.com/unicorn-engine/unicorn) 2.1.4 from the official `unicorn 2.1.4`
Python wheel (`unicorn-2.1.4-cp37-abi3-win_amd64.whl`, published 2025-09-09). CodeBreaker loads it at run time
(`cb::DynLib`); nothing of Unicorn is compiled into CodeBreaker's own programs.

| | |
|---|---|
| Version | 2.1.4, tag `2.1.4`, commit `8028ec436f2d9376525352dd38ed9ed6b9f6be10` |
| Licence | GNU General Public License version 2 (`COPYING`). Parts carry their own licences: `COPYING.LGPL2`, `COPYING_GLIB` (the glib-derived part), `qemu-COPYING.LIB` and `qemu-LICENSE` (QEMU's per-file licences) |
| Authors | `AUTHORS.TXT`, `CREDITS.TXT` |
| `unicorn.dll` SHA-256 | `010d85dce84b8f6ffaec3d5420f1b5f7768f859eb831be574c7da23e656ee8f1` |
| Source | `unicorn-2.1.4-source.zip` in this folder: `git archive` of the commit above, SHA-256 `6a5aa8aebc8488b62c4f2fb8da3bb30cc40ebfb9a00998ea49991b04579d4874` |

## How the DLL was built

By Unicorn's own release workflow at that tag (`.github/workflows/build-wheels-publish.yml`, inside the source archive):
`bindings/python/setup.py` runs

```
cmake -B build_python -DCMAKE_BUILD_TYPE=Release -DUNICORN_BUILD_TESTS=off -G "Visual Studio 17 2022" -A x64
msbuild unicorn.sln -p:Configuration=Release
```

with all ten architectures (the default `UNICORN_ARCH` list). The archive holds everything that goes into the DLL:
`uc.c`, `list.c`, `include/`, `qemu/`, `glib_compat/`, `msvc/`, `cmake/` and `CMakeLists.txt`. Its one submodule
(`docs/Unicorn_Engine_Documentation`) is documentation and is not compiled.

## Written offer

The complete corresponding source of `unicorn.dll` is `unicorn-2.1.4-source.zip`: in this folder of
the repository, and in the "Source code" that every release has beside its downloads
(https://github.com/mrtitanic777/CodeBreaker/releases). For at least three years after the last CodeBreaker release that contains
`unicorn.dll`, anyone may also ask for a copy of that source on a physical medium, for no more than the cost of
making and sending it, by opening an issue at https://github.com/mrtitanic777/CodeBreaker/issues.
