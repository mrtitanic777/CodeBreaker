// formats/xbox/nand360/command.hpp -- the `x360-nand` command: CodeBreaker's own Xbox 360 NAND tool.
//
//   x360-nand identify  <image>                          what the image is (kind, spares, layout)
//   x360-nand health    <image>                          image health: ECC, bad blocks, header, boot chain
//   x360-nand bad-blocks <image>                         the bad-block list and their stand-ins
//   x360-nand strip     <in> <out>                       528-byte pages to 512-byte pages
//   x360-nand convert   <in> <out> --layout 0|1          a small-block image into the other spare layout
//   x360-nand add-spares <in> <out> [--layout N] [--first-block N] [--pages-per-block N]
//   x360-nand synth     <out> [--kind small16|small64|big64] [--layout N] [--no-spares] [--bad N]...   a made-up test image
//   x360-nand simulate  --image F --port COMn [--emmc] [--version N] [--seconds N]   a virtual PicoFlasher on a serial port
//   x360-nand pico ports | version | config | read <out> | write <file> | erase     the real PicoFlasher (writes need --confirm-write)
//
// Attaching the virtual programmer: see docs/xbox360/nand-tool.md (a virtual COM pair such as com0com; one end for `simulate`, one for `pico`).
#pragma once

#include "core/cli.hpp"

namespace cb::formats::xbox::nand360 {

cli::Command command();

}  // namespace cb::formats::xbox::nand360
