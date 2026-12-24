// The 3DO: an Opera filesystem disc image holding the AIF executable `LaunchMe`, or a bare AIF (formats/threedo.hpp).
// The ARM60 runs big-endian, and the AIF is position-independent until it relocates itself, so it is read as loaded
// at address 0: an address is an offset in the image, one section holds all of it as the file has it (big-endian
// words), and the entry is where the BL in the header's word 3 goes. A disc is claimed by the Opera volume header
// (01 5A 5A 5A 5A 5A 01); a bare AIF has no signature but its header words, so it is claimed (60) only when the
// reader accepts it.
#include "ConsoleImage.hpp"

#include "formats/threedo.hpp"

#include <algorithm>
#include <exception>

namespace FormatsConsoles {
namespace {

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    namespace threedo = cb::formats::threedo;
    if (threedo::is_volume_header(cb::ByteView(bytes, std::min<std::size_t>(size, threedo::kSector)))) {
        return 100;
    }
    // A bare AIF: word 4 is the exit SWI (its top byte is $EF); the reader decides the rest.
    if (size >= threedo::kAifHeader + 4 && bytes[16] == 0xEF) {
        try {
            threedo::parse(cb::ByteView(bytes, size));
            return 60;
        } catch (const std::exception&) {
            return 0;
        }
    }
    return 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace threedo = cb::formats::threedo;
    const auto program = threedo::parse(cb::ByteView(bytes, size));
    ConsoleImage image;
    image.format = "3DO";
    image.machine = "ARM60";
    image.name = program.kind == threedo::Kind::Disc ? program.label : program.name;
    image.addressBits = 32;
    image.sections.push_back({"AIF image", 0, program.image_size, program.image_offset, program.image_size});
    image.entryPoint = program.aif.entry;
    image.functions.push_back({program.aif.entry, "start", true});
    return image;
}

const ConsoleFormat Format{"3DO", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
