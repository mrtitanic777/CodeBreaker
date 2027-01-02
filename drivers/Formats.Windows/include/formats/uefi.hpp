// formats/uefi.hpp -- UEFI firmware: the image of a PC's flash chip (or an update of it), and everything in it.
//
// Such an image holds firmware volumes ("_FVH"), each a small file system: files named by a GUID (drivers, the core programs, pictures,
// tables), made of sections (a program, its name, what it waits for), which may be packed and may hold volumes again. Around the volumes are
// the vendor's own parts: Intel's flash descriptor with its regions, AMD's directories for the security processor (formats/amd_psp.hpp),
// room that is not used. The settings are variables in a store of their own.
//
//     if (uefi::find(file)) {
//         const uefi::Image image = uefi::read(file);
//         image.nodes                  the chip from its start to its end: volumes, regions, what lies between
//         image.programs               every program of every volume, as a PE file, with its name
//         image.variables              the settings
//     }
//     uefi::UefiVolume                 all of it as files: what `list` and `extract` show
//
// A damaged part is kept as it is, with what is wrong in its `problems`; the rest is read.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/bytes.hpp"
#include "formats/amd_psp.hpp"
#include "formats/volume.hpp"

namespace cb::formats::uefi {

enum class Kind { Capsule, Region, Volume, File, Section, Padding, Variables };

// Where some bytes lie. An image is unpacked level by level: `within` has the offsets of the packed sections to go through, the first one
// in the chip, each next one in what the one before unpacks to; `from` and `to` count in the last of them (in the chip when there is none).
struct Place {
    std::vector<std::uint64_t> within;
    std::uint64_t from = 0, to = 0;
    bool fixed_size = false;            // a store of variables: as long as it is
    bool te = false;                    // a program stored with a TE header
};

// One part of the image, with the parts it is made of. `data` is there only where there are no `children`.
struct Node {
    Kind kind = Kind::Padding;
    std::uint8_t type = 0;              // a file's or a section's type
    std::string guid;                   // a volume's file system or name, a file's name, a packed section's method
    std::string name;                   // in words: "volume (FFS2)", "driver Setup", "PE32 program"
    std::string detail;                 // what else there is to say: a dependency, a version, how it was packed
    std::uint64_t offset = 0;           // in the chip's image; in what was unpacked for a part of a packed section
    std::uint64_t size = 0;
    bool unpacked = false;              // `offset` counts in unpacked data
    Bytes data;
    std::optional<Place> place;         // of `data`, when uefi_write.hpp can put other bytes there
    std::vector<std::string> problems;
    std::vector<Node> children;
};

struct Program {
    std::string name;                   // the file's own name, the one of its debug data, or its GUID
    std::string guid;
    std::uint8_t file_type = 0;
    std::uint16_t machine = 0;          // the PE file's
    bool from_te = false;               // stored with a TE header, and given its PE headers back
    std::string depends;                // what must be there before it runs, in words; empty when it says nothing
    std::string version;
    Bytes data;                         // a PE file
    std::optional<Place> place;         // as a Node's; none for a program of an option ROM
};

struct Variable {
    std::string name;
    std::string guid;                   // whose variable it is; empty when the store does not say
    std::uint32_t attributes = 0;       // as the store has them
    bool current = true;                // false: deleted, or written anew later in the store
    std::uint64_t store = 0;            // the offset of its store
    bool store_unpacked = false;
    Bytes data;
};

struct Image {
    std::uint64_t size = 0;
    std::vector<Node> nodes;
    std::vector<Program> programs;      // in the order they are stored; the same file in two volumes is here twice
    std::vector<Variable> variables;
    std::vector<amd_psp::Directory> psp;
    std::size_t volumes = 0, files = 0; // counted through every level
    std::size_t problems = 0;
};

// The largest file that is looked through for volumes. A PC's chip has 8 to 64 MB.
inline constexpr std::uint64_t kLargestImage = std::uint64_t{512} << 20;

// Where the first firmware volume begins (a header whose checksum is right); nullopt when there is none.
std::optional<std::uint64_t> find(ByteView file, std::uint64_t from = 0);

// The whole image. FormatError when it holds no volume.
Image read(ByteView file);

// "driver", "PEI module" ...: a file's type in words; "file type XXh" for one the specification does not name.
std::string file_type_name(std::uint8_t type);

// A dependency expression as one line: "A and (B or not C)", with each protocol's GUID. nullopt when it is damaged.
std::optional<std::string> dependency_text(ByteView expression);

// A program stored with the short TE header ("VZ") as the PE file it was made from: the headers TE leaves out are written again, and every
// byte behind them is at its place. FormatError when it is damaged.
Bytes pe_of_te(ByteView te);

// The programs of a PCI option ROM for UEFI (55h AAh; a card's own driver, often in a chip's image too), unpacked. Empty when it has none:
// one for the BIOS of old is code of another kind. FormatError when a program is damaged.
struct OptionProgram {
    std::uint16_t vendor = 0, device = 0;
    Bytes data;
};
std::vector<OptionProgram> option_rom_programs(ByteView rom);

// The image as text: a line for each part, indented by what it is in.
std::string contents_text(const Image& image);

// An image as files: contents.txt, programs/<phase>/<name>.efi, files/<name>/ (every section that is no program), variables/ and psp/.
class UefiVolume final : public media::Volume {
public:
    // nullopt when the file holds no firmware volume.
    static std::optional<UefiVolume> try_open(const std::filesystem::path& file);

    media::VolumeKind kind() const override { return media::VolumeKind::Uefi; }
    const std::vector<media::Entry>& files() override { return entries_; }
    Bytes read(const media::Entry& entry) override;

    // Every place the k-th of files() is stored at; none for a file that cannot be changed.
    const std::vector<Place>& places(std::size_t k) const { return places_.at(k); }
    const Bytes& data(std::size_t k) const { return data_.at(k); }

private:
    UefiVolume() = default;
    std::vector<media::Entry> entries_;
    std::vector<Bytes> data_;   // one for each entry
    std::vector<std::vector<Place>> places_;
};

}  // namespace cb::formats::uefi
