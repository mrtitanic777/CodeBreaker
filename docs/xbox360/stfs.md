[Documentation](../README.md) / Xbox 360

# STFS packages

STFS is the Xbox 360's secure content package: saves, profiles, downloadable content, Xbox LIVE Arcade titles, installs and the
header of a Games-on-Demand title. It holds a small file system in 4 KB blocks, with a header that carries a signature.

## At a glance

| Question | Answer |
|---|---|
| What CodeBreaker does | Reads and unpacks packages, packs files into one, and re-signs one with your own key vault |
| Where the code is | `Drivers/Formats.Xbox/src/xbox/stfs.cpp` and `stfs.hpp`, written to the public description of the format (Free60 and community notes) |
| Commands | None named `stfs`. `extract`, `recompile-project` and format detection use the library |
| Re-signing needs | A decrypted key vault of a console you own. CodeBreaker ships none |
| The biggest limit | Re-signing and packing are in the library only, with no command-line verb |

**Jump to:** [Package kinds](#package-kinds) · [What uses it](#what-uses-it) · [The format](#the-format) · [Packing](#packing) ·
[Re-signing](#re-signing) · [Limits](#limits)

The code follows the public format notes. Files that came from other projects are listed in `NOTICE` (`Drivers/Formats.Xbox/src/xbox` holds code from iso2god-rs and xVerter).

## Package kinds

The first four bytes say who signed the package.

| Magic | Signed by | Typical content |
|---|---|---|
| `CON ` | A console | Saves, profiles, content made on a console |
| `LIVE` | Microsoft | Downloaded content, Xbox LIVE Arcade titles, title updates |
| `PIRS` | Microsoft | Content from discs and offline sources |

The header from `0x22C` on is laid out the same in all three, so one reader serves them.

## What uses it

There is no command named `stfs`. The code is a library, and these commands and tools reach it:

| What | How it uses STFS |
|---|---|
| `codebreaker extract <file> [out] [--list]` | Lists or unpacks a package's files, as it does for a disc or a cabinet |
| `codebreaker recompile-project <title>` | Accepts a LIVE or CON package as the title and unpacks the volume that holds `default.xex` ([Games](games.md)) |
| The format detection | Names a file `STFS package (LIVE)` and so on, with its content type |
| The system-UI extraction (`extract --system-ui`) | Reads a system update package |

For `extract`, the media layer sees a package as a volume of the kind `stfs`, with its magic, title ID, content type and display
name.

Library calls (`cb::formats::xbox::stfs`):

- `Package::parse` reads a package.
- `files`, `find`, `read_file` and `extract_all` use it. `extract_all` refuses a name that would leave the output folder.
- `build` packs files.
- `resign` and `resign_file` re-sign.
- `console_id` returns the console ID a key vault would stamp.

## The format

All offsets are from the start of the package. Numbers are big-endian unless a field says otherwise.

### The header

| Offset | Size | Field |
|---|---|---|
| `0x000` | 4 | Magic: `CON `, `LIVE` or `PIRS` |
| `0x004` | `0x1A8` | The signer's public-key certificate, including the issuer's own signature over it |
| `0x1AC` | `0x80` | The package's signature, stored byte-reversed |
| `0x22C` | `0x100` | Sixteen license descriptors of 16 bytes. Start of the signed region |
| `0x32C` | `0x14` | The header hash: SHA-1 of `0x344` up to the first hash table |
| `0x340` | 4 | Header size |
| `0x344` | 4 | Content type |
| `0x360` | 4 | Title ID |
| `0x36C` | 5 | The console ID the content is bound to |
| `0x371` | 8 | Profile ID |
| `0x37B` | 1 | Block separation (bit 0 clear is the "male" layout; bit 1 selects the top table's shadow copy) |
| `0x37C` | 2 | File table block count (little-endian) |
| `0x37E` | 3 | First block of the file table (little-endian) |
| `0x395` | 4 and 4 | Allocated blocks, then unallocated blocks |
| `0x411` | `0x80` | Display name, UTF-16, big-endian |
| `0x1691` | `0x80` | Title name, UTF-16, big-endian |

The first hash table starts at the header size rounded up to the next `0x1000`. A Games-on-Demand header is `0xB000` bytes (header
size `0xAD0E`), so its hash covers `0x344` to `0xB000`. The certificate and the signature sit before `0x22C`, so replacing them
never changes the bytes that are signed.

### Blocks and hash tables

- A block is `0x1000` bytes. Data blocks are numbered from 0, and the file table is in them.
- Hash blocks are interleaved among the data blocks. One level-0 hash block covers `0xAA` (170) data blocks, and one level-1 block
  covers `0x70E4` (28,900). A third level exists for the largest packages.
- A hash entry is `0x18` bytes: a SHA-1 (`0x14` bytes), one status byte, and the next block's number in 3 bytes. The entry of each
  block gives the next block of its file, so a file is a chain of blocks. `0xFFFFFF` ends a chain.
- A package comes in two layouts, "female" and "male", chosen by the block-separation byte.
  - The male layout puts the hash blocks in pairs: the table spacing is `0xAC` and `0x723A` blocks for male, `0xAB` and `0x718F`
    for female.
  - Each level has two copies (shadow tables), and the status bit `0x40` of the entry one level up says which is current.
- The reader turns a data-block number into its position past the hash blocks (the "backing" block). The top level is 0 when at most
  `0xAA` blocks are allocated, 1 up to `0x70E4`, and 2 above.

### The file table

Entries are `0x40` bytes, 64 to a block, in a chain of blocks. An entry holds:

- a name (up to 40 bytes, Latin-1);
- a flag byte (the low six bits are the name's length, `0x80` marks a folder);
- the block count and the first block (3 bytes each, little-endian);
- the index of the parent folder (a signed 16-bit number, -1 for the root);
- the file size in bytes.

A file's path is its name under its parents. When a path occurs twice, the reader lists it once, at its first place, with the later
entry's data. A file of size 0 has no blocks to read.

## Packing

`build` packs a folder's files (not its subfolders), or one file, into a loadable package. It takes a **template package** and
copies its header skeleton (certificate and metadata layout), then rebuilds the payload, the hash tree, the file table and the
volume descriptor. It always writes the male layout, with names in the root folder only, Latin-1, cut at 40 bytes.

The result is hash-correct but keeps the template's signature. It loads on an emulator and on a console that skips signature
checks. To bind it to a console you own, follow with `resign`.

## Re-signing

`resign` makes a package that a console accepts. It needs a **key vault of your own**: the decrypted 0x4000-byte key vault of a
console you own. CodeBreaker does not ship one and does not read one from anywhere by itself.

> [!IMPORTANT]
> The key and the certificate must match. A package is signed only if the new signature verifies against the certificate's own
> public key, and a vault that fails the check, is too short or holds no key is refused with an error.

What it does, in order:

1. Takes a `CON `, `LIVE` or `PIRS` package. If it is not already `CON `, it **converts** it: the magic becomes `CON ` and the
   license descriptors become a single "unrestricted" entry, the state console content uses.
2. Copies the console's certificate from the key vault into the header (`0x04` to `0x1AC`).
3. With the option `bind_console`, stamps the vault's console ID at `0x36C`. It is off by default, so that re-signing on the same
   console gives back the console's own bytes.
4. Recomputes the header hash at `0x32C` (never past the end of the file).
5. Signs the region `0x22C` to `0x344` (SHA-1, RSA with PKCS#1 v1.5 padding) with the console's key and stores the signature
   byte-reversed at `0x1AC`.
6. Verifies the new signature against the certificate and fails if it does not verify. It writes in place unless an output path is
   given.

Call it like this:

```cpp
resign_file("MySave.bin", "keyvault.bin");                // in place; the vault is the file you own
ResignOptions options; options.bind_console = true;
Bytes con = resign(package_bytes, keyvault_bytes, options);   // a LIVE or PIRS package becomes a console-signed CON
```

Why a LIVE or PIRS package is converted instead of re-signed as itself: its signature is made with Microsoft's private key, which
nobody else has, so a modified package can never carry a valid one again. What the other tools do, and what this does, is sign it
as a `CON ` package with your own console's key.

### What is and is not shown

- **Checked:** the `CON ` signature was checked byte for byte against packages that a real console had signed, when it was written.
  Those packages are not in the repository.
  - The unit tests compare against recorded outputs of the earlier signer
    (`formats.xbox.stfs.resigning_is_byte_exact_with_the_old_signer`) and check the error cases.
- **Checked by structure only:** the LIVE-to-CON conversion. The result reads back as a valid `CON ` package with its files intact
  and a signature that verifies against the certificate.
  - That a stock retail console accepts it end to end was not tested, as no console was in the loop.
  - On a modified console, signature checks are patched out anyway.
- **Not done:** `resign` does not rebuild hash tables. It assumes the package is hash-consistent, as `build` makes it or as an
  untouched original is. If you changed a file's contents, pack first, then re-sign.
- **Not handled:** PEC packages (profile-embedded content) put these fields at other offsets. Normal `CON `, `LIVE` and `PIRS`
  packages are handled.
- **Not verified:** a package with three hash levels (more than `0x70E4` blocks) is read by a rule that has not been verified
  against a real one.
- **Cryptography:** re-signing uses the operating system's (Windows CNG; OpenSSL's libcrypto on other systems), with no other
  library.

## Limits

- There is no command-line verb for packing or re-signing; the functions are in the library only.
- The packer writes only the male layout and only hash levels 0 and 1.
- Private key material is yours alone: keep key vaults out of the repository.
