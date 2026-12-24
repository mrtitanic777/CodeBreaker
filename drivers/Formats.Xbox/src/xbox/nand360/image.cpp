#include "formats/xbox/nand360/image.hpp"

#include <algorithm>
#include <format>

#include "core/error.hpp"
#include "formats/xbox/crypto/nand_tool.hpp"

namespace cb::formats::xbox::nand360 {

namespace {

namespace nt = crypto::nand_tool;

bool all_of_byte(ByteView v, std::uint8_t b) { return std::ranges::all_of(v, [b](std::uint8_t x) { return x == b; }); }

constexpr std::size_t kMaxScanPages = 8192;

// A 1 GB part's marker: a spare whose block type is 0x2C with 05 30 04 at bytes 7..9.
bool has_1gb_marker(ByteView image) {
    for (std::size_t at = kPage; at + kSpare <= image.size(); at += kFullPage) {
        if ((image[at + 12] & 0x3F) == 0x2C && image[at + 7] == 5 && image[at + 8] == 0x30 && image[at + 9] == 4) return true;
    }
    return false;
}

std::string mb(std::uint64_t n) { return std::format("{} MB", n >> 20); }

}  // namespace

int identify_layout(ByteView spare) {
    if (spare.size() < kSpare) throw UsageError("a spare is 16 bytes");
    if (spare[5] == 0 && spare[0] == 0xFF) return 2;
    if (spare[5] == 0xFF) return spare[0] == 0 ? 1 : 0;
    return 1;
}

bool has_spare(ByteView data) {
    const std::size_t pages = std::min(data.size() / kFullPage, kMaxScanPages);
    for (std::size_t p = 0; p < pages; ++p) {
        const ByteView s = data.subspan(p * kFullPage + kPage, kSpare);
        const ByteView ecc = s.subspan(12, 4);
        if ((s[0] == 0xFF || s[5] == 0xFF) && !all_of_byte(s, 0xFF) && !all_of_byte(ecc, 0xFF) && !all_of_byte(ecc, 0) && s[3] == 0 && s[4] == 0) return true;
    }
    return false;
}

ImageInfo identify(ByteView image) {
    ImageInfo info;
    info.size = image.size();
    if (info.size == kEmmcBytes) {
        info.kind = Kind::Emmc;
        info.description = "4 GB eMMC system partition (48 MB, no spares, ECC done by the chip)";
        return info;
    }
    const bool spared_size = info.size == kSize16 || info.size == kSize64 || info.size == kSize256 || info.size == kSize512 || info.size == kSize1024;
    if (!spared_size) {
        if (info.size == (16u << 20) || info.size == (64u << 20)) {   // the same flash without spares
            info.kind = info.size == (16u << 20) ? Kind::Small16 : Kind::Small64;
            info.pages_per_block = 32;
            info.description = mb(info.size) + " raw (no spares)";
            return info;
        }
        info.description = std::format("unknown size {} bytes", info.size);
        return info;
    }
    if (!has_spare(image)) {
        info.description = "raw-with-spares size but no spare layout recognised";
        return info;
    }
    info.has_spare = true;
    // the spare of block 1's first page (page 32): block 0 has id 0, which reads as layout 1 in a layout-0 spare
    info.layout = identify_layout(image.subspan(32 * kFullPage + kPage, kSpare));
    if (info.size == kSize16) {
        if (info.layout == 2) { info.description = "a 16 MB image cannot use the big-block layout"; info.has_spare = false; return info; }
        info.kind = Kind::Small16;
        info.pages_per_block = 32;
        info.description = info.layout == 0 ? "16 MB small-block, layout 0 (Xenon-class)" : "16 MB small-block, layout 1 (big-on-small)";
        return info;
    }
    if (info.layout != 2) {
        if (info.size != kSize64) { info.description = "a big-block size with a small-block spare layout"; info.has_spare = false; return info; }
        info.kind = Kind::Small64;
        info.pages_per_block = 32;
        info.description = info.layout == 0 ? "64 MB small-block, layout 0" : "64 MB small-block, layout 1 (big-on-small)";
        return info;
    }
    if (info.size == kSize1024 || has_1gb_marker(image)) {
        info.kind = Kind::Big1024;
        info.pages_per_block = 512;
        info.description = "1 GB big-block (512 pages, 256 KiB blocks)" + std::string(info.size == kSize64 ? ", system area only" : "");
        return info;
    }
    info.pages_per_block = 256;
    if (info.size == kSize256) { info.kind = Kind::Big256; info.description = "256 MB big-block (128 KiB blocks)"; }
    else if (info.size == kSize512) { info.kind = Kind::Big512; info.description = "512 MB big-block (128 KiB blocks)"; }
    else { info.kind = Kind::BigSystem64; info.description = "big-block system area, 64 MB (the part's full size is not stored)"; }
    return info;
}

Bytes strip_spares(ByteView image) {
    const std::size_t pages = image.size() / kFullPage;
    Bytes out;
    out.reserve(pages * kPage);
    for (std::size_t p = 0; p < pages; ++p) append(out, image.subspan(p * kFullPage, kPage));
    return out;
}

Bytes add_spares(ByteView raw, int layout, std::uint32_t first_block, int pages_per_block) {
    if (layout < 0 || layout > 2) throw UsageError("the spare layout is 0, 1 or 2");
    if (pages_per_block <= 0) throw UsageError("pages per block must be positive");
    const std::size_t pages = (raw.size() + kPage - 1) / kPage;
    Bytes meta(pages * kSpare, 0);
    for (std::size_t p = 0; p < pages; ++p) {
        std::uint8_t* s = &meta[p * kSpare];
        const std::uint32_t id = first_block + static_cast<std::uint32_t>(p / static_cast<std::size_t>(pages_per_block));
        switch (layout) {
            case 0: s[5] = 0xFF; s[0] = static_cast<std::uint8_t>(id); s[1] = static_cast<std::uint8_t>(id >> 8); break;
            case 1: s[5] = 0xFF; s[1] = static_cast<std::uint8_t>(id); s[2] = static_cast<std::uint8_t>(id >> 8); break;
            default: s[0] = 0xFF; s[1] = static_cast<std::uint8_t>(id); s[2] = static_cast<std::uint8_t>(id >> 8); break;
        }
    }
    Bytes padded(raw.begin(), raw.end());
    padded.resize(pages * kPage, 0);
    return nt::add_spare(padded, ByteView(meta));
}

Bytes relayout(ByteView image, int new_layout) {
    const ImageInfo info = identify(image);
    if (!info.has_spare || info.layout == 2 || info.pages_per_block != 32) throw UsageError("only small-block images with spares change layout");
    if (new_layout != 0 && new_layout != 1) throw UsageError("the new layout is 0 or 1");
    const BadBlockReport bad = bad_blocks(image, info);
    Bytes out = add_spares(strip_spares(image), new_layout, 0, 32);
    constexpr std::size_t block_bytes = 32 * kFullPage;
    for (const BadBlock& b : bad.bad) {
        for (std::size_t p = 0; p < 32; ++p) {
            const std::size_t at = b.block * block_bytes + p * kFullPage;
            out[at + kPage + 5] = 0;
            nt::fix_page_ecc(ByteView(out.data() + at, kPage), ByteSpan(out.data() + at + kPage, kSpare));
        }
    }
    return out;
}

BadBlockReport bad_blocks(ByteView image, const ImageInfo& info) {
    BadBlockReport r;
    if (!info.has_spare || info.pages_per_block == 0) return r;
    const std::size_t ppb = static_cast<std::size_t>(info.pages_per_block), block_bytes = ppb * kFullPage;
    const bool big = info.pages_per_block > 32;
    r.blocks = static_cast<std::uint32_t>(image.size() / block_bytes);
    const std::uint32_t system_blocks = big ? static_cast<std::uint32_t>(kSize64 / block_bytes) : std::min<std::uint32_t>(r.blocks, 1024);
    r.reserve_count = info.pages_per_block == 512 ? 16 : 32;
    r.reserve_start = (big ? system_blocks : std::min<std::uint32_t>(system_blocks, r.blocks)) - r.reserve_count;
    for (std::uint32_t b = 0; b < r.blocks; ++b) {
        const ByteView block = image.subspan(b * block_bytes, block_bytes);
        std::string reason;
        for (std::size_t p = 0; p < ppb && reason.empty(); ++p) {
            const ByteView s = block.subspan(p * kFullPage + kPage, kSpare);
            if (all_of_byte(s, 0)) reason = std::format("spare of page {} is all zero", p);
            else if (!big && s[5] != 0xFF) reason = std::format("bad-block mark (spare byte 5 = {:02X}) on page {}", s[5], p);
            else if (big && p == 0 && s[0] != 0xFF) reason = std::format("bad-block mark (spare byte 0 = {:02X}) on page 0", s[0]);
        }
        if (!reason.empty()) r.bad.push_back({b, reason, std::nullopt});
    }
    // a reserve block whose own number field names a block below the reserve area stands in for that block
    if (r.blocks >= r.reserve_start + r.reserve_count) {
        for (std::uint32_t b = r.reserve_start; b < r.reserve_start + r.reserve_count; ++b) {
            const ByteView s = image.subspan(b * block_bytes + kPage, kSpare);
            const std::uint32_t id = info.layout == 0 ? (s[0] | (s[1] << 8)) : (s[1] | (s[2] << 8));
            if (id >= r.reserve_start || id == 0 || id == 0xFFFF) continue;
            for (BadBlock& bad : r.bad) if (bad.block == id && !bad.replaced_by) bad.replaced_by = b;
        }
    }
    for (const BadBlock& bad : r.bad) if (!bad.replaced_by) ++r.unmapped;
    return r;
}

Health check(ByteView image) {
    Health h;
    h.info = identify(image);
    h.pages = image.size() / (h.info.has_spare ? kFullPage : kPage);
    if (h.info.kind == Kind::Unknown) h.problems.push_back("not a recognised NAND image: " + h.info.description);
    if (h.info.has_spare) {
        h.bad_ecc_pages = nt::verify_ecc(image).size();
        if (h.bad_ecc_pages) h.problems.push_back(std::format("{} pages have a wrong ECC", h.bad_ecc_pages));
        h.blocks = bad_blocks(image, h.info);
        if (h.blocks.unmapped) h.problems.push_back(std::format("{} bad blocks have no stand-in in the reserve area", h.blocks.unmapped));
    }
    if (h.info.kind != Kind::Unknown) {
        const Bytes raw = h.info.has_spare ? strip_spares(image) : Bytes(image.begin(), image.end());
        h.header_magic = raw.size() > 2 && raw[0] == 0xFF && raw[1] == 0x4F;
        if (!h.header_magic) h.problems.push_back("no flash header (FF 4F) at the start");
        h.chain = crypto::bootchain::scan(raw);
        using crypto::bootchain::StageKind;
        const auto has = [&](StageKind k) { return std::ranges::any_of(h.chain.stages, [k](const auto& s) { return s.kind == k; }); };
        h.chain_complete = has(StageKind::Cb) && has(StageKind::Cd) && has(StageKind::Ce);
        if (!h.chain_complete) h.problems.push_back("the boot chain is incomplete (needs CB, CD and CE)");
    }
    return h;
}

std::string report(const Health& h) {
    std::string out = std::format("Image: {} ({} bytes)\n", h.info.description, h.info.size);
    out += std::format("  spares: {}   layout: {}   pages/block: {}   pages: {}\n", h.info.has_spare ? "yes" : "no",
                       h.info.layout < 0 ? std::string("-") : std::to_string(h.info.layout), h.info.pages_per_block, h.pages);
    if (h.info.has_spare) {
        out += std::format("  ECC: {} of {} pages wrong\n", h.bad_ecc_pages, h.pages);
        out += std::format("  blocks: {}   reserve area: {}..{}   bad: {}   without stand-in: {}\n", h.blocks.blocks, h.blocks.reserve_start,
                           h.blocks.reserve_start + h.blocks.reserve_count - 1, h.blocks.bad.size(), h.blocks.unmapped);
        for (const BadBlock& b : h.blocks.bad)
            out += std::format("    block {:#06x}: {}{}\n", b.block, b.reason, b.replaced_by ? std::format(" -> block {:#06x}", *b.replaced_by) : std::string());
    }
    out += std::format("  header magic: {}\n", h.header_magic ? "ok" : "missing");
    out += "  boot chain:\n";
    for (const auto& s : h.chain.stages) out += std::format("    {:<12} build {:<5} at {:#08x}  size {:#x}\n", s.name, s.build, s.offset, s.size);
    out += h.problems.empty() ? "Result: healthy\n" : "Result: " + std::to_string(h.problems.size()) + " problem(s)\n";
    for (const std::string& p : h.problems) out += "  - " + p + "\n";
    return out;
}

FlashConfig decode_flash_config(std::uint32_t raw) {
    FlashConfig c;
    c.raw = raw;
    c.major = static_cast<int>((raw >> 17) & 3);
    c.minor = static_cast<int>((raw >> 4) & 3);
    c.no_device = raw == 0 || raw == 0xFFFFFFFFu;
    c.emmc = (raw & 0xF0000000u) == 0xC0000000u;
    if (c.no_device || c.emmc || c.major > 2) return c;
    c.family = c.major == 0 ? "Xenon/Zephyr/Falcon" : c.major == 1 ? "Jasper/Trinity" : "Corona/Winchester";
    if (c.major == 0) {
        c.pages_per_block = 32;
        c.total_blocks = 512u << c.minor;
        c.system_blocks = c.total_blocks;
    } else if (c.minor <= 1) {
        c.pages_per_block = 32;
        c.total_blocks = (c.major == 2 && c.minor == 1) ? 4096 : 1024;
        c.system_blocks = c.total_blocks;
    } else {
        const int n = static_cast<int>(((raw >> 19) & 3) + ((raw >> 21) & 0xF));
        if (n >= 25) return c;
        c.pages_per_block = c.minor == 2 ? 256 : 512;
        c.total_blocks = (c.minor == 2 ? 64u : 32u) << n;
        c.system_blocks = c.minor == 2 ? 512 : 256;
    }
    if (c.total_blocks < c.system_blocks) return c;
    c.supported = true;
    const std::uint64_t block_bytes = static_cast<std::uint64_t>(c.pages_per_block) * kPage;
    c.total_data_bytes = c.total_blocks * block_bytes;
    c.system_data_bytes = c.system_blocks * block_bytes;
    return c;
}

std::uint32_t flash_config_for(const ImageInfo& info) {
    switch (info.kind) {
        case Kind::Small16: return info.layout == 0 ? 0x10u : (1u << 17);               // XSB minor 1: 1024 blocks / PSB minor 0
        case Kind::Small64: return (2u << 17) | (1u << 4);                              // KSB minor 1: 4096 blocks
        // big-block: the size exponent n is bits 19-20 plus bits 21-24
        case Kind::BigSystem64: return (1u << 17) | (2u << 4) | (3u << 19);                      // n=3: 64<<3 = 512 blocks of 256 pages
        case Kind::Big256: return (1u << 17) | (2u << 4) | (3u << 19) | (2u << 21);              // n=5: 2048 blocks = 256 MB
        case Kind::Big512: return (1u << 17) | (2u << 4) | (3u << 19) | (3u << 21);              // n=6: 4096 blocks = 512 MB
        case Kind::Big1024: return (1u << 17) | (3u << 4) | (3u << 19) | (4u << 21);             // minor 3, n=7: 32<<7 blocks of 512 pages
        default: return 0;
    }
}

}  // namespace cb::formats::xbox::nand360
