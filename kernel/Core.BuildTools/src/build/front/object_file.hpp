// What an object file holds, whatever its format: segments with their bytes, names, and the places the linker fills in.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cb::build::front {

struct ObjectFile {
    // A place the linker fills in. What stands in the bytes there is added to the address.
    struct Reference {
        enum class Kind : std::uint8_t {
            Offset16, Segment, FarPointer, Relative16,      // 16 bits; Relative16: from the end of the place on
            Offset32, Relative32, SectionIndex, SectionOffset,
            Image32,            // from where the program begins in memory
        };
        std::uint32_t at = 0;
        Kind kind = Kind::Offset16;
        int symbol = -1;            // of `symbols`
        int section = -1;           // or, when that is -1, the start of a section; both -1: DGROUP
        bool is_of_far_function = false;    // Offset16, in code: OMF tells the linker, which may leave it to the loader
    };
    struct Line {
        std::uint32_t at = 0;
        std::uint32_t line = 0;
        std::uint32_t file = 0;     // 0: of `source`; else other_sources[file - 1]
    };
    struct Section {
        enum class Kind : std::uint8_t { Code, Data, Constants, Zero, Debug, Directives };  // (Debug: CodeView's)
        std::string name;
        std::string class_name;     // OMF
        Kind kind = Kind::Data;
        int alignment = 2;
        bool in_group = false;      // DGROUP
        // The linker keeps one of all sections that define the same name (COMDAT). It defines one name only, at its start. In OMF it goes into the
        // segment that has its name here, a far function wherever there is room.
        bool is_common = false;
        bool is_alone = false;      // ... and no other module may have one of that name
        std::vector<std::uint8_t> bytes;
        std::uint32_t zeros = 0;    // Zero: its size
        std::vector<Reference> references;
        std::vector<Line> lines;
        int belongs_to = -1;        // COFF: the common section it is kept and left out with; it defines no name for others
        int place = 0;              // OMF: the segments stand in this order, those of one place as they stand here
        int turn = 0;               // COFF, of code: which one had a function first (0: not said)

        std::uint32_t size() const { return kind == Kind::Zero ? zeros : static_cast<std::uint32_t>(bytes.size()); }
    };
    struct Symbol {
        enum class Kind : std::uint8_t {
            External, Defined,
            Common,                 // not given a value: the linker makes one of all of a name
        };
        std::string name;
        Kind kind = Kind::External;
        bool is_local = false;      // no other module sees it
        bool is_function = false;
        bool is_far = false;        // Common: outside DGROUP; a function in a section that is common: reached by far calls only
        int section = -1;           // Defined
        std::uint32_t offset = 0;
        std::uint32_t size = 0;     // Common
        std::uint32_t element = 1;  // ... of an array: one element's
        int stand_in = -1;          // External: the symbol that is taken when no module defines this one (a weak name)
    };

    std::string source;             // the name of the source file
    std::vector<std::string> other_sources;     // ... and of the files read into it that lines are of
    const std::string& source_of(const Line& l) const { return l.file == 0 ? source : other_sources.at(l.file - 1); }
    bool is_32 = false;             // as_omf: segments of 32 bits, reached in the flat model
    std::vector<Section> sections;
    std::vector<Symbol> symbols;
    std::vector<std::string> libraries;     // searched without being named to the linker
    std::vector<std::string> comments;      // #pragma comment(user, ...)
    std::vector<std::string> linker_options;    // #pragma comment(linker, ...)
    std::vector<int> exports;       // of `symbols`

    std::vector<std::uint8_t> as_omf() const;
    std::vector<std::uint8_t> as_coff() const;
};

}  // namespace cb::build::front
