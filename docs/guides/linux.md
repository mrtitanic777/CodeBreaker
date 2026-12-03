# CodeBreaker on Linux

How to build and test CodeBreaker on 64-bit Linux, and what doesn't work there yet.

> [!NOTE]
> Linux support is **experimental**. Releases are for Windows only, and GitHub doesn't test Linux yet. The results below are from
> Ubuntu 24.04 in WSL on 2026-11-18. Linux hasn't been tested since, including with 3.0.0.

## Build it

You need Git, CMake 3.20 or newer, Ninja, a C++20 compiler and OpenSSL's development files (`libssl-dev`). GCC 13 is the only
compiler that has been tested.

**1. Build Capstone and Unicorn.** CodeBreaker needs Capstone **5.0.7** and Unicorn **2.1.4**. Ubuntu's packages are different versions and
don't work properly. Build Capstone from CodeBreaker's folder:

```bash
git clone --depth 1 --branch 5.0.7 https://github.com/capstone-engine/capstone.git work/linux-deps/src
cmake -S work/linux-deps/src -B /tmp/capstone -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=ON \
  -DCAPSTONE_BUILD_TESTS=OFF -DCAPSTONE_BUILD_CSTOOL=OFF -DCMAKE_INSTALL_PREFIX="$PWD/work/linux-deps/prefix"
cmake --build /tmp/capstone && cmake --install /tmp/capstone
```

Build and install Unicorn 2.1.4 to the same `prefix` folder. CodeBreaker looks for the libraries in `work/linux-deps/prefix/lib` and
copies them beside its programs. To use another folder, set `CB_LINUX_DEPS` when you run CMake.

**2. Build CodeBreaker:**

```bash
cmake -S src -B work/linux-build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build work/linux-build -j4
```

**3. Run it** with its working files on a Linux drive. The database doesn't work on Windows drives in WSL, such as `/mnt/c`:

```bash
CB_STATE=/tmp/codebreaker work/linux-build/codebreaker --help
```

## Test it

Run one area at a time:

```bash
work/linux-build/cb_tests --filter "formats."
```

On 2026-11-18, **6,572 tests passed and 5 failed** across all 27 areas at that time, with no crashes. Two of the failures are known by name: the MCP tests
`reading_what_was_made` and `one_function_is_decompiled_now_as_recorded`. The old record doesn't name the other three. Some Windows-only tests
count as passed without running, because they use `CB_WINDOWS_ONLY`.

## How the code stays portable

Other code uses `src/core` for anything that differs between systems. These headers don't contain Windows or Linux types. Where the code
is very different, files ending in `_win.cpp` and `_posix.cpp` hold each version.

| Header | What it covers |
|---|---|
| `fs.hpp`, `random_file.hpp` | Files, folders, mapped files, temporary folders and environment variables |
| `file_lock.hpp` | Locks shared between processes |
| `process.hpp` | Starting programs, reading their output and stopping them after a time limit |
| `dynlib.hpp` | Loading Unicorn, Capstone and Z3 |
| `sys.hpp` | Terminals, time, memory, processor use and priorities |
| `socket.hpp` | TCP connections |
| `crypto.hpp` | Hashes, encryption and random data, using Windows CNG or OpenSSL |

In code outside `core`:

- Don't include `<windows.h>`, or use wide strings or Windows' `_w` functions.
- Don't make paths with drive letters or backslashes, and don't call `cmd`.
- If an area must use Windows directly, keep it in a matching `_win.cpp` file and add a `_posix.cpp` one.

Some code outside `core` still uses Windows directly. That includes the app's window, which only works on Windows. Other code
*describes* Windows programs, which is fine on any system.

Programs the tests start keep names ending in `.exe` on Linux, such as `cb_worker_probe.exe`, but they're ordinary Linux programs.

## What's next

1. Build and test the current version again, and fix or explain each failure.
2. Make the DOS engine work (`src/exact/emu/dosexec`). It's Windows-only, so old DOS compilers can't run on it.
3. Add Linux versions of the build and test scripts in `tools`.
4. Have GitHub build and test every change on Ubuntu.
5. Test features that need outside programs, such as starting Windows 95 in QEMU.

The full record, including the 2026-11-14 list of Windows-only code, as of 3.0.0:
[LINUX.md](https://github.com/mrtitanic777/CodeBreaker/blob/v3.0.0/docs/LINUX.md).
