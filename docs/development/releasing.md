[Documentation](../README.md) / Development

# Making a release

Versions are `MAJOR.MINOR.PATCH`: a patch fixes problems, a minor release adds commands or platforms, a major release changes what existing
commands do or write. The SDK has its own version ([SDK guide](../sdk/README.md)).

> [!IMPORTANT]
> Never take down a download until its replacement is ready. Never move a published tag or replace its files without the
> project owner's approval.

## 1. Update the version

1. In `CHANGELOG.md`, rename **Unreleased** to the new version and date, and add a new, empty **Unreleased** above it.
2. Change `kVersion` in `kernel/Runtime/include/core/version.hpp`, the four version values in `shells/CodeBreaker.App/src/app/codebreaker.rc`,
   and `tools/tests/exe_gate/golden/version.txt`.
3. Change the version in the MCP server's tests and saved results:
   - `shells/CodeBreaker.App/tests/ui/mcp_server_test.cpp` and `mcp_services_test.cpp`
   - `shells/CodeBreaker.App/tests/ui/testdata/mcp_python.golden.json`
   - `tools/tests/exe_gate/golden/mcp-session.txt`
4. Check the README's version, download size, screenshots and limits.
5. If the SDK's version (`sdk/CodeBreaker.Sdk/include/cb/version.h`) changed, add a `# <SDK version>` section to
   `tools/Scripts/src/sdk/abi_baseline.txt` listing every function the headers export that the file does not list yet. The `sdk.abi` test
   then fails if a later change removes one.
6. Commit these together.

## 2. Test it

```powershell
tools\Scripts\src\gate.cmd --full
```

This builds CodeBreaker and runs every unit test, command case, SDK sample and screenshot check. Read the result at the end of the log, and
compare failures with `tools/tests/exe_gate/known_failures.txt`. **Push only after you've read the passing result.** Then wait for all of
GitHub's builds (MSVC, Clang, GCC and Linux).

If the Windows 95 build has changed since it last passed, also start Windows 95 from the rebuilt modules. That build uses the code in
`subsystems/Build`, `subsystems/Decompiler`, `subsystems/Emulator/src/windows16*`, `subsystems/Verify/src/gate16` and `config/build`, along
with OpenWatcom.

| Change since the last pass | Run |
|---|---|
| None | Nothing |
| Small | `codebreaker regress all15 --runs 1` |
| Large | All four below (about three hours) |

```powershell
codebreaker regress all15 --runs 2
```

```powershell
codebreaker regress setup --runs 2
```

```powershell
codebreaker regress install --runs 2
```

```powershell
codebreaker regress slow
```

## 3. Package it

```powershell
.\Build.cmd msvc Release
```

```powershell
.\Build.cmd gcc32 Release codebreaker CodeBreaker.Start.exe cb_window_starter Discovery.exe
```

```powershell
tools\Scripts\src\package_release.cmd X.Y.Z
```

This makes `build\release\CodeBreaker-X.Y.Z.zip`, the one download for Windows. It holds the 64-bit and the 32-bit program and the starter
that picks one ([USB stick](../guides/usb.md)), and no source code: besides the programs only the files they read, built into
`Core.dll`. `tools/Scripts/src/package/files.txt` lists them, `licenses.txt` the licenses that become `LICENSES.txt`, and `loose.txt`
what stays a file of its own; all are taken from the **commit**. When a program starts reading another file of the repository, add it to
`files.txt`, and read it with `core/fs.hpp`: `std::filesystem` and `ifstream` don't look into `Core.dll`. What a compiler or another
program must find on the disk goes through `base/shipped.hpp`, which unpacks it. The C++ among them is what gets compiled into converted
programs. The 64-bit `decompiler.exe` is made again, optimized by a
profile of itself (about two minutes, [speed](speed.md)). Packaging stops if:

- a program or a listed file is missing
- a program doesn't start, or is not version X.Y.Z
- the package contains a `.key` file, or anything but the README in `keys`
- the optimized `decompiler.exe` answers otherwise than the built one

### As one file

The next release's Windows download is one program instead of the ZIP ([why](../design/kernel.md#two-forms-from-one-source)):

```powershell
.\Build.cmd msvc Release CodeBreaker.One.exe codebreaker
```

```powershell
.\Build.cmd gcc32 Release CodeBreaker.One.exe
```

```powershell
tools\Scripts\src\package_program.cmd X.Y.Z
```

This makes `build\release\CodeBreaker.exe` and `CodeBreaker-32-bit.exe` (Windows XP and later), with the files it reads and every license in it (`CodeBreaker version --licenses`, or Licenses in
the window's list of commands). It needs no `unicorn.dll`: CodeBreaker's own x86 machine gives the same verdicts (WCOMMDLG.DLL rebuilt
both ways at the same moment: the same report, in 274 s against 268 with it). It stops if the 32-bit program asks Windows for a function that XP lacks
(`package/xp_imports.txt`): XP would not start it. **The files' names never change**: a copy people have finds the
new one by it, downloads it, checks its SHA-256, starts it once as a test, and only then takes its place. If anything fails the old one stays.
Try that with a server of your own and `CB_UPDATE_FROM` ([environment](../reference/environment.md)) before you publish.

### The Linux download

The Linux download is made by GitHub's Linux build of the same commit, once its tests pass. Fetch it from that run:

```powershell
gh run download RUN-ID --name CodeBreaker-linux-x64 --dir build\release
```

`tools/Scripts/src/package_linux.sh X.Y.Z` makes the same on a Linux computer after `build_linux.sh`. It stops if a program needs a C library newer
than glibc 2.34, or a library that desktops don't have and the package doesn't hold.

Before you publish:

1. Unzip the package somewhere **outside the repository**, then try the app and a conversion.
2. Search it for private keys, product keys and other files that shouldn't be shared. **Show only file names, never the matching text.** First
   check that the search finds a known example.
3. Read its README and check that its links work.
4. Write down each ZIP's SHA-256:

```powershell
Get-FileHash build\release\CodeBreaker-X.Y.Z*.zip
```

## 4. Publish it

Write a **short** page for the release in `NOTES.md`; don't paste in the changelog. Include:

- one sentence about CodeBreaker, a download button and the download size
- setup steps and important warnings
- a short summary of what's new, with a link to the full changelog
- known problems, and the ZIP's SHA-256

Copies people already have read this page to tell them about the release (`shells/CodeBreaker.App/src/app/update.cpp`), so:

- the summary goes under a heading that says **What's new**, as a table or a list; that part is shown in CodeBreaker's window
- the ZIPs keep their names, and the tag is `vX.Y.Z`
- the release is marked as the latest
- a release whose files were replaced under the same number is **not** noticed: give fixes a new number

GitHub keeps every line break in release notes, so put each paragraph on one line. Then:

```powershell
git tag -a vX.Y.Z -m "CodeBreaker X.Y.Z"
```

```powershell
git push origin vX.Y.Z
```

```powershell
gh release create vX.Y.Z build\release\CodeBreaker-X.Y.Z.zip build\release\CodeBreaker-X.Y.Z-linux-x64.zip --title "CodeBreaker X.Y.Z" --notes-file NOTES.md --latest
```

## 5. Check it

1. Open the release page and **look at it**, including the sections that open and close. If GitHub shows an old copy, add `?v=2` to the
   address.
2. Download each ZIP without signing in, and compare its SHA-256.
3. Download GitHub's source ZIP and `.tar.gz`, and search them for private files too.
4. Check that the README's download link works.
5. In a copy of the version before, run `codebreaker update` and try the updated program.

When everything matches, delete `build\release`.
