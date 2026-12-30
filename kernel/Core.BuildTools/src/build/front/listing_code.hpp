// An object file seen as an assembler's source: every place that something leads to has a name, and code is instructions again.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "build/front/instruction_reader.hpp"
#include "build/front/listing_notes.hpp"
#include "build/front/object_file.hpp"

namespace cb::build::front {

class ListedModule {
public:
    using Reference = ObjectFile::Reference;
    struct Item {
        enum class Kind : std::uint8_t {
            Instruction,
            Address,        // of a table that a jump reads
            Bytes,
        };
        std::uint32_t at = 0, size = 0;         // in the section
        Kind kind = Kind::Instruction;
        Instruction code;
        std::optional<std::int32_t> depth;      // 32 bits: how far ESP is below the return address before it, where that is known
    };
    struct Function {
        const ListingNotes::Function* notes = nullptr;
        int section = 0;
        std::uint32_t begin = 0, end = 0;
        std::vector<Item> items;                // all of [begin, end), in this order
    };
    // What a place that the linker fills in means.
    struct Goal {
        int symbol = -1;
        int section = -1;                       // both -1: DGROUP
        std::uint32_t at = 0;                   // in `section`
        std::int64_t plus = 0;                  // behind the symbol
    };

    ListedModule(ObjectFile object, const ListingNotes& notes, bool is_32);
    ListedModule(const ListedModule&) = delete;
    ListedModule& operator=(const ListedModule&) = delete;

    const ObjectFile& object() const { return object_; }
    const ListingNotes& notes() const { return notes_; }
    bool is_32() const { return is_32_; }
    // Those of a section in the order they stand there.
    const std::vector<Function>& functions(int section) const { return functions_.at(static_cast<std::size_t>(section)); }

    const Reference* reference(int section, std::uint32_t at) const;    // the one that begins there
    const std::map<std::uint32_t, const Reference*>& references(int section) const { return references_.at(static_cast<std::size_t>(section)); }
    static int width_of(const Reference& r);
    Goal goal(int section, const Reference& r) const;
    struct Name {
        std::string name;                       // `_x`, `$L12`; of DGROUP `DGROUP`
        std::int64_t plus = 0;
        std::string whole() const { return plus == 0 ? name : name + (plus > 0 ? "+" : "") + std::to_string(plus); }
    };
    Name name_of(const Goal& g) const;
    Name name_at(int section, std::uint32_t at) const;
    // The symbol an instruction's jump or call leads to; -1: none.
    int symbol_called(int section, const Item& item) const;

    // The names that are defined at a place: symbols by their numbers, and a label.
    std::vector<int> symbols_at(int section, std::uint32_t at) const;
    const std::string* label_at(int section, std::uint32_t at) const;
    // The next place behind `at` with a name; `end` when there is none before it.
    std::uint32_t next_name(int section, std::uint32_t at, std::uint32_t end) const;

private:
    void name_data();
    void label(int section, std::uint32_t at, const char* kind);
    void read(Function& f);

    ObjectFile object_;                 // with names that an assembler takes
    const ListingNotes& notes_;
    const bool is_32_;
    int number_ = 0;                                                        // of the last label
    std::vector<std::map<std::uint32_t, const Reference*>> references_;     // of each section
    std::vector<std::multimap<std::uint32_t, int>> symbols_;                // ... those defined there
    std::vector<std::map<std::uint32_t, std::string>> labels_;
    std::vector<std::vector<Function>> functions_;
};

// `B::f` of ?f@B@@QAEXXZ, as far as it can be told without the types in it; empty: no name of C++.
std::string readable_name(const std::string& decorated);

}  // namespace cb::build::front
