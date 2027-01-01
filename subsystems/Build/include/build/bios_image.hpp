// build/bios_image.hpp -- a Dell BIOS's chip image made again from the folder `extract` wrote: the inverse of `extract` on a BIOS update.
//
//     build FOLDER [OUT.rom]
//
// FOLDER holds bios.rom (the original chip, which is only read) and blocks/NN-XX.bin: block XXh as the NNth of the chain, unpacked. A block
// that was changed is packed again, a new one (NN behind the last) is added, and one that is not there is left out. A picture changed in
// pictures/ is made into its block. An untouched folder gives the original chip's image, byte for byte. The image is for a chip programmer
// or an emulator; Dell's own updater has a checksum of its own over it and is not made again.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "core/bytes.hpp"
#include "core/cli.hpp"

namespace cb::build::bios_image {

struct Made {
    Bytes rom;
    std::vector<std::string> changes;   // one line for each block that is not the original's
    std::size_t room = 0;               // bytes still free
};

// Whether a folder is one that `extract` wrote from a BIOS update: bios.rom and blocks/.
bool is_folder(const std::filesystem::path& folder);

// UsageError when the folder's files do not say what to do (two files for one place, a block and its picture both changed).
Made make(const std::filesystem::path& folder);

cli::Command command();

}  // namespace cb::build::bios_image
