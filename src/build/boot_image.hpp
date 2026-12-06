// build/boot_image.hpp -- a Windows 1.x boot image (WIN100.BIN with WIN100.OVL) made again, with modules rebuilt from source in place of
// the original's: the inverse of `extract` on one.
//
//     boot-image WIN100.BIN OUTDIR [KERNEL.EXE GDI.EXE ...]
//
// Each module given takes the place of the original's module of the same module name; the others are the original's own. The layout is
// Setup's (formats/ne.hpp fuse_boot_image); the files written are named as the original's.
#pragma once

#include "core/cli.hpp"

namespace cb::build::boot_image {

cli::Command command();

}  // namespace cb::build::boot_image
