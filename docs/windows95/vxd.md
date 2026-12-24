[Documentation](../README.md) / Windows 95

# Drivers (VxDs)

How CodeBreaker rebuilds Windows 95's virtual device drivers (VxDs) and tests them by booting Windows. For where the drivers stand
among the other Windows 95 work, see [the Windows 95 page](README.md).

A VxD is a ring 0 driver: it runs inside Windows 95's kernel layer. The drivers are LE files (a 32-bit format for drivers) in
`WINDOWS\SYSTEM` and `IOSUBSYS`, plus the bundle `VMM32.VXD` (a "W3" or "W4" file that holds many drivers).

## At a glance

| Question | Answer |
|---|---|
| Do the drivers rebuild? | All 222 re-assemble to the original bytes from their kit-macro source (903 of 903 objects), per the audit of 2026-11-27 |
| Do they boot? | 13 of 222 (12 drivers and VMM) were rebuilt and booted to the desktop on 2026-10-28 (not repeated since); the other 209 never booted rebuilt |
| How is it tested? | `codebreaker vxd boot` puts rebuilt drivers into a copy of an installed Windows 95 disk and boots it in QEMU |
| Biggest limit | Routines are named `sub_<object>_<offset>` unless a symbol file named them, and 9% of code lines are `db` |

## The tools

`codebreaker vxd` lists the tools; their code is in `Subsystems/Source/src/vxd/`.

| Tool | What it does |
|---|---|
| `idiom` | writes a driver as source in the driver kit's macro form (`Declare_Virtual_Device`, `Begin_Control_Dispatch`, `VMMcall`) |
| `tree` | the same, one source file per segment, built back object by object |
| `masm`, `link` | assemble and link a driver's source with the period tools, and compare it with the original |
| `from-source`, `owbuild` | a loadable driver from the source; `owbuild` uses OpenWatcom's assembler and linker only |
| `finalize` | adds what Windows' loader needs and the linkers leave out (see the note below) |
| `disassembly`, `corpus`, `loadable-corpus` | the driver's code as a reader sees it; a whole folder through `masm` or `from-source` |
| `boot` | puts rebuilt drivers into a copy of an installed Windows 95 disk and boots it (below) |

`finalize` adds fix-ups grouped as Microsoft's LINK groups them, the real-mode entry, flags and the version resource.

A loadable driver can also be written straight from the recovered disassembly: `build_le` and `build_w3`
(`Subsystems/Source/src/vxd/le_writer.cpp`) write the file through the LE writer in `Drivers/Formats.Windows/src/le.cpp`.

## Does Windows start with it? `vxd boot`

The last test of a rebuilt driver is the machine: Windows 95 loads it and reaches its desktop.

```powershell
codebreaker vxd boot --drivers vtd,vpicd --vmm32            # rebuilt with build_le and build_w3
codebreaker vxd boot --drivers vtd,vpicd --vmm32 --retail   # the corpus originals: the baseline
codebreaker vxd boot --drivers vtd,vpicd --vmm32 --bisect   # on a failure, find the drivers that fail
codebreaker vxd boot                                        # the disk as it is, with the boot log on
```

Other options: `--disk IMAGE`, `--wait SECONDS` (default 300) and `--tag NAME`. A run does this:

1. **Builds** each named driver (a corpus file name, extension optional). With `--vmm32` it also builds the corpus `VMM32.VXD`
   (VMM alone). `--retail` takes the corpus files as they are.
2. **Copies the installed disk** into a run folder of its own and writes the files into the copy (`Drivers/Formats.Media/src/media`, no WSL tools
   needed). A driver the corpus keeps in `WINDOWS\SYSTEM` goes to `WINDOWS\SYSTEM\VMM32\NAME.VXD`, where Windows loads it in place
   of the copy inside the installed bundle.
   - The corpus `VMM32.VXD` holds VMM alone, so every other driver of the installed bundle is put there too (the corpus original).
   - `MSDOS.SYS` gets `BootLog=1` and `AutoScan=0` (every run stops the machine uncleanly, and ScanDisk would run first).
3. **Boots the copy** in QEMU (setting `qemu`), with no window, at below-normal priority, one machine. The screen is read every 4
   seconds.
   - **PASS:** the desktop (mostly Windows' teal, whatever box is on it, or a taskbar) on three screens running.
   - **FAIL:** a blue screen for 30 seconds; a text or black screen after Windows' own screens ("Windows protection error"); a
     timeout; QEMU exiting.
4. **Reads `BOOTLOG.TXT`** from the copy and prints, for each driver named, what it says: `LoadSuccess` through
   `INITCOMPLETESUCCESS`, the phase it stopped in, or that it was never loaded. Then it deletes the run folder.
   - The last screen and the log are kept per tag as `vxdboot/shots/<tag>.png` and `<tag>.bootlog.txt` in the state folder
     (`rebuilt` or `retail` unless `--tag` says otherwise).
   - A run's copy that a kill left behind is swept by the next run once it is a day old.

`--bisect` boots each half of a failing set, then the halves of a failing half, down to the drivers that fail alone (or the group
that fails only together).

### The disk

The setting `win95_installed_hd` (or `--disk`) names a raw disk image with Windows 95 installed. It is only read. Set it, or pass
`--disk`: the built-in default is a fixed path from the development PC. Each run needs the image's size free, plus `min_free_gb`.

> [!NOTE]
> The image the full install leaves already holds FIX95CPU's drivers in `WINDOWS\SYSTEM\VMM32`. Without them a fast host stops at
> "While initializing device IOS: Windows protection error", whatever drivers are put in (a timing-loop fault), so a run never
> replaces them.

**What the test cannot see.** `DRVSPACX` (no DriveSpace volume) and `VDHCP` (no network) are never loaded on that machine. They are
written and the run passes, but `BOOTLOG.TXT` never names them, and the report says so.

## Results, 2026-10-28

The twelve drivers whose bytes changed when `write_image`, `build_le` and `build_w3` began storing pages at their page-map number
(drvspacx, dosmgr, ifsmgr, shell, vdhcp, vdmad, vfat, vmpoll, vpicd, vtd, vtdapi, vxdldr), and `VMM32.VXD`:

| Run | What was put in | Verdict |
|---|---|---|
| `vxd boot` | nothing (BootLog and AutoScan only) | PASS |
| `--retail --vmm32 --drivers <the 12>` | the originals: VMM32 (VMM alone) and 31 bundle drivers as files | PASS, desktop at about 100 s |
| `--vmm32 --bisect --drivers <the 12>` | all 13 rebuilt, plus the 31 originals | PASS, desktop at 40 to 50 s |
| a VPICD with its pages filled with `int3` | a check that a broken driver fails | FAIL ("built with an old beta version of Windows DDK") |

In the rebuilt run `BOOTLOG.TXT` shows 42 drivers loaded from `VMM32\`, so the rebuilt VMM-only `VMM32.VXD` was the one running.
Each rebuilt driver reached `INITCOMPLETESUCCESS`, except DRVSPACX and VDHCP (never loaded). Two lines fail in every run, on the
untouched disk too: `LoadFailed = vshare` and `INITCOMPLETEFAILED = SDVXD`.

## Status

- All 222 drivers re-assemble to the original bytes from their kit-macro source (903 of 903 objects), per the ledgers of the
  2026-11-27 audit; they were not re-run for this page.
- 13 of the 222 (the 12 above and VMM) have been rebuilt and booted to the desktop. The other 209 never booted rebuilt.
- The source reads as driver-kit code at its dispatch and service calls, but routines are named `sub_<object>_<offset>` unless a
  symbol file named them, labels are `loc_`, and 9% of the code lines are `db` for encodings the assembler would not reproduce.
  Naming them from the service tables is open work ([the Windows 95 page](README.md#open-work-ranked)).
