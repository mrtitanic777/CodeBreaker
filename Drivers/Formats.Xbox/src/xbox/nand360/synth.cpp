#include "formats/xbox/nand360/synth.hpp"

#include "core/error.hpp"
#include "formats/xbox/crypto/nand_tool.hpp"

namespace cb::formats::xbox::nand360 {

namespace {

namespace nt = crypto::nand_tool;

void put16(Bytes& b, std::size_t at, std::uint16_t v) { b[at] = static_cast<std::uint8_t>(v >> 8); b[at + 1] = static_cast<std::uint8_t>(v); }
void put32(Bytes& b, std::size_t at, std::uint32_t v) { put16(b, at, static_cast<std::uint16_t>(v >> 16)); put16(b, at + 2, static_cast<std::uint16_t>(v)); }

// A boot stage: the 16-byte header, a 16-byte salt, and a body of made-up bytes.
void stage(Bytes& b, std::size_t at, char m0, char m1, std::uint16_t build, std::uint32_t size, std::uint32_t& state) {
    b[at] = static_cast<std::uint8_t>(m0);
    b[at + 1] = static_cast<std::uint8_t>(m1);
    put16(b, at + 2, build);
    put16(b, at + 4, 0);
    put16(b, at + 6, 0);
    put32(b, at + 8, 0x00010000);
    put32(b, at + 12, size);
    for (std::size_t i = 16; i < size; ++i) {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        b[at + i] = static_cast<std::uint8_t>(state);
    }
}

}  // namespace

Bytes synthesize(const SynthSpec& spec) {
    const bool big = spec.kind == Kind::BigSystem64;
    if (spec.kind != Kind::Small16 && spec.kind != Kind::Small64 && !big) throw UsageError("synthesize makes Small16, Small64 or BigSystem64 images");
    const int layout = spec.layout >= 0 ? spec.layout : (big ? 2 : 0);
    if (big != (layout == 2)) throw UsageError("big-block images use spare layout 2, small-block images 0 or 1");
    const std::size_t data_bytes = spec.kind == Kind::Small16 ? (16u << 20) : (64u << 20);
    const int ppb = big ? 256 : 32;

    Bytes raw(data_bytes, 0xFF);
    std::uint32_t state = spec.seed ? spec.seed : 1;
    raw[0] = 0xFF; raw[1] = 0x4F;
    put16(raw, 2, 0x0001);
    put32(raw, 8, 0x8000);   // where the first loader is
    stage(raw, 0x8000, 'C', 'B', 1888, 0x2000, state);
    stage(raw, 0xA000, 'C', 'B', 1888, 0x2000, state);   // CB_B follows CB
    stage(raw, 0xC000, 'C', 'D', 17559, 0x3000, state);
    stage(raw, 0x70000, 'C', 'E', 17559, 0x4000, state);

    Bytes image = spec.spares ? add_spares(raw, layout, 0, ppb) : raw;
    if (!spec.spares) return image;

    const std::size_t block_bytes = static_cast<std::size_t>(ppb) * kFullPage;
    const auto refresh = [&](std::size_t page_at) {
        ByteSpan p(image.data() + page_at, kFullPage);
        nt::fix_page_ecc(ByteView(p.data(), kPage), p.subspan(kPage, kSpare));
    };
    for (const std::uint32_t b : spec.bad_blocks) {
        if (b == 0 || (b + 1) * block_bytes > image.size()) throw UsageError("a bad block must be a block of the image other than 0");
        for (int p = 0; p < (big ? 1 : ppb); ++p) {
            const std::size_t at = b * block_bytes + static_cast<std::size_t>(p) * kFullPage;
            image[at + kPage + (big ? 0 : 5)] = 0;
            refresh(at);
        }
    }
    for (const auto& [bad, reserve] : spec.remaps) {
        if ((reserve + 1) * block_bytes > image.size()) throw UsageError("a reserve block must be a block of the image");
        for (int p = 0; p < ppb; ++p) {
            const std::size_t at = reserve * block_bytes + static_cast<std::size_t>(p) * kFullPage;
            std::uint8_t* s = &image[at + kPage];
            if (layout == 0) { s[0] = static_cast<std::uint8_t>(bad); s[1] = static_cast<std::uint8_t>(bad >> 8); }
            else { s[1] = static_cast<std::uint8_t>(bad); s[2] = static_cast<std::uint8_t>(bad >> 8); }
            refresh(at);
        }
    }
    return image;
}

}  // namespace cb::formats::xbox::nand360
