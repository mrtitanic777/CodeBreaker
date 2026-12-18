// exact/standin.hpp -- a source file's object module for the link of the whole program, with stand-ins.
//
// A module is compiled whole. A function of it that is not yet the program's would be of another length and push
// everything behind it out of place; so, for the link, its code in the object module is replaced by THE PROGRAM'S
// BYTES for that function - a stand-in, with no words for the linker to fill (they are filled already) - and the
// functions behind it are moved, the module's records written again. What the linked program then proves is
// everything else: the order of the files, the data, the place of every variable, the library's part, the header
// and the relocation table. A stand-in proves nothing about its function; the ledger is what counts the functions.
//
// Where a project has several toolchains, a function another toolchain's object of the same file gives is taken
// from that object (its names renumbered) before the program's bytes are.
//
// The fix-ups are read and written again as their records state them (exact/fixupp).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "exact/compare.hpp"
#include "exact/symbols.hpp"
#include "exact/x86.hpp"

namespace cb::exact::standin {

// ---- the stand-in object ---------------------------------------------------------------------------------------------

// What rebuild reads of the project.
struct Program {
    ByteView image;                         // the program's bytes
    const SymbolTable& symbols;             // SYMBOLS
    compare::Program compare;               // what comparing a function reads (data segment, load segment, code bases)
    // The places in the load image the loader adds the load segment to, ascending: the packed original's relocation
    // table when the project has one, else the program's own.
    std::span<const std::uint32_t> relocations;
};

struct Rebuilt {
    Bytes object;                           // the object module again
    std::vector<std::string> stand_ins;     // the names of the functions that are stand-ins
};

// `raw` is the module the compiler made; `addrs` where its functions stand in the program, in order; `end` where its
// code ends. `title` renames the module (and its far data and code segments) after the file; `alts` are the same
// file's objects from the project's other toolchains. Throws FormatError when the count of compiled functions is not
// that of `addrs`, or a stand-in's relocation has no name in SYMBOLS to link to.
Rebuilt rebuild(const Program& program, ByteView raw, std::span<const std::uint32_t> addrs, std::uint32_t end,
                std::optional<std::string_view> title, std::span<const Bytes> alts,
                const x86::Decoder16& decoder = x86::capstone_decoder());

}  // namespace cb::exact::standin
