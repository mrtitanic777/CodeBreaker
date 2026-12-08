# x360-nand: CodeBreaker's own Xbox 360 NAND tool

Code: `src/formats/xbox/nand360/` (library `image`, `synth`, `pico`, `serial`, command `command`). Facts: [nand-spec.md](nand-spec.md).
Registered as the `x360-nand` command of `codebreaker`.

## What it does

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

## Trying it with no hardware

1. `codebreaker x360-nand synth work\nand-tool\test16.bin --bad 5` makes a 16 MB image with spares.
2. Install a virtual COM pair (for example com0com; any pair that joins two ports works): say COM11 <-> COM12.
3. Terminal A: `codebreaker x360-nand simulate --image work\nand-tool\test16.bin --port COM11`.
4. Terminal B: `codebreaker x360-nand pico read out.bin --port COM12`, then `x360-nand health out.bin`.

The simulator only knows the PicoFlasher protocol of the spec; the library tests also drive it over an in-memory wire, so they need no ports.
The simulator's firmware version (`--version`) and an eMMC mode (`--emmc`, 512-byte sectors) are options.

## Safety

Reading is always allowed. Writes and erases need `--confirm-write` and, in the library, a `WriteConsent` value that only
`WriteConsent::from_flag(true)` makes. No test opens a real port. The tool never prints key material.
