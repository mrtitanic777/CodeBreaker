# Scripts

## Purpose

Scripts that came from the first repository's `tools/` folder, and the SDK's baselines. The build is `Build.cmd` at the root, and
the tests run with `Migration/Measure.py`; neither is here.

| In `src/` | State |
|---|---|
| `speed/x86prof.cmd` | Works: builds the x86 reader's profiler ([speed](../../docs/development/speed.md)) |
| `sdk/abi_baseline.txt`, `sdk/layer_baseline.txt` | In use: the SDK's and the app's tests read them |
| `prof_sampler.cpp`, `check_png.ps1`, `disk_guard.cmd`, `vcvars.cmd`, `replace_running.cmd` | Pieces the other scripts use |
| `gate.cmd`, `package_release.cmd`, `build_linux.sh`, `clean_builds.cmd`, `prepush.sh`, `hooks/`, `sdk/*.cmd`, `sdk/*.py` | Not ported: written for the first repository's `src/` and `build/` folders, and don't work here yet |

## Exports

None: scripts and data files only.

## Dependencies

None.
