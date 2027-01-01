#include "formats/dell_bios.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <numeric>
#include <set>
#include <utility>

#include "core/error.hpp"
#include "core/fs.hpp"
#include "formats/deflate.hpp"
#include "formats/dos.hpp"
#include "formats/read.hpp"

namespace cb::formats::dell_bios {

namespace {

constexpr const char* kReader = "dell_bios";
constexpr std::string_view kMark = "DellBIOS";
constexpr std::size_t kMarkRoom = 64;          // the gzip stream begins within this many bytes of the mark
constexpr std::size_t kBankSize = 0x10000;     // a chip's image is whole 64 KB banks
constexpr std::size_t kLargestRom = 16u << 20;
constexpr std::size_t kBlockHead = 3;

std::uint32_t u16(ByteView b, std::size_t at) { return get<std::uint16_t>(b, at, kReader); }

void put16(Bytes& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

// Where the last section of a PE file ends in it.
std::optional<std::uint64_t> end_of_sections(ByteView file) {
    if (!starts_with(file, 0, "MZ")) return std::nullopt;
    const std::uint64_t pe = try_get<std::uint32_t>(file, 0x3C).value_or(0);
    if (pe == 0 || !starts_with(file, pe, std::string_view("PE\0\0", 4))) return std::nullopt;
    const std::uint32_t sections = try_get<std::uint16_t>(file, pe + 6).value_or(0);
    const std::uint64_t table = pe + 24 + try_get<std::uint16_t>(file, pe + 20).value_or(0);
    std::uint64_t end = 0;
    for (std::uint32_t k = 0; k < sections; ++k) {
        const auto size = try_get<std::uint32_t>(file, table + 40ull * k + 16), at = try_get<std::uint32_t>(file, table + 40ull * k + 20);
        if (!size || !at) return std::nullopt;
        if (*size != 0) end = std::max(end, std::uint64_t{*at} + *size);
    }
    return end;
}

// Where the gzip stream is behind the mark at `payload`.
std::optional<std::uint64_t> gzip_after(ByteView file, std::uint64_t payload) {
    for (std::uint64_t at = payload + kMark.size(); at < payload + kMarkRoom; ++at)
        if (starts_with(file, at, "\x1f\x8b\x08")) return at;
    return std::nullopt;
}

// The computer's name as the BIOS says it: one of Dell's families and the word after it ("Dimension 3000").
std::string model_in(ByteView bios) {
    const std::string_view text = as_text(bios);
    for (const std::string_view family : {"Dimension ", "OptiPlex ", "Inspiron ", "Latitude ", "Precision ", "PowerEdge ", "XPS "}) {
        for (std::size_t at = text.find(family); at != std::string_view::npos; at = text.find(family, at + 1)) {
            std::size_t end = at + family.size();
            const auto in_name = [&](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
            const std::size_t first = end;
            while (end < text.size() && in_name(text[end])) ++end;
            if (std::any_of(text.begin() + static_cast<std::ptrdiff_t>(first), text.begin() + static_cast<std::ptrdiff_t>(end), [](char c) { return c >= '0' && c <= '9'; }))
                return std::string(text.substr(at, end - at));
        }
    }
    return {};
}

// Segment F000h from blocks 1 and 2, which are its halves; empty when the image has them otherwise.
Bytes main_segment(std::span<const Block> blocks) {
    Bytes out;
    for (const std::uint8_t id : {std::uint8_t{1}, std::uint8_t{2}}) {
        const auto b = std::ranges::find(blocks, id, &Block::id);
        if (b == blocks.end() || b->data.size() != 0x8000) return {};
        append(out, b->data);
    }
    return out;
}

// The routines every BIOS has at the address the IBM PC had them at, because programs call them there: the start, the non-maskable
// interrupt, interrupts 13h (hard disk), 19h, 14h, 16h, 9h, 13h (floppy), 0Eh, 17h, 10h, 12h, 11h, 15h, 1Ah and 8h. (F065h, interrupt 10h, comes last: where the video
// has its own BIOS it is a lone `iret`.)
constexpr std::uint16_t kFixedEntries[] = {0xE05B, 0xE2C3, 0xE3FE, 0xE6F2, 0xE739, 0xE82E, 0xE987, 0xEC59, 0xEF57, 0xEFD2, 0xF841, 0xF84D, 0xF859, 0xFE6E, 0xFEA5, 0xF065};
constexpr std::uint8_t kIret = 0xCF;

constexpr std::uint16_t kVectors = 0xFEF3, kVectorCount = 21;   // where the handlers of interrupts 8 to 1Fh are listed, as on the IBM PC; 1Dh to 1Fh are tables, no code
constexpr std::uint16_t kMainSegment = 0xF000, kOptionSegment = 0xC000;

// Where code of segment F000h starts: the fixed places, the handlers in the list of them, and every place some block calls or jumps to in
// that segment (`call far F000:x`, `jmp far F000:x`).
std::vector<std::uint16_t> entries_of_main(ByteView segment, std::span<const Block> blocks) {
    std::set<std::uint16_t> out;
    const auto add = [&](std::uint16_t at) {
        if (const std::uint8_t first = segment[at]; first != 0x00 && first != 0xFF && first != kIret) out.insert(at);
    };
    for (const std::uint16_t at : kFixedEntries) add(at);
    for (std::uint32_t k = 0; k < kVectorCount; ++k)
        if (const auto at = static_cast<std::uint16_t>(u16(segment, kVectors + 2 * k)); at >= 0x1000) add(at);
    for (const Block& b : blocks)
        for (std::size_t k = 0; k + 5 <= b.data.size(); ++k)
            if ((b.data[k] == 0x9A || b.data[k] == 0xEA) && u16(b.data, k + 3) == kMainSegment) add(static_cast<std::uint16_t>(u16(b.data, k + 1)));
    return {out.begin(), out.end()};
}

}  // namespace

std::optional<std::uint64_t> find(ByteView file) {
    const std::optional<std::uint64_t> end = end_of_sections(file);
    if (!end || !starts_with(file, *end, kMark) || !gzip_after(file, *end)) return std::nullopt;
    return end;
}

std::optional<std::uint64_t> find(const std::filesystem::path& file) {
    try {
        return find(fs::MappedFile(file).view());
    } catch (const IoError&) {   // (asking what a file is: one that cannot be read is none of these)
        return std::nullopt;
    }
}

std::optional<Bytes> unpack(ByteView in) {
    Bytes out;
    std::size_t at = 0;
    bool short_of = false;   // the block ended inside a code
    const auto next = [&]() -> std::uint32_t {
        if (at < in.size()) return in[at++];
        short_of = true;
        return 0;
    };
    while (at < in.size()) {
        // a code: its low digit says what it is or how much is copied, its high digit is a part of the count or the distance
        const std::uint32_t code = in[at++], low = code & 15, high = code >> 4;
        std::size_t count = 0, distance = 0;
        if (low == 0 && high != 14) {   // bytes as they are
            count = high == 15 ? 15 + next() : high + 1;
            if (short_of || count > in.size() - at) return std::nullopt;
            append(out, in.subspan(at, count));
            at += count;
            continue;
        }
        if (low == 0) {   // the last byte again
            count = next() + 1;
            distance = 1;
        } else if (low == 15) {   // a long or a far copy: 6 bits of count, 14 of distance
            const std::uint32_t a = next(), b = next();
            count = (high | (b & 3) << 4) + 2;
            distance = (a | (b >> 2) << 8) + 1;
        } else {
            count = low + 1;
            distance = (high << 8 | next()) + 1;
        }
        if (short_of || distance > out.size()) return std::nullopt;
        for (std::size_t k = 0; k < count; ++k) out.push_back(out[out.size() - distance]);   // (a copy may run into what it writes)
    }
    return out;
}

Bytes pack(ByteView in) {
    // The cheapest way from every place to the end, found from the end: what a code costs there and what is behind it.
    constexpr std::size_t kNear = 4096, kFar = 16384, kNearCount = 15, kFarCount = 65, kRun = 256, kLiteral = 14, kLongLiteral = 15 + 255;
    enum class Code : std::uint8_t { Literal, Repeat, Near, Far };
    struct Step {
        std::uint32_t cost = 0;
        std::uint16_t count = 0, distance = 0;
        Code code = Code::Literal;
    };
    const std::size_t size = in.size();
    std::vector<Step> best(size + 1);
    constexpr std::size_t kNone = ~std::size_t{0};
    // the place before each that begins with the same two bytes
    std::vector<std::size_t> before(size, kNone);
    std::vector<std::size_t> last(0x10000, kNone);
    for (std::size_t at = 0; at + 1 < size; ++at) {
        std::size_t& l = last[in[at] | in[at + 1] << 8];
        before[at] = l;
        l = at;
    }
    for (std::size_t at = size; at-- > 0;) {
        Step& s = best[at];
        s.cost = ~0u;
        const auto take = [&](Code code, std::size_t count, std::size_t distance, std::size_t bytes) {
            if (const auto cost = static_cast<std::uint32_t>(bytes + best[at + count].cost); cost < s.cost)
                s = {cost, static_cast<std::uint16_t>(count), static_cast<std::uint16_t>(distance), code};
        };
        const std::size_t left = size - at;
        for (std::size_t n = 1; n <= std::min(left, kLongLiteral); ++n) take(Code::Literal, n, 0, (n <= kLiteral ? 1 : 2) + n);
        if (at > 0)
            for (std::size_t n = 1; n <= std::min(left, kRun) && in[at + n - 1] == in[at - 1]; ++n) take(Code::Repeat, n, 1, 2);
        std::size_t near = 1, far = 1;   // the longest copies found so far
        for (std::size_t from = before[at]; from != kNone && at - from <= kFar && far < std::min(left, kFarCount); from = before[from]) {
            std::size_t n = 2;
            while (n < std::min(left, kFarCount) && in[from + n] == in[at + n]) ++n;
            if (at - from <= kNear)
                for (; near < std::min(n, kNearCount);) take(Code::Near, ++near, at - from, 2);
            for (; far < n;) take(Code::Far, ++far, at - from, 3);
        }
    }
    Bytes out;
    const auto put = [&](std::size_t b) { out.push_back(static_cast<std::uint8_t>(b)); };
    for (std::size_t at = 0; at < size; at += best[at].count) {
        const Step& s = best[at];
        const std::size_t count = s.count, distance = s.distance - std::size_t{1};
        switch (s.code) {
            case Code::Literal:
                put(count <= kLiteral ? (count - 1) << 4 : 0xF0);
                if (count > kLiteral) put(count - 15);
                append(out, in.subspan(at, count));
                break;
            case Code::Repeat:
                put(0xE0);
                put(count - 1);
                break;
            case Code::Near:
                put((distance >> 8) << 4 | (count - 1));
                put(distance);
                break;
            case Code::Far:
                put(((count - 2) & 15) << 4 | 15);
                put(distance);
                put((distance >> 8) << 2 | (count - 2) >> 4);
                break;
        }
    }
    return out;
}

std::vector<Block> read_blocks(ByteView rom) {
    std::vector<Block> out;
    std::size_t at = 0;
    while (at + kBlockHead <= rom.size()) {
        const std::uint32_t size = u16(rom, at);
        if (size == 0 || size == 0xFFFF) break;   // the erased part of the chip
        if (size > rom.size() - at - kBlockHead) throw FormatError(kReader, at, std::format("block {} runs past the end of the image", out.size()));
        const ByteView stored = rom.subspan(at + kBlockHead, size);
        Block b;
        b.id = rom[at + 2];
        b.offset = static_cast<std::uint32_t>(at);
        b.stored_size = size;
        if (std::optional<Bytes> data = unpack(stored)) {
            b.packed = true;
            b.data = std::move(*data);
        } else {
            b.data.assign(stored.begin(), stored.end());
        }
        out.push_back(std::move(b));
        at += kBlockHead + size;
    }
    if (out.empty()) throw FormatError(kReader, 0, "no chain of blocks at the start of the BIOS image");
    return out;
}

namespace {

struct Room {
    std::size_t begin = 0, end = 0;   // the erased bytes behind the chain of blocks
};

Room room_behind(ByteView rom, std::span<const Block> blocks) {
    Room r;
    r.begin = r.end = blocks.back().offset + kBlockHead + blocks.back().stored_size;
    while (r.end < rom.size() && rom[r.end] == 0xFF) ++r.end;
    return r;
}

}  // namespace

std::size_t free_room(ByteView rom) {
    const Room r = room_behind(rom, read_blocks(rom));
    return r.end - r.begin;
}

namespace {

// A block of erased bytes, which nothing asks for: it keeps the block behind it where that was. Five bytes at least.
bool is_filler(const Block& b) { return b.id == kFiller && b.packed && std::ranges::all_of(b.data, [](std::uint8_t v) { return v == 0xFF; }); }

void fill(Bytes& out, std::size_t size) {
    put16(out, static_cast<std::uint32_t>(size - kBlockHead));
    out.push_back(kFiller);
    std::size_t left = size - kBlockHead;
    if (left % 2 != 0) {   // "copy the next two bytes", then "copy the next byte" as often as needed
        append(out, Bytes{0x10, 0xFF, 0xFF});
        left -= 3;
    }
    for (; left != 0; left -= 2) append(out, Bytes{0x00, 0xFF});
}

// The bytes to leave free before a stored block that was at `was`, when the chain so far ends at `now`: up to its old place, or else
// up to the next place with the same distance from a 16-byte line.
std::size_t gap_before(std::size_t was, std::size_t now) {
    constexpr std::size_t kLine = 16, kLeast = kBlockHead + 2;
    std::size_t gap = was >= now ? was - now : (was + kLine - now % kLine) % kLine;
    while (gap != 0 && gap < kLeast) gap += kLine;
    return gap;
}

}  // namespace

Bytes write_image(ByteView rom, std::span<const Block> blocks) {
    const std::vector<Block> original = read_blocks(rom);
    const Room room = room_behind(rom, original);
    Bytes out;
    for (const Block& b : blocks) {
        if (is_filler(b)) continue;   // (made again where one is needed)
        if (!b.packed) {              // (read from the chip as it is: a processor takes its update from there)
            const auto was = std::ranges::find_if(original, [&](const Block& o) { return o.id == b.id && !o.packed; });
            const std::size_t gap = was == original.end() ? 0 : gap_before(was->offset, out.size());
            if (gap != 0) fill(out, gap);
        }
        const auto same = std::ranges::find_if(original, [&](const Block& o) { return o.id == b.id && o.packed == b.packed && o.data == b.data; });
        Bytes stored;
        if (same != original.end()) {
            const ByteView was = rom.subspan(same->offset + kBlockHead, same->stored_size);
            stored.assign(was.begin(), was.end());
        } else if (b.packed) {
            stored = pack(b.data);
        } else {
            if (unpack(b.data)) throw FormatError(kReader, out.size(), std::format("block {:02X}h is to be stored as it is, and would be read as packed data", b.id));
            stored = b.data;
        }
        if (stored.empty() || stored.size() >= 0xFFFF) throw FormatError(kReader, out.size(), std::format("block {:02X}h has {} bytes; a block holds 1 to 65534", b.id, stored.size()));
        put16(out, static_cast<std::uint32_t>(stored.size()));
        out.push_back(b.id);
        append(out, stored);
    }
    // (the chain ends at an erased byte, so one has to be left)
    if (out.size() + 2 > room.end) throw FormatError(kReader, out.size(), std::format("the blocks take {} bytes, and the chip has room for {}", out.size(), room.end - 2));
    out.resize(room.end, 0xFF);
    append(out, rom.subspan(room.end));
    return out;
}

std::optional<Bios> open(ByteView file) {
    const std::optional<std::uint64_t> payload = find(file);
    if (!payload) return std::nullopt;
    const std::uint64_t gzip = *gzip_after(file, *payload);
    deflate::Inflated image = deflate::inflate_all(file.subspan(gzip), deflate::Wrap::gzip);
    if (image.status != deflate::Status::end) throw FormatError(kReader, gzip, "the packed BIOS image is damaged or cut short");
    if (image.data.size() < kBankSize || image.data.size() > kLargestRom)
        throw FormatError(kReader, gzip, std::format("a BIOS image of {} bytes", image.data.size()));

    Bios out;
    out.payload = *payload;
    const std::size_t rom_size = image.data.size() / kBankSize * kBankSize;
    const ByteView trailer = ByteView(image.data).subspan(rom_size);
    if (as_text(trailer).find("$RBU") != std::string_view::npos) {
        // the version stands right behind the copyright line
        constexpr std::string_view kOwner = "Dell Computer Corporation";
        if (const std::size_t at = as_text(trailer).find(kOwner); at != std::string_view::npos)
            for (std::size_t k = at + kOwner.size(); k < trailer.size() && trailer[k] > ' ' && trailer[k] < 0x7F; ++k) out.version += static_cast<char>(trailer[k]);
    }
    image.data.resize(rom_size);
    out.rom = std::move(image.data);
    out.blocks = read_blocks(out.rom);
    out.model = model_in(main_segment(out.blocks));
    return out;
}

std::optional<png::Image> picture(ByteView b) {
    // two zero bytes, the kind, width, height, the number of colours; the colours (blue, green, red, 0); rows of whole 4 bytes; two bytes
    constexpr std::size_t kHead = 9;
    if (b.size() < kHead || b[0] != 0 || b[1] != 0 || (b[2] != 3 && b[2] != 4)) return std::nullopt;
    const bool nibbles = b[2] == 3;
    const std::uint32_t width = u16(b, 3), height = u16(b, 5), colours = u16(b, 7);
    if (width == 0 || height == 0 || width > 2048 || height > 2048 || colours == 0 || colours > (nibbles ? 16u : 256u)) return std::nullopt;
    const std::size_t stride = ((nibbles ? (width + 1) / 2 : width) + 3) & ~std::size_t{3}, pixels = kHead + 4 * colours;
    if (const std::size_t need = pixels + stride * height; b.size() < need || b.size() > need + 4) return std::nullopt;
    png::Image out = png::blank(width, height);
    for (std::uint32_t y = 0; y < height; ++y)
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint8_t byte = b[pixels + y * stride + (nibbles ? x / 2 : x)];
            const std::uint32_t colour = !nibbles ? byte : x % 2 == 0 ? byte >> 4 : byte & 15;
            if (colour >= colours) return std::nullopt;
            const std::uint8_t* from = &b[kHead + 4 * colour];
            std::uint8_t* to = out.pixel(x, y);
            to[0] = from[2];
            to[1] = from[1];
            to[2] = from[0];
            to[3] = 255;
        }
    return out;
}

Bytes picture_block(const png::Image& image, ByteView like) {
    const std::optional<png::Image> old = picture(like);
    if (!old) throw FormatError(kReader, 0, "the block to replace is no picture");
    if (image.width != old->width || image.height != old->height)
        throw FormatError(kReader, 0, std::format("the picture is {} x {}; the BIOS shows {} x {} here", image.width, image.height, old->width, old->height));
    const bool nibbles = like[2] == 3;
    const std::size_t colours = u16(like, 7), pixels = 9 + 4 * colours, stride = ((nibbles ? (image.width + 1) / 2 : image.width) + 3) & ~std::size_t{3};
    Bytes out(like.begin(), like.begin() + static_cast<std::ptrdiff_t>(pixels));
    out.resize(pixels + stride * image.height);
    std::vector<std::array<std::uint8_t, 3>> palette;
    for (std::uint32_t y = 0; y < image.height; ++y)
        for (std::uint32_t x = 0; x < image.width; ++x) {
            const std::uint8_t* from = &image.rgba[4 * (std::size_t{y} * image.width + x)];
            const std::array<std::uint8_t, 3> colour{from[2], from[1], from[0]};
            const auto found = static_cast<std::size_t>(std::ranges::find(palette, colour) - palette.begin());
            if (found == palette.size()) {
                if (found == colours) throw FormatError(kReader, 0, std::format("the picture has more than the {} colours there is room for", colours));
                palette.push_back(colour);
                std::ranges::copy(colour, out.begin() + static_cast<std::ptrdiff_t>(9 + 4 * found));
            }
            std::uint8_t& to = out[pixels + y * stride + (nibbles ? x / 2 : x)];
            to = static_cast<std::uint8_t>(nibbles ? to | found << (x % 2 == 0 ? 4 : 0) : found);
        }
    append(out, like.subspan(out.size()));   // (the bytes behind the picture)
    return out;
}

bool is_option_rom(ByteView b) {
    if (b.size() < 512 || b[0] != 0x55 || b[1] != 0xAA) return false;
    const std::size_t size = std::size_t{b[2]} * 512;
    if (size == 0 || size > b.size()) return false;
    return (std::accumulate(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(size), 0u) & 0xFF) == 0;
}

Bytes as_dos_program(ByteView code, std::span<const std::uint16_t> entries, std::uint16_t segment) {
    if (code.empty() || code.size() > 0x10000) throw InternalError(std::format("dell_bios: {} bytes are not one segment", code.size()));
    // the calls come first and the code behind them, so that the segments of both are in reach of the address the code runs at
    constexpr std::uint32_t kCall = 5, kStack = 0x80;
    Bytes calls, relocations;
    const std::uint32_t own = (static_cast<std::uint32_t>(entries.size()) * kCall + 5 + kStack + 15) / 16;   // paragraphs in front of the code
    if (own > segment) throw InternalError(std::format("dell_bios: no room below segment {:04X}h", segment));
    for (const std::uint16_t e : entries) {
        put16(relocations, static_cast<std::uint32_t>(calls.size() + 3));
        put16(relocations, 0);
        calls.push_back(0x9A);   // call far own:e
        put16(calls, e);
        put16(calls, own);
    }
    append(calls, as_bytes("\xB8\x01\x4C\xCD\x21"));   // mov ax,4C01h / int 21h
    calls.resize(own * 16);
    constexpr std::uint32_t kTable = 0x24;   // behind the header's fixed part, the mark and the segment
    const std::uint32_t head = (kTable + static_cast<std::uint32_t>(relocations.size()) + 15) / 16;
    const std::uint32_t total = (head + own) * 16 + static_cast<std::uint32_t>(code.size());
    Bytes out = to_bytes("MZ");
    for (const std::uint32_t field : {total % 512, (total + 511) / 512, static_cast<std::uint32_t>(entries.size()), head, 0u /* memory behind it */, 0xFFFFu,
                                      0u /* ss */, own * 16 /* sp */, 0u /* checksum */, 0u /* ip */, 0u /* cs */, kTable, 0u /* overlay */})
        put16(out, field);
    append(out, as_bytes(dos::kFixedMark));
    put16(out, segment - own);
    out.resize(kTable);
    append(out, relocations);
    out.resize(head * 16);
    append(out, calls);
    append(out, code);
    return out;
}

// ---- as files ------------------------------------------------------------------------------------------------------------------

void DellBiosVolume::add(std::string path, Bytes data, std::uint64_t start) {
    media::Entry e;
    e.path = e.short_name = std::move(path);
    e.size = data.size();
    e.start = start;
    entries_.push_back(std::move(e));
    data_.push_back(std::move(data));
}

std::optional<DellBiosVolume> DellBiosVolume::try_open(const std::filesystem::path& file) {
    if (!find(file)) return std::nullopt;
    const Bytes whole = fs::read_file(file);
    const std::optional<Bios> bios = open(whole);
    if (!bios) return std::nullopt;

    DellBiosVolume v;
    v.label_ = bios->model.empty() ? std::string("Dell BIOS") : "Dell " + bios->model;
    if (!bios->version.empty()) v.label_ += " " + bios->version;
    const auto number = [](std::string name, std::size_t n) { return media::BootField{std::move(name), std::to_string(n), static_cast<std::int64_t>(n)}; };
    v.boot_ = {{"model", bios->model, {}}, {"version", bios->version, {}}, number("chip size", bios->rom.size()), number("blocks", bios->blocks.size())};

    v.add("updater.exe", Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(bios->payload)), 0);
    v.add("bios.rom", bios->rom, bios->payload);
    if (const Bytes main = main_segment(bios->blocks); !main.empty())
        if (const std::vector<std::uint16_t> entries = entries_of_main(main, bios->blocks); !entries.empty()) v.add("main-bios.exe", as_dos_program(main, entries, kMainSegment), bios->payload);
    const auto folder = [&](const char* name) {
        media::Entry e;
        e.path = e.short_name = name;
        e.is_dir = true;
        v.entries_.push_back(std::move(e));
        v.data_.emplace_back();
    };
    // (two blocks may have one id: the second's files are named for its place too)
    std::array<int, 256> seen{};
    std::vector<std::pair<std::string, const Block*>> pictures;
    for (std::size_t k = 0; k < bios->blocks.size(); ++k) {
        const Block& b = bios->blocks[k];
        const std::string name = seen[b.id]++ == 0 ? std::format("{:02x}", b.id) : std::format("{:02x}-{:02}", b.id, k);
        if (is_option_rom(b.data) && b.data.size() <= 0x10000) {
            constexpr std::uint16_t kStart[] = {3};   // where the BIOS calls every option ROM
            v.add("option-rom-" + name + ".exe", as_dos_program(b.data, kStart, kOptionSegment), b.offset);
        } else if (picture(b.data)) {
            pictures.emplace_back("pictures/" + name + ".png", &b);
        }
    }
    if (!pictures.empty()) folder("pictures");
    for (auto& [name, b] : pictures) v.add(std::move(name), png::encode(*picture(b->data)), b->offset);
    folder("blocks");
    for (std::size_t k = 0; k < bios->blocks.size(); ++k) v.add(std::format("blocks/{:02}-{:02x}.bin", k, bios->blocks[k].id), bios->blocks[k].data, bios->blocks[k].offset);
    return v;
}

Bytes DellBiosVolume::read(const media::Entry& entry) {
    for (std::size_t k = 0; k < entries_.size(); ++k)
        if (entries_[k].path == entry.path) return data_[k];
    throw NotFoundError(std::filesystem::path(entry.path), 0, "no such file in the BIOS update");
}

}  // namespace cb::formats::dell_bios
