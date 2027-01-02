// source/assembly_parts.hpp -- the files of a 32-bit program that were assembly, cut out of its byte-exact listing (source/pe_writer) under their own names.
//
//     const assembly_parts::Listing listing(nasm_text);              // the program's whole listing, with a label at each of marks(files)
//     const auto made = assembly_parts::cut(listing, file, names);   // trap.asm: made->text, in MASM's language (ml /c /coff); nothing: `why` says why not
//
// A program's symbol file may name the sources it was made of (naming::names::Namer::assembly_files): what was written in assembly stays assembly, and is no C.
// A cut file says its instructions as the listing does, each address by name: its own places as labels (PUBLIC where others see them), the program's other
// functions and variables as EXTRN, by the linker's name or, where the symbol file has none, by the C's (`_name`).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cb::source::assembly_parts {

using Va = std::uint64_t;

struct File {
    std::string name;                                    // trap.asm
    std::vector<std::pair<Va, std::uint32_t>> spans;     // the code it gave: (address, size)
};

struct Variable {
    Va start = 0;
    std::uint32_t size = 0;
    std::string name;   // as the C has it
};

struct Names {
    std::string program;                       // ntoskrnl.exe
    std::map<Va, std::string> linker;          // as the linker had them: _KeBugCheck@4, @KfLowerIrql@4, __imp__HalMakeBeep@4
    std::set<Va> shared;                       // of those, what other files see
    std::map<Va, std::string> functions;       // as the C has them
    std::vector<Variable> variables;           // by address
    std::vector<std::pair<Va, Va>> assembly;   // what is in files of assembly, this one's and the others': [from, to)
    std::map<std::string, Va> imports;         // the listing's label of a slot of the import address table -> where it is
};

// Where a listing needs a label for these files to be cut out of it: where each of their spans begins and ends, and at the linker's names in them.
std::set<Va> marks(std::span<const File> files, const std::map<Va, std::string>& linker);

// The listing by line, with where each labelled address is.
class Listing {
public:
    explicit Listing(std::string_view nasm);
    Listing(const Listing&) = delete;   // (its lines are views of its text)
    Listing& operator=(const Listing&) = delete;
    std::span<const std::string_view> lines() const { return lines_; }
    std::span<const std::string_view> macros() const { return std::span(lines_).first(macros_); }   // what stands before the first section
    // The lines of [from, to): nullopt where the listing has no label at one of the two.
    std::optional<std::span<const std::string_view>> between(Va from, Va to) const;

private:
    std::string text_;
    std::vector<std::string_view> lines_;
    std::size_t macros_ = 0;
    std::map<Va, std::size_t> at_;
};

struct Cut {
    std::string text;    // empty: it could not be cut
    std::string why;
};
Cut cut(const Listing& listing, const File& file, const Names& names);

}  // namespace cb::source::assembly_parts
