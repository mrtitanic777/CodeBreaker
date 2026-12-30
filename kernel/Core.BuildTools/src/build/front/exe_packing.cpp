#include "build/front/exe_packing.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::size_t kParagraph = 16, kSector = 512;

// A packed program is, in memory: its bytes in commands, a head of 16 bytes (the program that unpacks begins behind it), and the places of its segment
// addresses. A command stands behind what it is for, as all is read from the end on: [bytes] [their number, a word] [what to do, a byte].
constexpr std::uint8_t kFill = 0xB0, kCopy = 0xB2, kIsLast = 1;
constexpr std::uint8_t kFiller = 0xFF;      // behind the last command, up to a paragraph
constexpr std::size_t kLongest = 0xFFE0;    // of a command: less than a segment, with the paragraph its end is in
constexpr std::size_t kLeastRun = 8;        // equal bytes that are worth a command (LINK's number)

// The program that unpacks: exe_unpacking.asm, assembled. It moves itself behind the unpacked bytes, carries out the commands from the last one on, adds the
// place of the program to each segment address, and begins the program with the registers DOS gave it.
constexpr auto kUnpacker = std::to_array<std::uint8_t>({
    0x2E, 0xA3, 0x04, 0x00, 0x8C, 0xC5, 0x83, 0xC5, 0x10, 0x06, 0x8C, 0xCB, 0x2E, 0x8B, 0x0E, 0x06, 0x00, 0x8B, 0xD1, 0xD1, 0xEA, 0xD1, 0xEA, 0xD1,
    0xEA, 0xD1, 0xEA, 0x03, 0xD3, 0x2E, 0xA1, 0x0C, 0x00, 0x03, 0xC5, 0x3B, 0xC2, 0x73, 0x02, 0x8B, 0xC2, 0x0E, 0x1F, 0x8E, 0xC0, 0x33, 0xF6, 0x33,
    0xFF, 0xFC, 0xF3, 0xA4, 0x50, 0xB8, 0x4A, 0x00, 0x50, 0xCB, 0x2E, 0xA1, 0x0C, 0x00, 0x03, 0xC5, 0x33, 0xFF, 0xE8, 0x98, 0x00, 0x8E, 0xC0, 0x8B,
    0xC3, 0x33, 0xF6, 0x87, 0xF7, 0xE8, 0x8D, 0x00, 0x8E, 0xD8, 0x87, 0xF7, 0xFD, 0xAC, 0x3C, 0xFF, 0x74, 0xFB, 0x46, 0x8C, 0xD8, 0x87, 0xF7, 0xE8,
    0x80, 0x00, 0x87, 0xF7, 0x8E, 0xD8, 0x8C, 0xC0, 0xE8, 0x77, 0x00, 0x8E, 0xC0, 0xAC, 0x8A, 0xD0, 0x4E, 0xAD, 0x46, 0x8B, 0xC8, 0x8A, 0xC2, 0x24,
    0xFE, 0x3C, 0xB0, 0x75, 0x05, 0xAC, 0xF3, 0xAA, 0xEB, 0x06, 0x3C, 0xB2, 0x75, 0x7F, 0xF3, 0xA4, 0xF6, 0xC2, 0x01, 0x74, 0xCE, 0xFC, 0x0E, 0x1F,
    0xBE, 0x59, 0x01, 0x8B, 0xD5, 0xBB, 0x10, 0x00, 0xAD, 0x8B, 0xC8, 0xE3, 0x17, 0xAD, 0x8B, 0xF8, 0x83, 0xE7, 0x0F, 0xD1, 0xE8, 0xD1, 0xE8, 0xD1,
    0xE8, 0xD1, 0xE8, 0x03, 0xC2, 0x8E, 0xC0, 0x26, 0x01, 0x2D, 0xE2, 0xE9, 0x80, 0xC6, 0x10, 0x4B, 0x75, 0xDE, 0x07, 0x2E, 0xA1, 0x0A, 0x00, 0x03,
    0xC5, 0x2E, 0x8B, 0x3E, 0x08, 0x00, 0x2E, 0x01, 0x2E, 0x02, 0x00, 0x2E, 0x8B, 0x0E, 0x04, 0x00, 0x06, 0x1F, 0x8E, 0xD0, 0x8B, 0xE7, 0x8B, 0xC1,
    0x2E, 0xFF, 0x2E, 0x00, 0x00, 0x48, 0xBF, 0x0F, 0x00, 0xC3, 0x51, 0x57, 0xB1, 0x04, 0xD3, 0xEF, 0x03, 0xC7, 0x5F, 0x83, 0xE7, 0x0F, 0xB9, 0xFF,
    0x0F, 0x3B, 0xC1, 0x73, 0x02, 0x8B, 0xC8, 0x2B, 0xC1, 0xD1, 0xE1, 0xD1, 0xE1, 0xD1, 0xE1, 0xD1, 0xE1, 0x0B, 0xF9, 0x59, 0xC3, 0x0E, 0x1F, 0xBA,
    0x29, 0x01, 0xB9, 0x30, 0x00, 0xBB, 0x02, 0x00, 0xB4, 0x40, 0xCD, 0x21, 0xB8, 0xFF, 0x4C, 0xCD, 0x21, 0x54, 0x68, 0x69, 0x73, 0x20, 0x70, 0x72,
    0x6F, 0x67, 0x72, 0x61, 0x6D, 0x20, 0x69, 0x73, 0x20, 0x64, 0x61, 0x6D, 0x61, 0x67, 0x65, 0x64, 0x20, 0x61, 0x6E, 0x64, 0x20, 0x63, 0x61, 0x6E,
    0x6E, 0x6F, 0x74, 0x20, 0x62, 0x65, 0x20, 0x75, 0x6E, 0x70, 0x61, 0x63, 0x6B, 0x65, 0x64, 0x0D, 0x0A,
});
constexpr std::size_t kHead = 16, kStackSize = 0x80;

std::uint32_t word(std::span<const std::uint8_t> b, std::size_t at) { return b[at] | static_cast<std::uint32_t>(b[at + 1]) << 8; }
void put_word(Bytes& out, std::size_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}
void set_word(Bytes& out, std::size_t at, std::size_t v) {
    out[at] = static_cast<std::uint8_t>(v);
    out[at + 1] = static_cast<std::uint8_t>(v >> 8);
}
void fill_paragraph(Bytes& out, std::uint8_t value) { out.resize((out.size() + kParagraph - 1) / kParagraph * kParagraph, value); }

// The words of a program's header that matter here.
struct Header {
    enum Field : std::size_t { LastSector = 2, Sectors = 4, Relocations = 6, Paragraphs = 8, Least = 10, Most = 12, StackSegment = 14, StackEnd = 16, Start = 20, StartSegment = 22, Table = 24 };
};

struct Command {
    std::size_t begin = 0, end = 0;
    bool is_fill = false;
};

// What the image is made of, from its end on: long runs of one byte, and what is between them.
std::vector<Command> commands_for(const Bytes& image) {
    std::vector<Command> all;
    const auto add = [&](std::size_t begin, std::size_t end, bool is_fill) {
        for (; end > begin; end -= std::min(kLongest, end - begin)) all.push_back({end - std::min(kLongest, end - begin), end, is_fill});
    };
    std::size_t copied_to = image.size();
    for (std::size_t end = image.size(); end > 0;) {
        std::size_t begin = end - 1;
        while (begin > 0 && image[begin - 1] == image[end - 1]) --begin;
        if (end - begin >= kLeastRun) {
            add(end, copied_to, false);
            add(begin, end, true);
            copied_to = begin;
        }
        end = begin;
    }
    // What stands before the last command stays where it is. It ends where the most is won: so nothing is written over before it was read.
    std::size_t kept = 0;
    std::ptrdiff_t won = 0, most = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        won += all[i].is_fill ? static_cast<std::ptrdiff_t>(all[i].end - all[i].begin) - 4 : -3;
        if (won > most) {
            most = won;
            kept = i + 1;
        }
    }
    all.resize(kept);
    return all;
}

Bytes packed(const Bytes& image, const std::vector<Command>& commands) {
    Bytes out(image.begin(), image.begin() + static_cast<std::ptrdiff_t>(commands.back().begin));
    for (std::size_t i = commands.size(); i-- > 0;) {
        const Command& c = commands[i];
        if (c.is_fill) out.push_back(image[c.begin]);
        else out.insert(out.end(), image.begin() + static_cast<std::ptrdiff_t>(c.begin), image.begin() + static_cast<std::ptrdiff_t>(c.end));
        put_word(out, c.end - c.begin);
        out.push_back(static_cast<std::uint8_t>((c.is_fill ? kFill : kCopy) | (i + 1 == commands.size() ? kIsLast : 0)));
    }
    fill_paragraph(out, kFiller);
    return out;
}

// A list for each 64 KB of the program: how many, then their offsets.
std::optional<Bytes> relocation_lists(std::span<const std::uint8_t> program, std::size_t image_size) {
    constexpr std::size_t kLists = 16, kReach = kLists << 16;
    std::array<std::vector<std::size_t>, kLists> lists;
    const std::size_t table = word(program, Header::Table), count = word(program, Header::Relocations);
    if (table + 4 * count > program.size()) return std::nullopt;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t at = word(program, table + 4 * i) + kParagraph * word(program, table + 4 * i + 2);
        if (at + 2 > std::min(image_size, kReach)) return std::nullopt;
        lists[at >> 16].push_back(at & 0xFFFF);
    }
    Bytes out;
    for (const auto& list : lists) {
        put_word(out, list.size());
        for (const std::size_t at : list) put_word(out, at);
    }
    return out;
}

}  // namespace

Packing pack_program(std::vector<std::uint8_t>& program) {
    constexpr std::size_t kShortest = 0x1C, kNewHeader = 0x3C, kFullTable = 0x40;
    if (program.size() < kShortest || program[0] != 'M' || program[1] != 'Z') return Packing::NotForDos;
    if (word(program, Header::Table) >= kFullTable && program.size() > kNewHeader + 4 && word(program, kNewHeader) + 2 <= program.size() && program[word(program, kNewHeader) + 1] == 'E') return Packing::NotForDos;
    const std::size_t begin = kParagraph * word(program, Header::Paragraphs);
    const std::size_t end = kSector * word(program, Header::Sectors) - (word(program, Header::LastSector) == 0 ? 0 : kSector - word(program, Header::LastSector));
    if (end > program.size() || begin >= end) return Packing::NotForDos;

    Bytes image(program.begin() + static_cast<std::ptrdiff_t>(begin), program.begin() + static_cast<std::ptrdiff_t>(end));
    const auto lists = relocation_lists(program, image.size());
    if (!lists) return Packing::NotForDos;
    fill_paragraph(image, image.back());    // (one more run would only take room)
    const std::vector<Command> commands = commands_for(image);
    if (commands.empty()) return Packing::NothingWon;
    Bytes out = packed(image, commands);
    constexpr std::size_t kLeastWon = 51;   // (LINK's number. The file itself may become larger: what unpacks it is not counted)
    if (end - begin < out.size() + kLeastWon) return Packing::NothingWon;

    // The head and what stands behind it.
    const std::size_t code = out.size() / kParagraph, unpacked = image.size() / kParagraph;
    Bytes block;
    for (const std::size_t w : {std::size_t{word(program, Header::Start)}, std::size_t{word(program, Header::StartSegment)}, std::size_t{0}, std::size_t{0},
                                std::size_t{word(program, Header::StackEnd)}, std::size_t{word(program, Header::StackSegment)}, unpacked, std::size_t{0x4252}})
        put_word(block, w);
    block.insert(block.end(), kUnpacker.begin(), kUnpacker.end());
    block.insert(block.end(), lists->begin(), lists->end());
    fill_paragraph(block, 0);
    constexpr std::size_t kSizeField = 6;
    if (block.size() > 0xFFFF) return Packing::NothingWon;
    set_word(block, kSizeField, block.size());
    out.insert(out.end(), block.begin(), block.end());

    // The memory it had, or what unpacking needs: itself, moved behind both, and a stack.
    const std::size_t stack = std::max(unpacked, code + block.size() / kParagraph) + block.size() / kParagraph;
    const std::size_t memory = std::max(unpacked + word(program, Header::Least), stack + kStackSize / kParagraph);
    const std::size_t least = memory - out.size() / kParagraph;
    if (least > 0xFFFF) return Packing::NothingWon;
    Bytes made(program.begin(), program.begin() + kShortest);
    const std::size_t size = kSector + out.size();
    for (const auto& [field, value] : {std::pair{Header::LastSector, size % kSector}, {Header::Sectors, (size + kSector - 1) / kSector}, {Header::Relocations, std::size_t{0}}, {Header::Paragraphs, kSector / kParagraph},
                                       {Header::Least, least}, {Header::Most, std::max<std::size_t>(least, word(program, Header::Most))}, {Header::StackSegment, stack}, {Header::StackEnd, kStackSize},
                                       {Header::Start, kHead}, {Header::StartSegment, code}, {Header::Table, kShortest + 2}})
        set_word(made, field, value);
    put_word(made, 1);                      // (as LINK's header has it)
    made.resize(kSector);
    made.insert(made.end(), out.begin(), out.end());
    made.insert(made.end(), program.begin() + static_cast<std::ptrdiff_t>(end), program.end());         // (information for debuggers: it counts from its own beginning)
    program = std::move(made);
    return Packing::Done;
}

}  // namespace cb::build::front
