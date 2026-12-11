// formats/capture/image_to_pe.hpp -- a captured memory image of a running Windows program, reconstructed as a static PE the
// rest of the toolchain can read.
//
//     CapturedImage img;                             // the module's bytes in VIRTUAL layout (index == RVA)
//     img.image_base = 0x00400000;
//     img.virtual_image = bytes_read_out_of_the_process;
//     Reconstructed r = image_to_pe::reconstruct(img);   // a PE whose file offset == RVA for every byte
//     fs::write_file(out, r.file);
//
// A program that decrypts its own code at run time (a protected or self-unpacking executable) holds, once running, the real
// code in memory. Read back, that image is in virtual layout: each section's bytes sit at its RVA, not at a file offset. This
// turns such an image into a PE by making file offset == RVA throughout (a "dumped" PE): the headers' file-alignment is set to
// the section alignment, each section's raw pointer and size are set to its virtual address and size, and SizeOfHeaders covers
// the first aligned block. formats::pe::Image then reads it directly (read_rva resolves because offset == RVA), so
// `decompile` runs the normal pipeline on the real code.
//
// Imports: a dumped image's address table holds resolved pointers into other modules, not the thunk tables the loader filled
// them from, so calls to imports read as raw addresses. When the capture resolved those slots back to names (it can, while the
// process is live -- see capture.hpp), it fills CapturedImage::imports, and reconstruct() rebuilds a clean import directory in a
// fresh section: standard descriptors with an import-name table and FirstThunk pointing at the real IAT rvas, so the reader
// (formats::pe::Image::imports) and the decompiler name every slot. With no resolved imports it falls back to the old behaviour.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "core/bytes.hpp"

namespace cb::formats::capture {

// A region of a process's address space that was read back (bytes at `rva`, relative to the module base).
struct Region {
    std::uint32_t rva = 0;
    Bytes bytes;
};

// One resolved import-address-table slot: the rva the code reads the pointer from, and the module + symbol it resolved to.
struct ImportThunk {
    std::uint32_t iat_rva = 0;      // where the slot sits in the image (the FirstThunk entry the code calls through)
    std::string dll;                // the module the symbol came from, e.g. "KERNEL32.dll"
    std::string name;               // the symbol name, empty when imported by ordinal
    std::uint16_t ordinal = 0;      // the ordinal, when `by_ordinal`
    bool by_ordinal = false;
};

// A captured module image. Either `virtual_image` is a flat buffer already in virtual layout (index == RVA, gaps zero), or
// `regions` lists the committed pieces and build_virtual_image() flattens them against the header's SizeOfImage.
struct CapturedImage {
    std::uint64_t image_base = 0;
    Bytes virtual_image;            // the module laid out at its RVAs; empty when `regions` is used instead
    std::vector<Region> regions;    // committed pieces, when the image is given piecewise
    std::vector<ImportThunk> imports;  // resolved IAT slots (empty when imports were not reconstructed); reconstruct() rebuilds them
};

struct Reconstructed {
    Bytes file;                     // the PE to write out (file offset == RVA)
    std::uint32_t entry_rva = 0;    // the entry point written into the headers
    std::uint16_t sections = 0;
    bool is_plus = false;           // PE32+ (64-bit)
    std::uint16_t imports_rebuilt = 0;  // number of IAT slots named into the rebuilt import directory (0 when none)
    std::string note;               // what was and was not done (imports rebuilt or not, entry kept vs overridden)
};

// Flatten `regions` into one virtual-layout buffer of length SizeOfImage (read from the header page at region/offset 0).
// FormatError when the first region does not begin at rva 0 with a readable PE header.
Bytes build_virtual_image(const CapturedImage& img);

// Reconstruct a static PE from the captured image. `oep`, when set, overrides AddressOfEntryPoint (the real entry often
// differs from the header's after the loader has run). FormatError when the image has no valid PE header, TruncatedError
// when it is shorter than its own SizeOfImage.
Reconstructed reconstruct(const CapturedImage& img, std::optional<std::uint32_t> oep = std::nullopt);

}  // namespace cb::formats::capture
