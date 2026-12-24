// The Atari Lynx: a cartridge image (.lnx) or a BS93 homebrew object (formats/lynx.hpp). A cartridge's program is
// not mapped from the file: the boot ROM decrypts its first stage into RAM at $0200 and that stage reads the rest
// of the cartridge through Suzy. So a cartridge has one section, the decrypted first stage at $0200 (the reader
// decrypts it, so it has no file bytes pointed at); the rest is what the first stage loads, found only by running
// it (not done here). A BS93 object is one segment, loaded at its own address, which is also its entry.
#include "ConsoleImage.hpp"

#include "formats/lynx.hpp"

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    // "LYNX" at the start of a cartridge; "BS93" at 6 of an object whose length the file holds.
    const cb::ByteView view(bytes, size);
    return cb::formats::lynx::is_cartridge(view) || cb::formats::lynx::is_bs93(view) ? 100 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace lynx = cb::formats::lynx;
    const auto program = lynx::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "LYNX";
    image.machine = "65C02";
    image.name = program.name;
    image.addressBits = 16;
    if (program.kind == lynx::Kind::Cartridge) {
        if (!program.stage1.empty()) {
            image.sections.push_back({"STAGE1 (decrypted)", lynx::kStage1Address, program.stage1.size(), 0, 0});
        }
        image.entryPoint = lynx::kStage1Address;
        image.functions.push_back({lynx::kStage1Address, "stage1", true});
        return image;
    }
    for (const lynx::Segment& segment : program.segments) {
        image.sections.push_back({"BODY", segment.address, segment.size, segment.offset, segment.size});
    }
    image.entryPoint = program.load_address;
    image.functions.push_back({program.load_address, "start", true});
    return image;
}

const ConsoleFormat Format{"LYNX", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
