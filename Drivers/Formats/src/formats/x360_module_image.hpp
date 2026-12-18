// formats/x360_module_image.hpp -- an Xbox 360 module as a port runs it: everything the runtime needs from the module's XEX,
// taken once by CodeBreaker when it converts the game, so a port reads no XEX at run time (docs/xbox360/runtime.md, 2.5). A game's
// modules are compiled into its exe from this (recompile/x360project.hpp: write_image_source); a system module's data the runtime
// reads (xam.xex's, huduiskin.xex's, from the user's own system update) is an .x3m file.
//
// An .x3m file holds the module's decoded image (decrypted, decompressed), the copy of its XEX header the guest reads through its
// loader entry (XexHeaderBase, RtlImageXexHeaderField), and what the loader takes from the header: base, size, entry point,
// default stack size, title ID, TLS, the import records merged by (library, ordinal), the exports, the resources.
//
// The file, little-endian:
//   "CBX3MOD\0"                    magic (8 bytes)
//   u32 version                    kVersion
//   u32 image_base, image_size, entry_point, default_stack_size, title_id
//   u32 tls_slots, tls_raw_data_address, tls_data_size, tls_raw_data_size
//   u32 header_size, import_count, export_count, resource_count
//   header bytes                   header_size
//   imports                        each: u8 name length, the library's name, u16 ordinal, u32 slot, u32 thunk
//   exports                        each: u16 ordinal, u32 address
//   resources                      each: char name[8] (zero padded), u32 address, u32 size
//   image bytes                    image_size
//
// The runtime's reader is src/xbox360/runtime/src/xex.cpp; both follow this layout.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace xex {
class XexFile;
}

namespace cb::formats::x360image {

inline constexpr std::uint32_t kVersion = 1;
inline constexpr char kMagic[8] = {'C', 'B', 'X', '3', 'M', 'O', 'D', '\0'};

struct Import {
    std::string library;          // "xboxkrnl.exe", "xam.xex", or another module of the title
    std::uint16_t ordinal = 0;
    std::uint32_t slot = 0;       // the 4-byte slot the loader fills; 0 when the module imports only the thunk
    std::uint32_t thunk = 0;      // the 16-byte code thunk of a function import; 0 for a variable
    friend bool operator==(const Import&, const Import&) = default;
};

struct Resource {
    std::string name;             // up to 8 characters
    std::uint32_t address = 0, size = 0;
    friend bool operator==(const Resource&, const Resource&) = default;
};

struct ModuleImage {
    Bytes header;                 // the XEX header, up to the image data
    std::uint32_t image_base = 0, image_size = 0, entry_point = 0, default_stack_size = 0x40000, title_id = 0;
    std::uint32_t tls_slots = 0, tls_raw_data_address = 0, tls_data_size = 0, tls_raw_data_size = 0;
    std::vector<Import> imports;  // by (library, ordinal)
    std::map<std::uint16_t, std::uint32_t> exports;   // ordinal -> guest address
    std::vector<Resource> resources;
    Bytes image;                  // image_size bytes, at image_base
    friend bool operator==(const ModuleImage&, const ModuleImage&) = default;
};

// The module image of a parsed XEX. FormatError when it is a patch, its image cannot be decoded, or its imports are inconsistent.
ModuleImage from_xex(const ::xex::XexFile& file);
// The same from a file's bytes.
ModuleImage from_xex_bytes(ByteView xex);

Bytes write(const ModuleImage& image);
// FormatError when `data` is not a module image of this version.
ModuleImage read(ByteView data);

// Reads an XEX and writes its module image.
void convert(const std::filesystem::path& xex, const std::filesystem::path& out);

}  // namespace cb::formats::x360image
