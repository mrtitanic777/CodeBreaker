# Making a release

How to test, package, publish and check a CodeBreaker release.

Versions are `MAJOR.MINOR.PATCH`. A patch fixes problems, a minor release adds commands or platforms, and a major release changes
what existing commands do or write.

> [!IMPORTANT]
> Never take down a download until its replacement is ready. Never move a published tag or replace its files without the
> owner's approval.

## 1. Update the version

1. In `CHANGELOG.md`, rename **Unreleased** to the new version and date. Add a new, empty **Unreleased** section above it.
2. Change the four version values in `shells/CodeBreaker.App/src/app/codebreaker.rc`, and what `version` prints: `ShowVersion` in
   `shells/CodeBreaker/src/Shell.cpp` and `tools/tests/exe_gate/golden/version.txt`.
3. Change the MCP server's version, its tests and its saved results:
   - `shells/CodeBreaker.App/src/ui/mcp_symbols.cpp`
   - `shells/CodeBreaker.App/tests/ui/mcp_server_test.cpp` and `shells/CodeBreaker.App/tests/ui/mcp_services_test.cpp`
   - `shells/CodeBreaker.App/tests/ui/testdata/mcp_python.golden.json`
   - `tools/tests/exe_gate/golden/mcp-session.txt`
4. Check the README's version, download size, screenshots and limits.
5. If the SDK's version (`include/cb/version.h`) changed, add a `# <SDK version>` section to `tools/Scripts/src/sdk/abi_baseline.txt` listing every
   function the headers now export that the file does not list yet. The `sdk.abi` test then fails if a later change removes one.
6. Commit these changes together.

The SDK has its own version. See the [SDK guide](../sdk/README.md).

## 2. Test it

```powershell
tools\Scripts\src\gate.cmd --full
```

This builds CodeBreaker and runs every unit test, command case, SDK sample and screenshot check. Read the result at the end of the log, and
compare any failures with `tools/tests/exe_gate/known_failures.txt`. **Push only after you've read the passing result.** Then wait
for all of GitHub's builds (MSVC, Clang, GCC and Linux) to finish.

If the Windows 95 build has changed since it last passed, also start Windows 95 from the rebuilt modules. That build uses the code in
`subsystems/Build`, `subsystems/Decompiler`, `subsystems/Emulator/src/windows16*`, `subsystems/Verify/src/gate16` and `config/build`, along with OpenWatcom.

| Change since the last pass | Run |
|---|---|
| None | Nothing |
| Small | `codebreaker regress all15 --runs 1` |
| Large | All four commands below (about three hours) |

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

Build the program from the release commit:

```powershell
.\Build.cmd msvc Release
```

Then make the package:

```powershell
tools\Scripts\src\package_release.cmd X.Y.Z
```

This makes `build\release\CodeBreaker-X.Y.Z-win64.zip` from the **committed** source and the programs in `build`. Files marked
`export-ignore` in `.gitattributes`, such as the tests, are left out. `decompiler.exe` is made again, optimized by a profile of itself
at work, which takes about two minutes ([speed](speed.md)). Packaging stops if:

- the source, the `keys` folder or a program is missing
- the package contains a `.key` file, or anything except the README in `keys`
- the packaged program doesn't start
- the optimized `decompiler.exe` answers otherwise than the built one

Before you publish:

1. Unzip the package somewhere **outside the repository**, then try the app and a conversion.
2. Search it for private keys, product keys and other files that shouldn't be shared. **Show only file names, never the matching text.** First check that the
   search finds a known example.
3. Read its README and check that its links work.
4. Write down the ZIP's SHA-256:

```powershell
Get-FileHash build\release\CodeBreaker-X.Y.Z-win64.zip
```

## 4. Publish it

Write a **short** page for the release in `NOTES.md`. Don't paste in the changelog. Include:

- one sentence about CodeBreaker, a download button and the download size
- setup steps and any important warnings
- a short summary of what's new, with a link to the full changelog
- known problems, and the ZIP's SHA-256

GitHub keeps every line break in release notes, so put each paragraph on one line. Then publish the tag and release:

```powershell
git tag -a vX.Y.Z -m "CodeBreaker X.Y.Z"
```

```powershell
git push origin vX.Y.Z
```

```powershell
gh release create vX.Y.Z build\release\CodeBreaker-X.Y.Z-win64.zip --title "CodeBreaker X.Y.Z" --notes-file NOTES.md --latest
```

## 5. Check it

1. Open the release page and **look at it**, including the sections that open and close. If GitHub shows an old copy, add `?v=2` to the address.
2. Download the ZIP without signing in, and compare its SHA-256 with the one you wrote down.
3. Download GitHub's source ZIP and source `.tar.gz`, and search them for private files too.
4. Check that the README's download link works.

When everything matches, delete `build\release`.
