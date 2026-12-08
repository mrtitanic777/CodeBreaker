// formats/xbox/nand360/image.hpp -- CodeBreaker's own Xbox 360 NAND image tool: what an image is, spares and ECC, bad blocks, health.
//
//     nand360::ImageInfo info = nand360::identify(bytes);          // kind, spares?, spare layout, pages per block
//     Bytes raw  = nand360::strip_spares(bytes);                    // 528-byte pages -> 512-byte pages
//     Bytes full = nand360::add_spares(raw, info.layout, first_block, pages_per_block);   // with the page ECC
//     nand360::Health h = nand360::check(bytes);  std::string text = nand360::report(h);
//
// The facts (sizes, spare layouts, the has-spare test, bad-block rules, the flash configuration word) are in docs/xbox360/nand-spec.md; the
// page ECC itself is formats/xbox/crypto/nand_tool.hpp's. Errors: FormatError for a size that is no NAND image, UsageError for bad arguments.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/bytes.hpp"
#include "formats/xbox/crypto/bootchain.hpp"

namespace cb::formats::xbox::nand360 {

inline constexpr std::size_t kPage = 512, kSpare = 16, kFullPage = 528;
inline constexpr std::uint64_t kSize16 = 17301504, kSize64 = 69206016, kSize256 = 276824064, kSize512 = 553648128, kSize1024 = 1107296256;
inline constexpr std::uint64_t kEmmcBytes = 50331648;   // 98,304 sectors of 512, no spares

enum class Kind { Unknown, Emmc, Small16, Small64, BigSystem64, Big256, Big512, Big1024 };

struct ImageInfo {
    Kind kind = Kind::Unknown;
    std::uint64_t size = 0;
    bool has_spare = false;
    int layout = -1;            // 0, 1 or 2 (spec section 2); -1 with no spares
    int pages_per_block = 0;    // 32, 256 or 512; 0 for eMMC and unknown
    std::string description;
};

// The page-pitch heuristic of the spec's section 3: does `data` hold 16 spare bytes after each 512?
bool has_spare(ByteView data);
// The layout a first page's spare shows (spec section 2). `spare` is 16 bytes.
int identify_layout(ByteView spare);
// What an image is, from its size and its content. Never throws: Kind::Unknown with a description says why.
ImageInfo identify(ByteView image);

// 528-byte pages to 512-byte pages (a trailing partial page is dropped).
Bytes strip_spares(ByteView image);
// 512-byte pages to 528-byte pages: the spare of each page holds its block number as `layout` places it, then the page ECC.
// `first_block` numbers the first block; `pages_per_block` is 32 for the small layouts, 256 or 512 for big ones.
Bytes add_spares(ByteView raw, int layout, std::uint32_t first_block, int pages_per_block);

// The same image with its spares in the other small-block layout (0 <-> 1): data and bad-block marks kept, block numbers and ECC made again.
// UsageError for an image without spares or in a big-block layout.
Bytes relayout(ByteView image, int new_layout);

struct BadBlock {
    std::uint32_t block = 0;
    std::string reason;
    std::optional<std::uint32_t> replaced_by;   // the reserve block that stands in for it
};
struct BadBlockReport {
    std::uint32_t blocks = 0;
    std::uint32_t reserve_start = 0, reserve_count = 0;
    std::vector<BadBlock> bad;
    std::size_t unmapped = 0;                   // bad blocks with no stand-in
};
BadBlockReport bad_blocks(ByteView image, const ImageInfo& info);

struct Health {
    ImageInfo info;
    std::size_t pages = 0, bad_ecc_pages = 0;
    BadBlockReport blocks;
    bool header_magic = false;                  // FF 4F at the start
    crypto::bootchain::Bootchain chain;
    bool chain_complete = false;                // CB, CD and CE found
    std::vector<std::string> problems;
};
Health check(ByteView image);
std::string report(const Health& health);

// ---- the flash configuration word (spec section 5) ---------------------------------------------------------------------
struct FlashConfig {
    std::uint32_t raw = 0;
    bool no_device = false, emmc = false, supported = false;
    int major = 0, minor = 0, pages_per_block = 0;
    std::uint32_t total_blocks = 0, system_blocks = 0;
    std::uint64_t total_data_bytes = 0, system_data_bytes = 0;
    std::string family;                         // "Xenon/Zephyr/Falcon", "Jasper/Trinity", "Corona/Winchester"
    bool has_memory_unit() const { return total_blocks > system_blocks; }
};
FlashConfig decode_flash_config(std::uint32_t raw);
// A configuration word that describes `info` (what the simulator reports); 0 for kinds with none.
std::uint32_t flash_config_for(const ImageInfo& info);

}  // namespace cb::formats::xbox::nand360
