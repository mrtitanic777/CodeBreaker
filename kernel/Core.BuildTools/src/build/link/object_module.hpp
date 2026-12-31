// One object file as the linker sees it, whatever format it was read from.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/bytes.hpp"

namespace cb::build::linking {

// What a fixup's target or frame is: a place in one of the lists of its module.
struct Reference {
    enum class Kind : std::uint8_t { Segment, Group, External };
    Kind kind = Kind::External;
    std::size_t index = 0;
};

// What a section of a COFF object or a program for Windows NT is.
namespace section_flags {
inline constexpr std::uint32_t kNoPadding = 0x8, kCode = 0x20, kData = 0x40, kNoData = 0x80, kForLinker = 0x200, kLeftOut = 0x800, kApart = 0x1000;
inline constexpr std::uint32_t kManyRelocations = 0x1000000, kDiscardable = 0x2000000, kNotCached = 0x4000000, kStays = 0x8000000;
inline constexpr std::uint32_t kShared = 0x10000000, kExecutable = 0x20000000, kReadable = 0x40000000, kWritable = 0x80000000;
}  // namespace section_flags

struct Fixup {
    // What is written at the place.
    enum class Place : std::uint8_t { LowByte, HighByte, Offset16, Selector, Far16, Offset32, Far32, FromBase32, FromSection32 };      // (the last two: from the program's base and from its section on)
    Place place = Place::Offset16;
    bool is_relative = false;               // to the end of the place
    bool is_for_the_loader = false;         // of an OMF object: an offset that the loader is to put in (location 5)
    std::uint32_t offset = 0;               // in the segment
    Reference target;
    std::optional<Reference> frame;         // none: the target's own
    std::uint32_t displacement = 0;         // added to what stands at the place
    std::uint32_t number = 0;               // of an OMF object: the how many-eth of the module it is
};

constexpr std::uint32_t size_of(Fixup::Place place) {
    switch (place) {
    case Fixup::Place::LowByte:
    case Fixup::Place::HighByte: return 1;
    case Fixup::Place::Offset16:
    case Fixup::Place::Selector: return 2;
    case Fixup::Place::Far16:
    case Fixup::Place::Offset32:
    case Fixup::Place::FromBase32:
    case Fixup::Place::FromSection32: return 4;
    case Fixup::Place::Far32: return 6;
    }
    return 0;
}

// What the compiler put apart under a name, so that the linker keeps one of all modules' (COMDAT).
struct Apart {
    enum class Choice : std::uint8_t { Only, Any, SameSize, SameBytes, Largest, With };     // With: it is there when another segment is
    enum class Room : std::uint8_t { InSegment, FarCode, FarData };
    std::string name;
    Choice choice = Choice::Any;
    Room room = Room::InSegment;
    bool is_local = false;
    std::size_t with = 0;                   // for Choice::With: that segment of the module
};

struct ObjectSegment {
    enum class Joining : std::uint8_t { Private, Public, Stack, Common };
    std::string name, class_name;
    std::uint32_t alignment = 1;
    Joining joining = Joining::Public;
    bool is_32 = false;
    std::uint32_t section_flags = 0;        // of a COFF object
    std::optional<std::uint16_t> paragraph; // it stands at a fixed place in memory
    std::uint32_t size = 0;
    Bytes bytes;                            // up to the last byte that was given; the rest is zeros
    std::vector<Fixup> fixups;              // in the order of the file
    std::optional<Apart> apart;             // then name and class are those of the segment it goes into
    std::vector<std::pair<std::uint32_t, std::uint32_t>> data;      // the places in code that are not instructions: from, to
    bool is_for_debuggers = false;          // nothing of it goes into the program (debug_parts has it)
};

struct ObjectGroup {
    std::string name;
    std::vector<std::size_t> segments;
};

struct PublicName {
    std::string name;
    std::optional<std::size_t> segment;     // none: `offset` is a number of its own
    std::uint32_t offset = 0;
    bool is_local = false;                  // to the module
    std::uint16_t paragraph = 0;            // of a number: where in memory it is counted from
};

struct ExternalName {
    std::string name;
    bool is_local = false;
    std::optional<std::uint32_t> common_size;       // a variable that any module may define
    bool is_far_common = false;
    std::optional<std::size_t> otherwise;   // the external that stands in for it when nothing defines it
    bool is_section = false;                // the first section of this name out of the modules that are called as this one
    bool is_in_libraries = false;           // it is looked for there before that
};

// A name that the module takes from a DLL, or gives to others.
struct ImportedName {
    enum class Kind : std::uint8_t {
        Function,                           // the name is that of a jump to it
        Variable,                           // only the place with its address has a name, __imp_NAME
        Constant,                           // the name is that of this place, too
    };
    std::string name, module, entry;        // `entry` empty: `ordinal` counts
    std::uint16_t ordinal = 0;
    Kind kind = Kind::Function;
};
struct ExportedName {
    std::string name, internal;
    std::optional<std::uint16_t> ordinal;
    bool is_resident = false;
    bool has_no_data = false;
    bool is_private = false;                // it is not to be in the import library
    bool has_no_name = false;               // others know it by its number alone
    bool is_data = false, is_constant = false;                  // (for the import library)
    std::uint8_t parameter_words = 0;
};

// Who asks for `name` gets `target`.
struct Alias {
    std::string name, target;
};

struct StartAddress {
    Reference target;
    std::uint32_t displacement = 0;
};

// What a compiler told debuggers (CodeView). It goes into the program beside the code, and nothing in it makes the linker take or keep anything.
struct DebugPart {
    enum class Kind : std::uint8_t { Symbols, Types, PrecompiledTypes, Frames };    // (Frames: how much of the stack each function uses, for those that have no EBP)
    struct Place {                                                  // that names something in the program
        enum class What : std::uint8_t { Offset, Section, FromBase };           // in its section; the number of that; from the program's base on
        What what = What::Offset;
        std::uint32_t offset = 0;                                   // in the part
        std::uint8_t size = 4;                                      // of the number there
        std::string symbol;                                         // or, when it is empty:
        std::size_t segment = 0;
        std::uint32_t displacement = 0;
    };
    Kind kind = Kind::Symbols;
    Bytes bytes;
    std::vector<Place> places;
    std::optional<std::size_t> with;                                // it counts only when this segment is in the program
};

inline constexpr std::uint32_t kDebugEntrySize = 28;                // in the directory of a program for Windows NT

// Lines of one source file that stand one behind the other in a segment.
struct LineRun {
    struct Line {
        std::uint32_t offset = 0;
        std::uint16_t number = 0;
    };
    std::string file;
    std::size_t segment = 0;
    std::uint32_t end = 0;                                          // the first place behind them
    std::vector<Line> lines;
};

struct ObjectModule {
    std::string name;                       // as the object calls itself
    std::string file;                       // as the link names it: a.obj, or c.lib
    bool is_member = false;                 // of a library
    std::vector<ObjectSegment> segments;
    std::vector<ObjectGroup> groups;
    std::vector<PublicName> publics;
    std::vector<ExternalName> externals;
    std::vector<ImportedName> imports;
    std::vector<ExportedName> exports;
    std::vector<Alias> aliases;
    std::vector<std::string> libraries;     // it asks for
    std::vector<std::string> wanted;        // names that are to be there though nothing asks for them
    std::string entry;                      // the function where the program begins, as the source has it
    std::vector<std::pair<std::string, std::string>> merged_sections;           // the first becomes a part of the second
    std::optional<StartAddress> start;
    std::vector<DebugPart> debug_parts;
    std::vector<LineRun> line_runs;
    bool wants_dos_order = false;           // code, then data, then the data group with BSS and STACK at its end

    // As messages and the map name it: a.obj(a.obj), c.lib(a.c)
    std::string called() const { return file + "(" + (is_member ? name : file) + ")"; }
};

}  // namespace cb::build::linking
