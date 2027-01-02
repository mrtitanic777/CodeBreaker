// decompile/alloca_blocks.hpp -- Microsoft's `_alloca(size)` in 32-bit x86 code, shown to the decompiler.
//
// The compiler writes it as `call __alloca_probe`, the size in EAX, and takes the block's address from ESP: `mov esi, esp`. Read as written, ESP is at a
// place nothing knows from there on, and every argument pushed after it is a store relative to the block: arithmetic on the frame, which another
// compiler's frame does not bear. So the decompiler is given other bytes for it (`bytes` lines before the module's own): the call is a jump to code in
// memory of its own, which calls a function named _alloca with the size as its argument, and the block's address is taken from EAX. ESP stays where it
// was; the function's end takes it from EBP as it did.
#pragma once

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "decompile/describe.hpp"
#include "formats/pe.hpp"

namespace cb::decompile::allocas {

using describe::Va;

inline constexpr std::string_view kAlloca = "_alloca";

struct Shown {
    std::vector<Va> places;            // each call shown so
    std::vector<std::string> lines;    // the description's lines, its `bytes` to come before the module's own
};

// The calls of `probes`, the module's stack probes, whose size is no constant; the bytes are written to a file in `outdir`.
Shown show(const formats::pe::Image& image, const std::set<Va>& probes, const std::filesystem::path& outdir);

}  // namespace cb::decompile::allocas
