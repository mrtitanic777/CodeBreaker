[Documentation](../README.md) / [Xbox 360](README.md) / File formats

# Xbox 360 file formats

[XEX](#xex) (executables) · [STFS](#stfs) (packages) · [NAND](#nand) (flash images) · [Cryptography](#cryptography)

CodeBreaker ships no private keys and reads them only from files you supply.

## XEX

An `.xex` wraps a PowerPC PE image, the basefile, in a header of its own. The image is compressed (LZX or in blocks) and usually
encrypted with a per-title key. The libraries the imports come from are named in the header, not in the image.

The engine is the library `cb_xex` (`drivers/Formats.Xbox/src/formats/xex`, MIT licence there), inside `codebreaker.exe`.

Any command takes a `.xex` where it takes a module: the basefile is extracted once under `<state>/unpacked/xex/`, with the
header's facts in a `.json` beside it, and then treated as a PowerPC image. The header adds which library each import number
belongs to (names come from `config/knowledge/xbox360/ordinals.json`) and the static libraries and versions the title was built
with, which identifies the SDK code inside it.

### Commands

`codebreaker xbox xex <command> <file.xex> [args]` (also `codebreaker xex`).

| Command | What it does |
|---|---|
| `info`, `list` | Summary; libraries, resources and sections |
| `extract <file> [out]` | The decrypted, decompressed basefile |
| `resources <file> [dir]` | Embedded resources |
| `xml <file> [opts]`, `idc <file> <out.idc>` | XML; an IDA script |
| `compress <file> <out> [enc\|unenc]`, `decompress`, `binary` | LZX, uncompressed basic, flat binary basic |
| `encrypt`, `decrypt` | Toggle encryption |
| `machine <file> <d\|r> <out>` | Force devkit or retail |
| `remove-limits <file> <opts> <out>` | `a` all, `m` media, `r` region, `z` media ID, `b` bounding path, `d` device ID, `l` minimum library version |
| `bounding-path <file> <path> <out>` | Add a bounding path |
| `patch <base> <patch.xexp> <out>` | Apply a delta patch |
| `special <file> [mask] [out]` | Patches for particular system files (no mask: list them) |
| `selftest` | Known-answer tests of the crypto |

`codebreaker xbox edit` is a separate tool that changes privilege flags, or code at an address.

### Signing

Reading needs no key from you: public keys and the long-published AES keys are in the program. **To re-sign a devkit file, supply
`devkit_private.key`**: the private exponent, 256 bytes, most significant byte first, in the `keys` folder of CodeBreaker's
folder (beside `bin` in a download), or in the folder the setting `xbox360_keys` names. It is checked against the public key
before use. Without it, a changed devkit file keeps its old, now wrong, signature (the command says so), and `machine` does not
turn a retail file into a devkit one. Git ignores everything in `keys` except its README.

### Known gaps

- **`special` is not shown to produce files a console accepts:** whether the rebuilt page hashes verify is not shown.
- **`remove-limits` `i`, `y`, `v`, `k`, `c`** (console, date, key vault, revocation) are not mapped and are ignored: no sample has them.
- **`patch`** matched exactly on an 18-sample delta corpus and a retail title update (0 of 35,127,296 bytes differ; needs game
  files, measured by the author). It writes the image plain, so compare basefiles, not wrappers.
- `tools/test_lzxenc.cpp` and `test_sign.cpp` in the engine are byte-identity harnesses run by hand, on samples that are not in
  the repository.

### Format facts

- The security info is at `0x18 + optional_header_count*8 + 0x80`, not a fixed `0x120`. Blobs are packed at exact size in key
  order, with the import libraries flush against the header's end:
  `data_offset = round_up(other_blobs_end + import_size, 0x1000)`.
- **Import digest chain:** each library stores the SHA-1 of the next library's block (skipping its 4-byte size). The last is
  zero, the head is `ImageInfo.ImportDigest`, and it is built back to front.
- **Basic format:** zero regions are dropped on a 32 KB granule; the stored payload is zero-padded to a whole granule after encryption.
- **Devkit signature:** RSA with exponent 3 on a PSS block, big numbers in reversed qword order, and an RC4 keystream keyed by
  the hash as the mask instead of MGF1.
- `machine` re-wraps the title key whether or not the payload is encrypted. On a file with Microsoft's compression it
  decompresses and recompresses with CodeBreaker's encoder, so it is not a header-only change.
- `patch` reads the base header up to `baseHeaderSize`, not `headerTargetSize`, and on the LZX path writes the base image at the
  new header size.

## STFS

STFS is the secure content package: saves, profiles, downloadable content, LIVE Arcade titles, installs and Games-on-Demand
headers. It holds a small file system in 4 KB blocks behind a signed header. The code is `drivers/Formats.Xbox/src/xbox/stfs.cpp`
(header `include/formats/xbox/stfs.hpp`), written from the public descriptions (Free60 and community notes).

`codebreaker extract <file> [out] [--list]` lists or unpacks a package, `recompile-project` accepts a LIVE or CON package as its
title, format detection names them, and `extract --system-ui` reads a system update. **Packing and re-signing are library calls
only** (`build`, `resign`, `resign_file`, `console_id` in `cb::formats::xbox::stfs`), with no command. Extraction refuses names
that would leave the output folder.

### Layout

The first four bytes say who signed: `CON ` a console (saves, profiles), `LIVE` Microsoft online (downloads, Arcade titles,
updates), `PIRS` Microsoft offline (disc content). The header from `0x22C` on is the same in all three. Numbers are big-endian
unless noted.

| Offset | Size | Field |
|---|---|---|
| `0x000` | 4 | Magic |
| `0x004` | `0x1A8` | Signer's public-key certificate, with the issuer's signature |
| `0x1AC` | `0x80` | Package signature, byte-reversed |
| `0x22C` | `0x100` | 16 license descriptors; start of the signed region |
| `0x32C` | `0x14` | Header hash: SHA-1 of `0x344` up to the first hash table |
| `0x340`, `0x344`, `0x360` | 4 each | Header size, content type, title ID |
| `0x36C` | 5 | Console ID the content is bound to |
| `0x371` | 8 | Profile ID |
| `0x37B` | 1 | Block separation (bit 0 clear: "male" layout; bit 1 picks the top table's shadow copy) |
| `0x37C`, `0x37E` | 2, 3 | File-table block count and first block (little-endian) |
| `0x395` | 4 + 4 | Allocated and unallocated blocks |
| `0x411`, `0x1691` | `0x80` each | Display name, title name (UTF-16 big-endian) |

The first hash table starts at the header size rounded up to `0x1000`. A Games-on-Demand header is `0xB000` bytes (size
`0xAD0E`).

- Blocks are `0x1000` bytes. Hash blocks are interleaved among data blocks: level 0 covers `0xAA` data blocks, level 1 `0x70E4`,
  and a third level exists. Level 0 is the top up to `0xAA` allocated blocks, level 1 up to `0x70E4`.
- A hash entry is `0x18` bytes: SHA-1, a status byte and the next block number (3 bytes). A file is a chain of blocks;
  `0xFFFFFF` ends it.
- The male layout puts hash blocks in pairs (table spacing `0xAC` and `0x723A`; female `0xAB` and `0x718F`). Each level has two
  copies, and status bit `0x40` one level up says which is current.
- File-table entries are `0x40` bytes: name (up to 40 bytes, Latin-1), flags (low six bits name length, `0x80` folder), block
  count and first block (3 bytes each, little-endian), parent index (signed 16-bit, -1 root), size. A path that occurs twice is
  listed once, with the later entry's data.

### Packing and re-signing

`build` packs one file, or a folder's files without subfolders, using a **template package** for the header skeleton. It writes
the male layout, names in the root only, cut at 40 bytes. The hashes are right but the signature is the template's: it loads on
an emulator or a console that skips signature checks.

`resign` needs **your own decrypted key vault** (`KV_dec.bin`, 0x4000 bytes) from a console you own; CodeBreaker ships none. It
turns a `LIVE` or `PIRS` package into `CON ` (they cannot be re-signed as themselves, only Microsoft holds those keys), copies
the certificate from the vault, optionally stamps the console ID (`bind_console`, off by default), recomputes the header hash,
signs `0x22C` to `0x344` (SHA-1, RSA PKCS#1 v1.5, stored byte-reversed) and fails unless the signature verifies against the
certificate. It writes in place unless given an output path. It uses the operating system's cryptography (Windows CNG; OpenSSL
elsewhere). A vault that is too short, holds no key or does not match its certificate is refused.

What is and is not shown:

- The `CON ` signature was checked byte for byte against console-signed packages when written; they are not in the repository.
  Tests compare with recorded outputs of the earlier signer.
- The LIVE-to-CON conversion is checked by structure only. No stock retail console was tried.
- `resign` does not rebuild hash tables: change contents with `build`, then re-sign.
- PEC packages (profile-embedded content) use other offsets and are not handled.
- Three hash levels have not been verified against a real package.

## NAND

`codebreaker xbox nand` identifies flash images, checks them, converts spare layouts and talks to a PicoFlasher programmer. The
code is `drivers/Formats.Xbox/src/xbox/nand360/`.

| Command | Purpose |
|---|---|
| `identify <image>` | Kind, spares, layout |
| `health <image>` | Page ECC, bad blocks, header, boot chain (exit 1 on problems) |
| `bad-blocks <image>` | The bad-block list |
| `convert <in> <out> --layout 0\|1` | Small-block image into the other spare layout, bad-block marks kept |
| `strip <in> <out>`, `add-spares <in> <out> --layout N` | 528-byte pages to 512 and back (block numbers and ECC made) |
| `synth <out> --kind small16\|small64\|big64 --bad 5` | A made-up test image |
| `simulate --image F --port COMn` | A virtual PicoFlasher serving an image (`--emmc`, `--version`) |
| `pico ports\|version\|config\|read <out>` | The real programmer, read-only |
| `pico write <file> --confirm-write`, `pico erase --first N --count N --confirm-write` | Change the console; never without the flag |

Reading is always allowed; the library can write only with a `WriteConsent` made from that flag. No test opens a real port, and
the tool never prints key material. To try it without hardware, join two virtual COM ports (for example com0com), run
`simulate` on one and `pico read` on the other; the library tests use an in-memory wire. A wrong write can brick a console:
keep a read-back of the original.

### The facts

The numbers and positions were checked against a third-party tool; nothing follows its code, and which tool is not recorded.

#### 1. Pages and spares

A page is 512 data bytes; a raw dump with spares adds 16 (528). Small-block flash has 32 pages per block; big-block 256 (128 KiB)
or 512 (256 KiB), still addressed in 512-byte pages. With spares, 16 MB = 17,301,504 bytes, a 64 MB system area = 69,206,016,
256 MB = 276,824,064, 512 MB = 553,648,128, 1 GB = 1,107,296,256. On 4 GB eMMC boards the console's data is the first 48 MB
(98,304 sectors, 50,331,648 bytes) with no spares; the chip does its own error correction.

#### 2. Spare layout

The block number is stored in the spare of every page of a block.

| Layout | Used by | Block number | Fixed bytes |
|---|---|---|---|
| 0 | 16/64 MB small-block (Xenon, Zephyr, Falcon) | bytes 0 (low), 1 | byte 5 = FF |
| 1 | Small-block geometry on later boards (Jasper, Trinity, Corona NAND) | bytes 1 (low), 2 | byte 5 = FF |
| 2 | Big-block | bytes 1 (low), 2 | byte 0 = FF, byte 5 = 00 |

Bytes 12..15 end with a 26-bit page ECC (`crypto/nand_tool`). The low six bits of byte 12 tag file-system blocks (0x30 root; 0x2C
with bytes 7..9 = 05 30 04 marks 1 GB geometry). Identify the layout from page 32's spare (block 1): byte 5 = 00 and byte 0 = FF
is 2; byte 5 = FF and byte 0 = 00 is 1; byte 5 = FF is 0; otherwise 1.

#### 3. Has the image spares?

At a 528-byte pitch, look for a spare where byte 0 or 5 is FF, bytes 12..15 are neither all FF nor all 00, and bytes 3 and 4 are
00. One such page in about the first 256 block-sized steps means yes.

#### 4. Image kinds

| Size | Kind |
|---|---|
| 50,331,648 | eMMC system partition |
| 17,301,504 | 16 MB small-block, layout 0 or 1 |
| 69,206,016 | 64 MB system area, small-block or big-block by its geometry |
| 276,824,064 / 553,648,128 | Full 256 / 512 MB big-block (layout 2) |
| 1,107,296,256 | 1 GB big-block, or a 64 MB system area of a 1 GB part when the 0x2C marker is present |
| 16, 64, 512 MB (powers of two) | The same without spares |

#### 5. Flash configuration word (SFCX)

0 or FFFFFFFF: no device. Top nibble C: eMMC. Otherwise *major* = bits 17-18 (0 Xenon, 1 Jasper/Trinity, 2 Corona, 3
unsupported) and *minor* = bits 4-5.

- Xenon: 32 pages/block, 512 << minor blocks, all system area.
- Major 1 or 2 with minor 0 or 1: 32 pages/block, 1024 blocks (Corona minor 1: 4096).
- Minor 2: 256 pages/block, 64 << n blocks, system area 512 blocks. Minor 3: 512 pages/block, 32 << n blocks, system area 256.
  n = bits 19-20 plus bits 21-24; 25 or more is invalid.

A part larger than its system area has a memory unit. The reserve area for remaps is the last 32 blocks of the system area
(small-block), or the last 4 MiB (big-block).

#### 6. Bad blocks

A block is bad if any page has an all-zero spare. Small-block: also if byte 5 of any page's spare is not FF. Big-block: also if
byte 0 of the first page's spare is not FF. A small-block reserve block names in its spare the bad block it replaces.

#### 7. Boot chain

A flash header (magic FF 4F, build, QFE, flags, boot-loader entry, size; at +8 the offset of CB, usually 0x8000, and the SMC size)
is followed by stages with a 16-byte big-endian header (magic, build, pairing, flags, entry, size): SMC, CB, CB_B, CD, CE, then
CF and CG. A stage is plausible when build is not 0 and 0 < size <= 16 MB; a chain whose stages each end where the next begins is
intact.

#### 8. PicoFlasher serial protocol

- A USB serial port with VID 600D, PID 7001 (with several interfaces, the lowest).
- Host sends a command byte and a 32-bit little-endian argument, then any payload. Replies are little-endian; status 0 is success.
- Commands: 0 GET_VERSION (firmware 2 or more; below 3 no eMMC; 4 adds SMC control and erase; 5 streamed writes and SPI clock),
  1 GET_FLASH_CONFIG, 2 READ_FLASH (page; status + 528 bytes), 3 WRITE_FLASH (page, 528 bytes), 4 READ_FLASH_STREAM (count; status
  + 528 per page), 5 ERASE_FLASH (first page of a block), 6 WRITE_FLASH_STREAM (count; pages in groups of 8, then a 00 byte),
  32 SET_SMC_WORKAROUND, 33 STOP_SMC, 34 START_SMC, 35 SET_SMC_DBG_EN, 36 READ_REG, 37 WRITE_REG, 38 I2C_TRANSFER,
  39 SET_SPI_CLOCK, 80 EMMC_DETECT, 81 EMMC_INIT, 82 GET_CID, 83 GET_CSD, 84 GET_EXT_CSD, 85 EMMC_READ, 86 EMMC_READ_STREAM,
  87 EMMC_WRITE, 88 EMMC_WRITE_STREAM, 254 REBOOT_TO_BOOTLOADER. eMMC pages are 512 bytes.
- A session: drain input, GET_VERSION, on version 4 up SET_SMC_WORKAROUND and STOP_SMC, work, START_SMC on close. The stream
  commands work from page 0 only.

### Building images is not done

CodeBreaker does not build RGH or JTAG images (`crypto flashplan` names image types but writes none). The patches and kernel
files such an image needs are other people's, so any builder would have to work only from files the user supplies, and its
licensing and legal questions are open.

## Cryptography

What the console uses, as implemented in `drivers/Formats.Xbox/src/xbox/crypto/` (mostly GoobyCorp's Xbox-360-Crypto). Run the
tools as `codebreaker crypto <tool>`; `harness` runs known-answer tests. No keys are printed here.

**Key files you supply** go in the folder of the setting `xbox360_keys` (default `Keys/` in the current folder), for example
`1BL_pub.bin` and `SB_prv.bin`; keyvaults and CPU keys are your console's own. XEX devkit signing uses
[`devkit_private.key`](#signing). `xbox360_crypto_bin` and `xbox360_sdk` point at other outside files the tools read.

### Uses

| Part | Primitives |
|---|---|
| Boot chain (1BL, CB, CD, CE, kernel) | Each stage is RC4-encrypted under a key from HMAC-SHA-1 of a nonce, and signed with RSA-2048 over a SHA-1 digest wrapped in a custom 256-bit sum, `rot_sum` |
| Keyvault | RC4 and HMAC-SHA-1 under the CPU key; RSA-2048 signature |
| Memory encryption | AES-128 per 16-byte block with an address tweak (GF(2^128)); `fix_address` keeps the tweak from being zero. 16-bit page checksums |
| Controller authentication (XSM3) | 3DES, the custom cipher Parve and the custom MAC chain_and_sum |
| SMC firmware | A rolling XOR with one key, the same in every console and long public |
| Online authentication (XOSC) | `hash_1` is SHA-1 cut to 48 bits; `hash_2` is full SHA-1 |
| CPU key, NAND pages | Error-detecting and correcting codes, not cryptography |

### Conclusions

From an analysis of the implementations. Its test code is not in the repository and nobody has reproduced the measurements.
Standard primitives were judged from published literature, not retested.

| Primitive | Verdict |
|---|---|
| RSA-2048, AES-128, HMAC-SHA-1, the memory tweak with `fix_address`, XOSC `hash_2` | Sound |
| 3DES (112-bit) | Adequate |
| SHA-1 | Weakened: collisions are known, second preimages are not |
| RC4 | Weakened: known output biases; judged not practical to exploit here |
| `rot_sum` | Weak: a checksum, not a hash (about 3% of output bits change for a one-bit input change, against 50% ideal). It adds almost nothing to SHA-1; no collision found in 10 million trials |
| Parve | Marginal: good diffusion, but a 64-bit key |
| chain_and_sum | Broken algebraically: its keys follow from very few known pairs. Limited use here, as XSM3 feeds it fixed data |
| SMC cipher | No security: obfuscation only |
| XOSC `hash_1` | Weak (48 bits); only the server's rate limits protect it |
| SRAM checksum | Integrity against accidents only |

The console's security rests on the standard primitives; the known practical way to run unsigned code is a hardware glitch, not
a break of the cryptography. `rot_sum`'s borrow test reads a value after it was updated; whether the console's original does the
same was not checked again.
