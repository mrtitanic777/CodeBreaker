// formats/xbox/nand360/synth.hpp -- synthetic NAND images for tests and for the virtual programmer: made-up bytes with a real image's shape
// (flash header, a boot chain of CB, CB_B, CD and CE headers, spares with block numbers and page ECC, chosen bad blocks), and nothing
// from any console. Deterministic: the same spec gives the same bytes.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "formats/xbox/nand360/image.hpp"

namespace cb::formats::xbox::nand360 {

struct SynthSpec {
    Kind kind = Kind::Small16;                       // Small16, Small64 or BigSystem64
    int layout = -1;                                 // -1: 0 for small, 2 for big
    bool spares = true;                              // false: the raw 512-byte-page form
    std::uint32_t seed = 1;
    std::vector<std::uint32_t> bad_blocks;           // marked bad (not block 0)
    std::vector<std::pair<std::uint32_t, std::uint32_t>> remaps;   // {bad block, reserve block that stands in for it}
};

Bytes synthesize(const SynthSpec& spec);

}  // namespace cb::formats::xbox::nand360
