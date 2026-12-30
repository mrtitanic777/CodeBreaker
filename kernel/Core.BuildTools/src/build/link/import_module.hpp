// What a program for Windows NT needs to reach the functions of DLLs, made as a module of the linker's own.
#pragma once

#include <cstdint>
#include <vector>

#include "build/link/object_module.hpp"

namespace cb::build::linking {

struct ImportModule {
    static constexpr std::size_t kJumps = 0, kTables = 1;       // its segments: a jump to each function, and the tables (.idata)
    ObjectModule module;
    // For each function: its jump, and the place where the loader writes its address.
    std::vector<std::uint32_t> jumps, addresses;
};
ImportModule import_module(const std::vector<const ImportedName*>& functions);

}  // namespace cb::build::linking
