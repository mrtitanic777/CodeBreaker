[Documentation](../README.md) / Xbox 360

# Xbox 360 executables

An Xbox 360 `.xex` wraps a PowerPC PE image, called the basefile, in a header of its own. CodeBreaker's XEX engine reads,
converts, patches and signs these files.

## At a glance

| Question | Answer |
|---|---|
| What is a XEX | A basefile in a header. The image is compressed (LZX, or in blocks) and usually encrypted with a per-title key |
| Where the header names things | The libraries the imports come from are in the header, not in the image |
| The engine | `drivers/Formats.Xbox/src/formats/xex`, the library `cb_xex`, C++. No separate `xex.exe` |
| The command | `codebreaker xex <command> <file.xex> [args]` |
| Signing | No private key ships. Changing a devkit file needs your own key file |
| The biggest gap | `special` is not shown to produce files a console accepts |

**Jump to:** [On CodeBreaker's path](#on-codebreakers-path) · [Building](#building) · [Commands](#commands) ·
[Signing devkit files](#signing-devkit-files) · [Known gaps](#known-gaps) · [Notes on the format](#notes-on-the-format)

## On CodeBreaker's path

Any command takes a `.xex` where it takes a module. The corpus code hands every stage the basefile instead
(`drivers/Formats.Xbox/src/xex.cpp`). It extracts it once under `<state>/unpacked/xex/<name>-<hash>.exe`, with the header's facts beside it in
a `.json` file. From there it is a PowerPC image like any other: decompiled, rebuilt, and run beside the original
(`subsystems/Verify/src/lanes/powerpc.cpp`).

What the header adds to the basefile alone:

- **Import libraries.** The image numbers its imports by library (`import0_ord_16`), and the header says which library each
  number is. `codebreaker module` names the calls from it (`subsystems/Source/src/module_writer.cpp` and
  `config/knowledge/xbox360/ordinals.json`) instead of assuming kernel first, then system library.
- **Static libraries.** What the image was built with, with versions (Direct3D, the C runtime, the application library, the
  linker). This identifies the toolchain and SDK code inside a title.

## Building

The engine is a library linked into `codebreaker.exe`. To build it:

```powershell
.\Build.cmd msvc Release codebreaker
```

There is no separate `xex.exe` and no setting for one. `codebreaker xex <command>` runs its command line in the same process.

The parsing and the basefile (`xex_file`, `basefile`, LZX decoding, the crypto) are the reader, `drivers/Formats.Xbox/src/formats/xex/reader.cmake`.
It is compiled into `cb_xex`. The recompiled-game runtime has no XEX reader: CodeBreaker writes each module's image into the
project's source (runtime contract 3, [Runtime](runtime.md)).

`test_lzxenc` and `test_sign` in `drivers/Formats.Xbox/src/formats/xex/tools` are byte-identity harnesses to run by hand. They need sample files kept
outside the repository (`src/formats/xex/_re/`, which Git ignores).

## Commands

The form is `codebreaker xex <command> <file.xex> [args]`. The same tool is also reached as `codebreaker xbox xex`.

`codebreaker xbox edit` (old name `xex-edit`) is a separate tool that changes a program's privilege flags or its code at an
address.

| Command | What it does |
|---|---|
| `info`, `list` | A summary; libraries, resources and sections |
| `extract <file> [out]` | The decrypted, decompressed basefile |
| `resources <file> [dir]` | Embedded resources |
| `xml <file> [opts]` | Machine-readable XML (options `a`, `b`, `d`, `m`, `p`, `r`, `t`, `x`) |
| `idc <file> <out.idc>` | An IDA script |
| `compress <file> <out> [enc\|unenc]` | LZX-compress |
| `decompress`, `binary` | Uncompressed basic form, flat binary basic form |
| `encrypt`, `decrypt` | Toggle the encryption |
| `machine <file> <d\|r> <out>` | Force devkit or retail. Making a devkit file from a retail one needs your own signing key (below) |
| `remove-limits <file> <opts> <out>` | Remove limits. The options are listed below the table |
| `bounding-path <file> <path> <out>` | Add a bounding path |
| `patch <base> <patch.xexp> <out>` | Apply a delta patch |
| `special <file> [mask] [out]` | Patches for particular system files. With no mask it lists what applies to the file |
| `selftest` | Known-answer tests of the crypto |

The `remove-limits` options: `a` all, `m` media, `r` region, `z` media ID, `b` bounding path, `d` device ID, `l` minimum library
version.

Writes were compared with retail games, homebrew and console system files, and the byte tests pass. `special` is the exception
(see Known gaps).

## Signing devkit files

CodeBreaker comes with **no private key**. Reading any XEX needs only public keys, and the long-public AES keys that open
encrypted files stay in the program. Two more groups of long-published key bytes are kept in the runtime so packages and
profiles open: the PIRS package public key (`kernel/xboxkrnl_crypt.cpp`) and the profile account-file keys
(`kernel/profile_store.cpp`). No private signing key ships.

To change a devkit file so that its signature matches again, put your own key in a file named `devkit_private.key` in the `keys`
folder of CodeBreaker's own folder (in a download, beside `bin`).

- The file holds the private exponent, 256 bytes, most significant byte first.
- The setting `xbox360_keys` names another folder to use instead.
- CodeBreaker checks the key against the public key before it uses it. `keys/README.txt` says the same.

Without the key:

- changing a devkit file leaves its old signature, which no longer matches. The command says so;
- `machine` does not turn a retail file into a devkit one, and says what is missing.

> [!IMPORTANT]
> Keep private keys to yourself. Git ignores everything in the `keys` folder except its README, and all `*.key` files.

## Known gaps

- **`special` is not shown to produce files a console accepts.** It rebuilds the XEX around the patched image. Whether the page
  hashes of the result verify on a console has not been shown.
- **`remove-limits`: `i`, `y`, `v`, `k` and `c`** (console, date, key vault, revocation) are not mapped. No sample carries those
  limits, so there is nothing to check against. They are ignored, not guessed.
- **`patch`** is exact across the 18-sample delta corpus and a retail title update (0 of 35,127,296 bytes differ; measured by the author, needs game files). It writes the
  patched image plain, not in the input's encryption and compression, so compare basefiles, not the wrappers.

## Notes on the format

Facts recorded nowhere else.

- **Canonical header layout.** The security info sits at `0x18 + optional_header_count*8 + 0x80`, not at a fixed `0x120`.
  - Blobs are packed at their exact size in key order, and the import-libraries blob sits flush against the end of the header.
  - `data_offset = round_up(other_blobs_end + import_size, 0x1000)`.
- **Import digest chain.** Each import library stores the SHA-1 of the next library's block (skipping that block's 4-byte size
  field). The last is zero, and the head is in `ImageInfo.ImportDigest`. It is built back to front.
- **Basic format.** Zero regions are elided on a 32 KB granule, and the stored payload is zero-padded to a whole granule after
  encryption.
- **Devkit signing.** The signature is an RSA operation with exponent 3 on a PSS block, with every big number stored in
  reversed qword order. The PSS data mask is an RC4 keystream keyed by the hash, not MGF1.
- **`machine`** re-wraps the stored title key whether or not the payload is encrypted. Guarding it on encryption left the key
  wrapped under the source machine's key.
- **`patch`** reads the base header up to `baseHeaderSize`, not `headerTargetSize`, and in the LZX path writes the base image at
  the new header size. Both only show when a patch changes the header size.
- **Machine type and `xam.xex`.** On a file that uses Microsoft's compression, `machine d` gives the same bytes as `compress c`,
  because the file is decompressed and recompressed with CodeBreaker's own encoder. It is not a header-only change.

Copies of games and system files never enter the repository (`drivers/Formats.Xbox/src/formats/xex/.gitignore`). The engine is under the MIT licence
(`drivers/Formats.Xbox/src/formats/xex/LICENSE`).
