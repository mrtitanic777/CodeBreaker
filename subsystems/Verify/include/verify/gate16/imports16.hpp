// verify/gate16/imports16.hpp -- which imports the functions of a 16-bit module name.
//
//     const ImportSites original(module), rebuilt(built_module);
//     std::set<std::string> known = original.within(segment, from, end);      // (and of the functions it calls, whose bodies ours may have inlined)
//     if (auto wrong = foreign_import(rebuilt.of(segment_ours, body_ours), known, numbers)) ... *wrong is named by ours alone
//
// A number that happens to be where the decompiler keeps an import's address comes out of it as that import: TAPI's LINEOPEN compares with D000h, its C with the
// offset of a function of KERNEL. Both run alike here, where an import lies where the decompiler has it, and nowhere else. But the linker says what is an import:
// every use of one has a fix-up.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "decompile/describe.hpp"
#include "formats/ne.hpp"

namespace cb::verify::gate16 {

class ImportSites {
public:
    ImportSites() = default;
    explicit ImportSites(const formats::ne::Module& module);
    // The imports the instructions of `body`, in that segment, are fixed up with: "KERNEL.@621", or "VER.GETFILEVERSIONINFO" for one imported by name.
    std::set<std::string> of(std::uint32_t segment, const std::vector<decompile::describe::Insn>& body) const;
    // Those of all the places from `from` to before `end`.
    std::set<std::string> within(std::uint32_t segment, std::uint32_t from, std::uint32_t end) const;

private:
    std::map<std::uint32_t, std::map<std::uint32_t, std::string>> sites_;   // by the segment (from 1) and the place in it
};

// The first import ours names and the original does not. KERNEL's __AHSHIFT and __AHINCR are numbers, 3 and 8: an original with the number itself in an instruction
// (`numbers`) may have them written by name.
std::optional<std::string> foreign_import(const std::set<std::string>& ours, const std::set<std::string>& original, const std::set<std::int64_t>& numbers);

}  // namespace cb::verify::gate16
