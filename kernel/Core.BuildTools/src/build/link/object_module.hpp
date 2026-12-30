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

struct Fixup {
    // What is written at the place.
    enum class Place : std::uint8_t { LowByte, HighByte, Offset16, Selector, Far16, Offset32, Far32, FromBase32 };       // (the last: from the program's base on)
    Place place = Place::Offset16;
    bool is_relative = false;               // to the end of the place
    std::uint32_t offset = 0;               // in the segment
    Reference target;
    std::optional<Reference> frame;         // none: the target's own
    std::uint32_t displacement = 0;         // added to what stands at the place
};

constexpr std::uint32_t size_of(Fixup::Place place) {
    switch (place) {
    case Fixup::Place::LowByte:
    case Fixup::Place::HighByte: return 1;
    case Fixup::Place::Offset16:
    case Fixup::Place::Selector: return 2;
    case Fixup::Place::Far16:
    case Fixup::Place::Offset32:
    case Fixup::Place::FromBase32: return 4;
    case Fixup::Place::Far32: return 6;
    }
    return 0;
}

// What the compiler put apart under a name, so that the linker keeps one of all modules' (COMDAT).
struct Apart {
    enum class Choice : std::uint8_t { Only, Any, SameSize, SameBytes };
    enum class Room : std::uint8_t { InSegment, FarCode, FarData };
    std::string name;
    Choice choice = Choice::Any;
    Room room = Room::InSegment;
    bool is_local = false;
};

struct ObjectSegment {
    enum class Joining : std::uint8_t { Private, Public, Stack, Common };
    std::string name, class_name;
    std::uint32_t alignment = 1;
    Joining joining = Joining::Public;
    bool is_32 = false;
    std::optional<std::uint16_t> paragraph; // it stands at a fixed place in memory
    std::uint32_t size = 0;
    Bytes bytes;                            // up to the last byte that was given; the rest is zeros
    std::vector<Fixup> fixups;              // in the order of the file
    std::optional<Apart> apart;             // then name and class are those of the segment it goes into
    std::vector<std::pair<std::uint32_t, std::uint32_t>> data;      // the places in code that are not instructions: from, to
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
};

struct ExternalName {
    std::string name;
    bool is_local = false;
    std::optional<std::uint32_t> common_size;       // a variable that any module may define
    bool is_far_common = false;
    std::optional<std::size_t> otherwise;   // the external that stands in for it when nothing defines it
};

// A name that the module takes from a DLL, or gives to others.
struct ImportedName {
    std::string name, module, entry;        // `entry` empty: `ordinal` counts
    std::uint16_t ordinal = 0;
};
struct ExportedName {
    std::string name, internal;
    std::optional<std::uint16_t> ordinal;
    bool is_resident = false;
    bool has_no_data = false;
    bool is_private = false;                // it is not to be in the import library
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
    std::optional<StartAddress> start;
    bool wants_dos_order = false;           // code, then data, then the data group with BSS and STACK at its end

    // As messages and the map name it: a.obj(a.obj), c.lib(a.c)
    std::string called() const { return file + "(" + (is_member ? name : file) + ")"; }
};

}  // namespace cb::build::linking
