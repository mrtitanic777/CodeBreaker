# Xbox 360 executables (.xex)

A `.xex` wraps a PowerPC PE image -- the basefile -- in a header of its own: the image is
compressed (LZX, or in blocks) and usually encrypted with a per-title key, and the libraries its
imports come from are named in the header rather than in the image. CodeBreaker's XEX engine
(`src/formats/xex`, the library `cb_xex`, C++) reads, converts, patches and re-signs it.

## On CodeBreaker's path

Any command takes a `.xex` where it takes a module: `corpus.retail` / `corpus.resolve` hand every
stage the basefile instead (`src/formats/xex.cpp`), extracted once under
`<state>/unpacked/xex/<name>-<hash>.exe` with the header beside it (`.json`). From there it is a
PowerPC image like any other (`src/verify/lanes/powerpc.cpp`): decompiled, rebuilt, run beside the original.

What the header adds over the basefile alone:

- **Import libraries.** The image numbers its imports by library (`import0_ord_16`); the header
  says which library each number is. `codebreaker module` names the calls from it
  (`src/source/module_writer.cpp`, `knowledge/xbox360/ordinals.json`) instead of assuming
  kernel-then-system-library.
- **Static libraries.** What the image was built with, with versions (D3D9, LIBCMT, XAPILIB, the
  linker): the SDK and toolchain, for identifying runtime and SDK code.

## Building

```
toolsuild_native.cmd cb
```

The engine is a library linked into `codebreaker.exe`; there is no separate `xex.exe` and no setting for one.
`codebreaker xex <command>` runs its command line in-process.
The parsing and the basefile (`xex_file`, `basefile`, LZX decoding, the crypto) are the reader,
`src/formats/xex/reader.cmake`: compiled into the library `cb_xex`, and into the recompiled-game
runtime (the setting `xbox360_runtime`), whose loader (`runtime/src/xex.cpp`) has no parser of its own.
`test_lzxenc` and `test_sign` are hand-run byte-identity harnesses against samples kept outside
the repository (`src/formats/xex/_re/`, gitignored).

## Commands

`codebreaker xex <command> <file.xex> [args]`:

| Command | |
|---|---|
| `info`, `list` | summary; libraries, resources, sections |
| `extract <file> [out]` | the decrypted, decompressed basefile |
| `resources <file> [dir]` | embedded resources |
| `xml <file> [opts]` | machine-readable XML (opts of a/b/d/m/p/r/t/x) |
| `idc <file> <out.idc>` | an IDA script |
| `compress <file> <out> [enc\|unenc]` | LZX-compress |
| `decompress`, `binary` | uncompressed basic, flat binary basic |
| `encrypt`, `decrypt` | toggle encryption |
| `machine <file> <d\|r> <out>` | force devkit or retail (turning a retail file into a devkit one needs the private key, see below) |
| `remove-limits <file> <opts> <out>` | a=all m=media r=region z=media id b=bound path d=device id l=min library |
| `bounding-path <file> <path> <out>` | add a bounding path |
| `patch <base> <patch.xexp> <out>` | apply a delta patch |
| `special <file> [mask] [out]` | per-system-file patches -- refuses, see below |
| `selftest` | crypto known-answer tests |

Every write produces the canonical file, checked against retail games, homebrew and console
system files (`xam.xex`, `xbdm.xex`).

### Known gaps

- **`special` is incomplete.** The patch logic is solved and the patched data region is exact,
  but changing the basefile image means recomputing the XEX page-hash chain, which is not worked
  out yet; the command refuses rather than write a file that fails console verification.
- **`remove-limits` i/y/v/k/c** (console, date, keyvault, revocation) are unmapped: no sample
  carries those limits, so there is nothing to check against. They are ignored, not guessed.
- **`patch`** is exact across the 18-sample delta corpus (xeBuild 6717, `xam` included) and a
  retail title update (0 of 35,127,296 bytes differ). It writes the patched image plain, not in
  the input's encryption and compression, so compare basefiles, not the wrappers.

## Notes on the format

Recorded nowhere else:

- **Canonical header layout.** The security info sits at `0x18 + optional_header_count*8 + 0x80`,
  not a fixed `0x120`. Blobs are packed at their exact size in key order; the import-libraries
  blob sits flush against the end of the header, and
  `data_offset = round_up(other_blobs_end + import_size, 0x1000)`.
- **Import digest chain.** Each import library stores the SHA-1 of the next library's block
  (skipping that block's 4-byte size field); the last is zero and the head is in
  `ImageInfo.ImportDigest`. Built back to front.
- **Basic format.** Zero regions are elided on a 32 KB granule; the stored payload is zero-padded
  to a whole granule after encryption.
- **Devkit signing.** `sig = (PSS · R²)^d mod N` (R = 2^2048, e = 3), every bignum qword-reversed;
  the PSS DB mask is an RC4 keystream keyed by H, not MGF1.
  CodeBreaker has only the public key, which is all that reading a XEX needs. To sign devkit files, put the private
  exponent *d* (256 bytes, big-endian) in `devkit_private.key`, in the `keys` folder of CodeBreaker's own folder (in a
  download, beside `bin`). The setting `xbox360_keys` names another folder to use instead. The key is checked
  against the public key before it is used. Without it, changing a devkit file leaves its old signature, which no longer
  matches (the command says so), and `machine` does not turn a retail file into a devkit one.
- **`machine`** re-wraps the stored title key whether or not the payload is encrypted (guarding
  it on encryption left the key wrapped under the source machine's key, at `sec+0x150`).
- **`patch`** reads the base header up to `baseHeaderSize`, not `headerTargetSize`, and in the
  LZX path writes the base image at the new header size; both only show when a patch changes the
  header size.

Copies of games and system files never enter the repository (`src/formats/xex/.gitignore`).
MIT -- `src/formats/xex/LICENSE`.
