// formats/dell_bios.hpp -- a Dell BIOS update of the 2000s (a Dimension 3000's D3000A03.EXE), and what the BIOS in it is made of.
//
// The file is a program that starts under DOS and Windows, with the BIOS behind its last section: "DellBIOS", a few fields and a gzip
// stream. That holds the image of the flash chip (its size is a multiple of 64 KB) and a header, "$RBU", with the version ("A03").
//
// The image begins with a chain of blocks, one straight behind the other: a 16-bit size, a byte that says which block it is, and the
// data, up to the erased part of the chip (FFh). Most blocks are packed by a small byte-wise LZ; the others (the processor's microcode,
// the ACPI tables) are stored. The chip ends with the code that starts the computer, which is not packed. Blocks 1 and 2 are the two
// halves of the BIOS that stays in memory, segment F000h; others are option ROMs (55h AAh) and the pictures shown while it starts.
//
//     if (const auto bios = dell_bios::open(file_bytes)) {
//         bios->version, bios->model, bios->rom        "A03", "Dimension 3000", the chip's image
//         for (const auto& b : bios->blocks) ...       b.id, b.offset, b.packed, b.data
//     }
//     dell_bios::DellBiosVolume                        all of it as files: what `media` and `extract` show
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/bytes.hpp"
#include "formats/png.hpp"
#include "formats/volume.hpp"

namespace cb::formats::dell_bios {

// The id write_image gives a block of erased bytes. No BIOS asks for it.
constexpr std::uint8_t kFiller = 0xFF;

struct Block {
    std::uint8_t id = 0;
    std::uint32_t offset = 0;        // of its 3-byte head, in the chip's image
    std::uint32_t stored_size = 0;   // its bytes there, without the head
    bool packed = false;
    Bytes data;                      // unpacked
};

struct Bios {
    std::uint64_t payload = 0;   // where "DellBIOS" is in the file; before it is the updater itself
    std::string version;         // "A03"; empty when the image has no $RBU header
    std::string model;           // "Dimension 3000"; empty when the BIOS does not name it
    Bytes rom;
    std::vector<Block> blocks;
};

// Where the BIOS begins in an updater ("DellBIOS" behind the last section of a PE file, a gzip stream after it); nullopt for every other
// file. Reads the headers alone.
std::optional<std::uint64_t> find(ByteView file);
std::optional<std::uint64_t> find(const std::filesystem::path& file);

// The BIOS of an updater; nullopt when `find` finds none, FormatError when what is there is damaged.
std::optional<Bios> open(ByteView file);

// The data of a packed block; nullopt when it is not packed so (a copy from before its beginning, or an end that is not the block's).
std::optional<Bytes> unpack(ByteView packed);

// The other way: data as `unpack` reads it, in the fewest bytes the packing allows. Empty for empty data.
Bytes pack(ByteView data);

// The chain of blocks at the start of a chip's image. FormatError when there is none.
std::vector<Block> read_blocks(ByteView rom);

// A chip's image with these blocks as its chain, one behind the other in this order, and everything behind the original's chain as it is:
// the erased room, now smaller or larger, and the code that starts the computer. A block whose id and data one of the original's has keeps
// its stored bytes, so an image written from its own blocks is the same image; any other is packed, or stored when `packed` is false.
// The start code reads stored blocks in place, so one that the original has too stays at its address while there is room before it, and
// keeps its distance from a 16-byte line after that; a block with the id kFiller takes up what is left between.
// FormatError when the blocks do not fit, or a block to be stored would be taken for a packed one. `offset` and `stored_size` are not read.
Bytes write_image(ByteView rom, std::span<const Block> blocks);

// The bytes between the chain of blocks and the code at the chip's end: what there is room for.
std::size_t free_room(ByteView rom);

// The picture a block is: 16 or 256 colours with its palette. nullopt when it is none.
std::optional<png::Image> picture(ByteView block);

// A picture as a block to put in place of the picture `like`: of its size and its kind (16 or 256 colours). FormatError when the picture has
// another size, or more colours than `like` has room for.
Bytes picture_block(const png::Image& image, ByteView like);

// Whether a block is an option ROM: 55h AAh, its size in 512-byte units, and bytes that add up to 0.
bool is_option_rom(ByteView block);

// Real-mode code that is no file of its own (at most 64 KB, run at `segment`:0), as a DOS program whose second segment it is: the first calls
// each of `entries` and ends, so what reads DOS programs finds the functions, and the header says where the code runs (dos::kFixedMark), so
// it is read at its own addresses. It is for reading, not for running.
Bytes as_dos_program(ByteView code, std::span<const std::uint16_t> entries, std::uint16_t segment);

// An updater as files: updater.exe (the program without the BIOS), bios.rom (the chip), main-bios.exe (segment F000h) and option-rom-XX.exe
// (both made by as_dos_program), pictures/XX.png, and every block unpacked as blocks/NN-XX.bin (its place in the chain, its id).
class DellBiosVolume final : public media::Volume {
public:
    // nullopt when the file is no Dell BIOS update; FormatError when it is a damaged one.
    static std::optional<DellBiosVolume> try_open(const std::filesystem::path& file);

    media::VolumeKind kind() const override { return media::VolumeKind::DellBios; }
    const std::vector<media::Entry>& files() override { return entries_; }
    Bytes read(const media::Entry& entry) override;

private:
    DellBiosVolume() = default;
    void add(std::string path, Bytes data, std::uint64_t start);
    std::vector<media::Entry> entries_;
    std::vector<Bytes> data_;   // one for each entry
};

}  // namespace cb::formats::dell_bios
