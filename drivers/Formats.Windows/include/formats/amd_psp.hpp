// formats/amd_psp.hpp -- what the flash chip of an AMD computer holds for the security processor (the PSP, an ARM core that starts first).
//
// It is in directories: "$PSP" and "$PL2" of the security processor's own programs, "$BHD" and "$BL2" of what it prepares for the main
// processor. A directory is 16 bytes (the mark, a Fletcher-32 checksum of all behind it, the number of entries, attributes) and its
// entries: 16 bytes each (type, flags, size, where), 24 in the BIOS directories (and where in memory it goes). Most entries begin with a
// 256-byte header that says how large they are, whether they are encrypted, signed and packed (zlib).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::formats::amd_psp {

struct Entry {
    std::uint8_t type = 0, subprogram = 0;
    std::uint16_t flags = 0;
    std::uint32_t size = 0;
    std::uint64_t location = 0;    // as stored
    std::uint64_t offset = 0;      // in the image; of no meaning when `present` is false
    std::uint64_t memory = 0;      // BIOS directories: where it is loaded
    bool present = false;          // its bytes are in the image
    bool is_value = false;         // `location` is the entry's value, not a place
    bool encrypted = false, packed = false;
    std::string version;           // "0.2D.0.77"; empty when there is no header
    std::string problem;
    Bytes data;                    // unpacked, without its header when it was packed; otherwise as stored
};

struct Directory {
    std::uint64_t offset = 0;
    std::string mark;              // "$PSP", "$PL2", "$BHD", "$BL2"
    std::vector<Entry> entries;
};

// What a processor-microcode entry (type 0x66) says about itself. The body of the patch -- the microcode words -- is encrypted and its
// format is only partly mapped in public research, so it stays opaque; only this header is readable. A patch carries a BCD date (read as
// MMDDYYYY), the patch's own id, and a 16-bit "equivalence id"
// that stands for the processor's signature (CPUID), from which the family, model and stepping follow.
struct Microcode {
    std::string date;                  // "2026-06-20"
    std::uint32_t patch_id = 0;        // e.g. 0x0B40410E
    std::uint16_t equivalent = 0;      // e.g. 0xB441
    std::uint32_t cpuid = 0;           // the processor signature it is built from, e.g. 0x00B40F41
    std::uint8_t family = 0, model = 0, stepping = 0;
    std::string codename;              // "Granite Ridge"; empty when the family/model is not known here
    std::string processor;             // "Granite Ridge (Ryzen 9000 desktop)", or "Family 1Ah, model 44h" when the codename is unknown
    bool is_signed = false;            // carried inside a $PS1 signing wrapper
};

// Read a processor-microcode patch's header (`data` is the entry's bytes as stored). Nothing when it does not read as one.
std::optional<Microcode> microcode(ByteView data);

// Every directory in the image whose checksum is right, in the order they are stored.
std::vector<Directory> directories(ByteView image);

// An entry's type in words; empty when it is not known here.
std::string type_name(const Directory& directory, std::uint8_t type);

}  // namespace cb::formats::amd_psp
