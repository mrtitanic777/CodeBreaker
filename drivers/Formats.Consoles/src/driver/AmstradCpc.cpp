// The Amstrad CPC: a program from a snapshot ("MV - SNA"), a disk image ("MV - CPC" / "EXTENDED CPC DSK") or an AMSDOS
// binary (formats/cpc.hpp). A binary sits at the load address its 128-byte header gives (the data from file byte 128),
// started at its execution address; a snapshot's RAM program block is $0040 up to the firmware's workspace ($A700) (file
// byte $100 + address), started at the saved PC; a disk's best binary is put together from sectors, so no contiguous
// file bytes hold it (its section has none). A binary has only a checksum for a mark, so it is a weak one (60).
#include "ConsoleImage.hpp"

#include "formats/cpc.hpp"

#include <cstring>

namespace FormatsConsoles {
namespace {

bool Starts(const std::uint8_t* bytes, std::size_t size, const char* text) {
    return size >= std::strlen(text) && std::memcmp(bytes, text, std::strlen(text)) == 0;
}

std::uint32_t Probe(const std::uint8_t* bytes, std::size_t size) {
    if (Starts(bytes, size, "MV - SNA") || Starts(bytes, size, "MV - CPC") || Starts(bytes, size, "EXTENDED CPC DSK")) {
        return 100;
    }
    const auto header = cb::formats::cpc::amsdos_header(cb::ByteView(bytes, size));
    return header && (header->type == 2 || header->type == 3) && header->length != 0 ? 60 : 0;
}

ConsoleImage Load(const std::uint8_t* bytes, std::size_t size) {
    namespace cpc = cb::formats::cpc;
    const char* extension = Starts(bytes, size, "MV - SNA") ? ".sna" : Starts(bytes, size, "MV - CPC") || Starts(bytes, size, "EXTENDED") ? ".dsk" : ".bin";
    const auto program = cpc::parse(cb::ByteView(bytes, size), extension);
    ConsoleImage image;
    image.format = "CPC";
    image.machine = "Z80";
    image.name = program.name;
    const std::uint64_t length = program.image.size();
    switch (program.kind) {
        case cpc::Kind::Binary:
            image.sections.push_back({"Code", program.origin, length, 128, length});
            break;
        case cpc::Kind::Snapshot:
            image.sections.push_back({"RAM", program.origin, length, 0x100 + program.origin, length});
            break;
        case cpc::Kind::Disk:
            image.sections.push_back({"Code", program.origin, length, 0, 0});
            break;
    }
    if (!program.entries.empty()) {
        image.entryPoint = program.entries.front().address;
    } else if (program.registers) {
        image.entryPoint = program.registers->pc;   // a snapshot stopped outside the program block
    } else {
        image.entryPoint = program.origin;
    }
    image.functions.push_back({image.entryPoint, "start", true});
    for (std::size_t i = 1; i < program.entries.size(); ++i) {
        image.functions.push_back({program.entries[i].address, program.entries[i].name, false});
    }
    return image;
}

const ConsoleFormat Format{"CPC", Probe, Load};
const Registration Registered{Format};

}  // namespace
}  // namespace FormatsConsoles
