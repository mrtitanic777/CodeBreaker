// Small object files (COFF) that no compiler makes: those of import libraries and of a DLL's exports.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace cb::build::front {

class ObjectWriter {
public:
    using Bytes = std::vector<std::uint8_t>;

    static constexpr std::uint32_t kData = 0xC0000040, kConstants = 0x40000040, kCode = 0x60000020, kLinkerNotes = 0x00000A00, kDebugNotes = 0x42000048;
    static constexpr std::uint32_t kNoGap = 8, kAlign2 = 0x00200000, kAlign4 = 0x00300000, kMayRepeat = 0x1000;
    enum Relocation : std::uint16_t { Address = 6, WithoutBase = 7, SectionNumber = 10, SectionOffset = 11 };
    enum Storage : std::uint8_t { External = 2, Static = 3, Section = 104 };       // (the last: the section wherever it begins)

    // Numbered from 1.
    int section(std::string name, Bytes bytes, std::uint32_t kind);
    // Numbered from 0. `section` is 0 for one that is defined elsewhere.
    int symbol(std::string name, int section, Storage storage = External, std::uint32_t value = 0);
    // The symbol of a section that may repeat, with what the linker needs to know about it; `with`: the section it is taken or left with, 0 for itself.
    int repeatable(int section, int with = 0);
    void relocate(int section, std::uint32_t at, int symbol, Relocation kind);
    // An empty header as a program's, as LIB 2.50 puts one into a library's first object.
    void has_program_header() { has_program_header_ = true; }

    Bytes bytes() const;

private:
    struct Fix {
        std::uint32_t at;
        int symbol;
        Relocation kind;
    };
    struct Part {
        std::string name;
        Bytes bytes;
        std::uint32_t kind;
        std::vector<Fix> fixes;
    };
    struct Name {
        std::string text;
        int section;
        Storage storage;
        std::uint32_t value;
        int with;                   // (repeatable); -1: any other symbol
        int place;                  // in the file: a symbol with more about it takes two
    };
    Part& part(int section) { return parts_[static_cast<std::size_t>(section) - 1]; }

    std::vector<Part> parts_;
    std::vector<Name> names_;
    int places_ = 0;
    bool has_program_header_ = false;
};

// `size` bytes of a number, the low one first.
void put_number(std::vector<std::uint8_t>& to, std::uint32_t value, int size);
void put_text(std::vector<std::uint8_t>& to, std::string_view text);

}  // namespace cb::build::front
