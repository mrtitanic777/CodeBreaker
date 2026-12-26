// build/memory_files.hpp -- the files one run of a built-in compiler or linker is given in memory, and the object it leaves there
// (CbToolRun's files and wrote): what is neither written to the disk nor read from it.
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build {

struct MemoryFiles {
    std::vector<std::pair<std::string, ByteView>> given;   // by name in the run's folder; the bytes are the caller's, good for the run
    bool keep_object = false;                              // the object the compile makes comes back in `object`, not as a file
    std::optional<Bytes> object;
};

}  // namespace cb::build
