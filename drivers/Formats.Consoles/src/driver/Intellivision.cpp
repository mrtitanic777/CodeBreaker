// The Intellivision: an Intellicart / jzIntv `.rom` file (formats/intv.hpp): $A8, the segment count N and its complement,
// then N segments of whole 256-word pages (two bytes a word, high byte first, framed by page bytes and a CRC). The
// CP1610 addresses WORDS: a segment sits at its word address (a cartridge at $5000), and the entry is the third pointer
// of the header at $5000. Each segment is a section in word addresses whose file bytes are the words, two to a word, so a
// ReadImage at a word address returns the file's bytes from that word's index (not the word itself). A raw `.int` file has
// no signature, so it is not recognised.
#include "ConsoleImage.hpp"

#include "formats/intv.hpp"

#include <format>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // $A8, N, ~N with at least one segment: the Intellicart format's own start.
    return size >= 519 && bytes[0] == 0xA8 && bytes[1] != 0 && bytes[2] == static_cast<std::uint8_t>(~bytes[1]) ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    const auto rom = cb::formats::intv::parse(cb::ByteView(bytes, size), false);
    const auto entry = rom.entry();
    if (!entry) {
        throw ConsoleFormatError{};   // no program the header points at
    }
    ConsoleImage image;
    image.format = "INTV";
    image.machine = "CP1610";
    image.name = rom.title();
    std::uint64_t at = 3;   // after $A8, N, ~N
    for (const auto& segment : rom.segments) {
        at += 2;            // the first and last page bytes
        const std::uint64_t bytesOfWords = segment.words.size() * 2;
        image.sections.push_back({std::format("ROM ${:04X}", segment.start), segment.start, segment.words.size(), at, bytesOfWords});
        at += bytesOfWords + 2;   // the words and the CRC
    }
    image.entryPoint = *entry;
    image.functions.push_back({*entry, "start", true});
    return image;
}

const ConsoleFormat Format{"INTV", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
