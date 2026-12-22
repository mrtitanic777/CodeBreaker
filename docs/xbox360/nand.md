[Documentation](../README.md) / [Xbox 360](README.md) / NAND

# Xbox 360 NAND images

CodeBreaker's own NAND tool reads Xbox 360 NAND images and talks to a PicoFlasher programmer. This page has three parts: the
tool, the facts it uses (written in our own words), and a design note for building RGH or JTAG images, which is **not
implemented**.

## At a glance

| Question | Answer |
|---|---|
| The command | `codebreaker xbox nand` (old name `x360-nand`) |
| What it does | Identifies an image, checks its ECC, bad blocks and boot chain, converts spare layouts, and reads a console through a PicoFlasher |
| Writes | Only with `--confirm-write`. No test opens a real port |
| Code | `Drivers/Formats.Xbox/src/xbox/nand360/` |
| Not done | Building RGH or JTAG images (design only, below) |

**Jump to:** [The tool](#the-tool) · [The facts](#the-facts) · [Building images: design only](#building-images-design-only)

## The tool

Code: `Drivers/Formats.Xbox/src/xbox/nand360/` (library `image`, `synth`, `pico`, `serial`, command `command`). Facts: [the facts](#the-facts).
Registered as `codebreaker xbox nand` (old name `x360-nand`).

### What it does

| Command | Purpose |
|---|---|
| `x360-nand identify <image>` | kind (16/64 MB small-block, big-block system area, eMMC), spares or not, spare layout |
| `x360-nand health <image>` | page ECC, bad blocks and stand-ins, flash header, boot chain (CB, CB_B, CD, CE); exit 1 on problems |
| `x360-nand bad-blocks <image>` | the bad-block list |
| `x360-nand convert <in> <out> --layout 0|1` | a small-block image into the other spare layout, data and bad-block marks kept |
| `x360-nand strip <in> <out>` / `add-spares <in> <out> --layout N` | 528-byte pages <-> 512-byte pages (block numbers and page ECC are made) |
| `x360-nand synth <out> --kind small16 --bad 5` | a made-up test image (no console data) |
| `x360-nand simulate --image F --port COMn` | a virtual PicoFlasher serving that image |
| `x360-nand pico ports / version / config / read <out>` | the real PicoFlasher (read-only) |
| `x360-nand pico write <file> --confirm-write` / `erase --first N --count N --confirm-write` | change the console: never without the flag |

The boot-chain rows reuse `crypto bootchain`; the page ECC is `crypto/nand_tool`.

### Trying it with no hardware

1. `codebreaker x360-nand synth work\nand-tool\test16.bin --bad 5` makes a 16 MB image with spares.
2. Install a virtual COM pair (for example com0com; any pair that joins two ports works): say COM11 <-> COM12.
3. Terminal A: `codebreaker x360-nand simulate --image work\nand-tool\test16.bin --port COM11`.
4. Terminal B: `codebreaker x360-nand pico read out.bin --port COM12`, then `x360-nand health out.bin`.

The simulator only knows the PicoFlasher protocol of the spec; the library tests also drive it over an in-memory wire, so they need no ports.
The simulator's firmware version (`--version`) and an eMMC mode (`--emmc`, 512-byte sectors) are options.

### Safety

Reading is always allowed. Writes and erases need `--confirm-write` and, in the library, a `WriteConsent` value that only
`WriteConsent::from_flag(true)` makes. No test opens a real port. The tool never prints key material.

## The facts

Facts only, in our own words. They were checked for numbers and byte positions against a third-party tool; nothing here follows its
code structure or names, and this page does not record which tool it was. No Microsoft-derived material is shipped, and no keys
appear here.

### 1. Pages and spares

- A flash page holds 512 data bytes. A *raw dump with spares* adds 16 spare bytes after every page: 528 bytes per page.
- Small-block flash: 32 pages per block (16,896 bytes with spares; 16 KiB of data). Big-block flash: 256 pages (2 KB-page Type 2 parts,
  128 KiB blocks) or 512 pages (Type 3, 256 KiB blocks); the controller still addresses 512-byte pages.
- 16 MB console flash with spares = 32,768 pages x 528 = **17,301,504** bytes. 64 MB system area with spares = **69,206,016**.
  Full big-block dumps: 256 MB = 276,824,064; 512 MB = 553,648,128; 1 GB = 1,107,296,256 (all "with spares").
- Corona/Winchester 4 GB eMMC: the console's data lives in the first 48 MB only: 98,304 sectors x 512 = **50,331,648** bytes, **no spare
  bytes**; the chip does its own error correction.

### 2. Spare layout (three variants)

The block number ("block id") is stored in the spare of every page of the block, and a bad-block mark has a place of its own.

| Layout | Used by | block id | other fixed bytes |
|---|---|---|---|
| 0 | 16/64 MB small-block (Xenon, Zephyr, Falcon) | bytes 0 (low), 1 (high) | byte 5 = FF |
| 1 | small-block geometry on later boards (Jasper, Trinity, Corona NAND) | bytes 1 (low), 2 (high) | byte 5 = FF |
| 2 | big-block parts | bytes 1 (low), 2 (high) | byte 0 = FF, byte 5 = 00 |

Remaining bytes start zero; bytes 12..15 end with the 26-bit page ECC (already implemented in `crypto/nand_tool.hpp`: page_ecc, fix_page_ecc).
A byte-12 low-6-bit "block type" tags file-system blocks (0x30 = root, 0x2C = the 1 GB geometry marker together with bytes 7..9 = 05 30 04).

**Layout identification** from the spare of page 32 (the first page of block 1; block 0 would read id 0): byte5 == 00 and byte0 == FF -> 2; byte5 == FF and byte0 == 00 -> 1; byte5 == FF -> 0; else 1.
For the block-id of page *p* of an image whose first block is *b0*: small-block `p / 32 + b0`; big-block `p / pagesPerBlock + b0`.

### 3. Does an image carry spares? (heuristic)

Look at the data a page-pitch (528) apart. A page is "spare-bearing" if, at its spare (offset page*528+512), byte 0 or byte 5 is FF, the
last four bytes of the first 16 (bytes 12..15) are neither all FF nor all 00, and bytes 3 and 4 are 00. Finding one such page in the first
~256 block-sized steps means yes. Equivalent cheap pre-check: a raw-with-spares size (see section 1). An un-ECC step simply copies 512 of
every 528 bytes; the reverse step builds the spare from the layout and the block counter, then fills in the ECC.

### 4. Image kinds (by size, then content)

| Size | Kind |
|---|---|
| 50,331,648 | eMMC system partition, no spares, no ECC |
| 17,301,504 | 16 MB small-block; layout 0 = XSB board family, layout 1 = big-on-small (Jasper/Trinity/Corona NAND) |
| 69,206,016 | 64 MB system area: small-block if the geometry is 32 pages/block (layouts 0/1), else a big-block system area |
| 276,824,064 / 553,648,128 | full 256 / 512 MB big-block dumps (layout 2) |
| 1,107,296,256 | 1 GB big-block (512 pages/block), or a 64 MB system area of a 1 GB part when the 0x2C marker (section 2) is seen |
| 16,777,216 / 67,108,864 / 536,870,912 ... | the same flash without spares ("raw", 512-byte pages), kinds as above |

Anything else is unknown. A spare-bearing size with no recognisable spare is unusable.

### 5. Console flash configuration word (SFCX)

A 32-bit word the programmer reads from the console's flash controller. 0 or FFFFFFFF = no device. Top nibble C (word & F0000000 == C0000000) =
eMMC. Otherwise: *major* = bits 17-18 (0 = Xenon-class "XSB", 1 = Jasper/Trinity "PSB", 2 = Corona "KSB", 3 = unsupported), *minor* = bits 4-5.

- XSB: 32 pages/block, blocks = 512 << minor (8, 16, 32, 64 MB of data at 16 KiB per block); system = all.
- PSB/KSB with minor 0 or 1: 32 pages/block, 1024 blocks (KSB minor 1: 4096); system = all.
- minor 2: 256 pages/block; total blocks = 64 << n; system area 512 blocks. minor 3: 512 pages/block; total = 32 << n; system area 256 blocks.
  n = bits 19-20 + bits 21-24 (the sum; n >= 25 is invalid).
- Total size = blocks x pagesPerBlock x 512. Spare-bearing size = x 528. If the part is larger than its system area it has a memory unit.
- Reserve area (for bad-block remaps): last 32 blocks of the system area (small-block), last 4 MiB / block size for big-block.

### 6. Bad blocks

- A block is bad if any of its pages has an all-zero spare. Small-block: also if spare byte 5 of any page is not FF. Big-block: also if spare
  byte 0 of the *first* page is not FF.
- Small blocks remap into the reserve area: a reserve block's spare data names (in its first bytes, big-endian block number) the bad block it
  replaces. Report: bad block list, which are remapped, and whether the reserve area is exhausted.

### 7. Boot chain (see also `crypto/bootchain.hpp`)

The image starts with a flash header: magic FF 4F, build, QFE, flags, boot-loader entry, size, and at +8 the offset of the first loader (CB,
usually 0x8000) and the size of the SMC area. Each loader stage has a 16-byte big-endian header (magic "CB"/"SB"/"CD"/"CE"/"CF"/"CG", build,
pairing, flags, entry, size); stage order in the image: SMC, CB (2BL), CB_B, CD (4BL), CE (5BL) and later CF/CG. A stage is plausible when
build != 0 and 0 < size <= 16 MB. An image whose header-named chain is complete (the stage after each ends where the next begins) is "intact".

### 8. PicoFlasher serial protocol

- Found as a USB serial port with VID 600D / PID 7001 (several interfaces: take the lowest interface number's port).
- Host to device: 1 command byte, then a 32-bit **little-endian** argument (block/page number or count), then any payload. Replies are
  little-endian too; status 0 = success.
- Commands: 0 GET_VERSION (reply: u32; firmware >= 2 required; < 3 no eMMC; >= 4 SMC control, erase; >= 5 streamed writes and SPI clock),
  1 GET_FLASH_CONFIG (u32 SFCX word), 2 READ_FLASH (arg = page; reply u32 status + 528 bytes), 3 WRITE_FLASH (arg = page; payload 528 bytes; reply
  u32 status), 4 READ_FLASH_STREAM (arg = page count; then for each page u32 status + 528 bytes), 5 ERASE_FLASH (arg = first page of a block; reply
  u32), 6 WRITE_FLASH_STREAM (arg = count; host sends pages in groups of 8, then one 00 byte; device answers u32 status),
  32 SET_SMC_WORKAROUND, 33 STOP_SMC, 34 START_SMC, 35 SET_SMC_DBG_EN, 36 READ_REG, 37 WRITE_REG, 38 I2C_TRANSFER, 39 SET_SPI_CLOCK (arg kHz; reply u32 actual Hz),
  80 EMMC_DETECT (reply u8), 81 EMMC_INIT (u32), 82 GET_CID (16), 83 GET_CSD (16), 84 GET_EXT_CSD (512), 85 EMMC_READ (arg sector; u32 + 512),
  86 EMMC_READ_STREAM, 87 EMMC_WRITE, 88 EMMC_WRITE_STREAM, 254 REBOOT_TO_BOOTLOADER. eMMC pages are 512 bytes (no spares).
- Normal session: drain input, GET_VERSION, (v4+) SET_SMC_WORKAROUND + STOP_SMC, ... , START_SMC on close. Stream read from page 0 uses the
  single stream command; a read from elsewhere issues READ_FLASH per page. Streamed writes only from page 0.
- Dump sizes: small-block = every page (528 each); big-block with memory unit: either the system area only or the whole device;
  eMMC: 98,304 sectors.
- Reading is safe; writing and erasing change the console: never default.

## Building images: design only

Status: **design, nothing implemented.** Building a bootable hacked image means taking a console's own flash (its keyvault and bootloaders,
unique per console and CPU key) and producing a new flash with patched loaders and a hacked kernel. This note says how CodeBreaker could do
that without shipping xeBuild or any Microsoft-derived file, and what must be decided first.

### What an image builder does

1. Reads a donor/console dump: the flash header, the SMC, the keyvault (kept as is, encrypted under the console's CPU key) and the loader chain.
2. Takes a retail kernel/hypervisor update (the XEX2/`xboxkrnl` patch set Microsoft released) and lays it into the flash file system.
3. Applies the exploit's loader patches (an RGH glitch-timed CB_B, a JTAG hypervisor patch) and fixes headers, hashes and signatures.
4. Writes spares and ECC (done: `add_spares`), maps bad blocks and the reserve area (reading done: `bad_blocks`), and verifies the result.

### Options

**A. Drive a user-supplied xeBuild (recommended first step).** CodeBreaker writes the configuration and file layout, runs the user's own
xeBuild executable and data folder through `core/process`, then re-reads the result with `health` and `identify` and refuses to write it unless
the checks pass. We ship no xeBuild, no kernels, no patches. Needs: a settings path (`xbox360_xebuild`), a typed options model (`flashplan` already
maps console + hack to image type and secure-boot block), and a clean-room description of xeBuild's command line (public usage, not its code).

**B. Our own builder.** Reimplements steps 2-3. The file-system and header work is ours to write from the spec. The patches are the problem:
the kernel update files are Microsoft's, and RGH/JTAG patch sets are third-party work. We could ship only *recipes* (offsets and byte
changes, with expected hashes) and apply them to files the user supplies; the user then provides every protected input and we ship none.

**C. Verify-only.** Never build; only check an image someone else built (`health`, plus bootchain consistency checks and a patch-recipe
comparison). Safest legally and still useful.

### Open questions

Legal: Is shipping byte-level patch recipes for Microsoft binaries acceptable, or only the user-supplied path? Do exploit patch sets carry their
authors' licences, and may they be described at all? Does a builder that signs images touch anti-circumvention law in the user's country?

Technical: Which CPU-key handling is needed (our `cpu_key` tools exist; the key is never printed or stored in logs)? How to prove a built image
without hardware (a boot simulator is out of reach; static checks only)? How are per-console keyvault fixes (region, DVD key) kept inside our
no-secrets rule? Which kernel versions and board types to support first? How is the build verified against a known-good public image?

Safety: A wrong image can brick a console; the writer must require an explicit confirm and a prior read-back of the original flash.

### Recommendation

Do C first (small, safe), then A behind a setting. Decide B only after the legal questions are answered by the owner.
