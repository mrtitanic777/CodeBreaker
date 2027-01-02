# Scripts

## Purpose

The gate, packaging, the Linux build, clean-up, the pre-push check, the SDK's scripts and its baselines. The build is `Build.cmd` at
the root, and `tools/Scripts/src/Measure.py` runs the unit tests on their own.

| In `src/` | What it does |
|---|---|
| `gate.cmd` | The gate: builds, runs what the change can affect (`--full`: everything), the window's screenshots and the SDK samples |
| `package_release.cmd` | Makes a release's Windows ZIP, both programs in one, from the commit and what is built ([releasing](../../docs/development/releasing.md)) |
| `build_linux.sh` | Builds CodeBreaker on Linux ([guide](../../docs/guides/linux.md)) |
| `package_linux.sh` | Makes a release's Linux ZIP from the commit and the built program |
| `package_updates.cmd` | Makes the ZIP files that CodeBreaker 4.0.0 to 4.0.3 for Windows update themselves with |
| `package_program.sh` | Makes `CodeBreaker-linux-x64`, CodeBreaker as one file for Linux, the same way |
| `package/` | `files.txt`: the files the program reads, all that a download holds besides the programs; and the downloads' `README.txt` |
| `linux/` | What that ZIP and build need: `install.sh` (the menu entry), the icon, `older_glibc.c` (for older systems) |
| `clean_builds.cmd` | Deletes build output that can be made again; `--dry-run` only lists it. It never touches `build/msvc` or follows a link |
| `prepush.sh`, `hooks/` | The check before a push. Turn it on with `git config core.hooksPath tools/Scripts/src/hooks` |
| `sdk/samples.cmd` | Installs the SDK, builds the samples against it and compares what they print |
| `sdk/reference.cmd` | Writes the SDK's reference pages from its headers |
| `sdk/inventory.py`, `sdk/report.py` | List what each area of the code uses of the others |
| `sdk/abi_baseline.txt`, `sdk/layer_baseline.txt` | Read by the SDK's and the app's tests |
| `speed/x86prof.cmd` | Builds the instruction reader's profiler ([speed](../../docs/development/speed.md)) |
| `speed/flame.cmd` | Builds the tool that draws what a run costs, processor, memory, disk and graphics, as flame graphs ([speed](../../docs/development/speed.md)) |
| `prof_sampler.cpp`, `check_png.ps1`, `disk_guard.cmd` | Pieces the other scripts use |

## Exports

None: scripts and data files only.

## Dependencies

Decompiler.lib
