// The modules of a link put together: which module has each name, and where every segment stands.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "build/link/library.hpp"
#include "build/link/object_module.hpp"
#include "build/link/plan.hpp"

namespace cb::build::linking {

struct Symbol {
    std::string name;
    struct Place {
        std::size_t module = 0;
        std::optional<std::size_t> segment;             // none: `offset` is a number of its own
        std::uint32_t offset = 0;
        std::uint16_t paragraph = 0;                    // of a number: where in memory it is counted from
    };
    std::optional<Place> place;
    const ImportedName* import = nullptr;               // a DLL has it
    std::vector<std::size_t> users;                     // the modules that ask for it, each once
    bool is_wanted = false;                             // the directives ask for it: the start, an export
    bool may_be_common = false;                         // a module has it as a variable that any may define
    bool is_reached = false;                            // something that is in the program refers to it (of COFF objects)
    bool has_stand_in = false;                          // a module says what to take when nothing defines it

    bool is_missing() const { return !place && import == nullptr; }
};

// Segments of one name and class out of all modules.
struct CombinedSegment {
    struct Part {
        std::size_t module = 0, segment = 0;
        std::uint32_t offset = 0;                       // in the combined segment
    };
    std::string name, class_name, group;                // `group` empty: it is in none
    std::vector<Part> parts;
    std::uint32_t alignment = 1, size = 0;
    std::uint32_t next = 0;                             // where the next part may begin: an empty one moves it, and not the size (but LINK's)
    std::uint32_t stored = 0;                           // so much of it has bytes
    bool is_code = false, is_32 = false;
    SegmentTraits traits;
    std::size_t loaded = 0;                             // the loaded segment that it is in, from 0 on
    std::uint32_t offset = 0;                           // in there
};

// What the loader knows as one segment.
struct LoadedSegment {
    std::string name;                                   // of a section of a COFF program
    std::vector<std::size_t> combined;
    std::uint32_t size = 0, stored = 0;
    std::uint32_t address = 0;                          // of flat programs: from the base on
    std::uint32_t section_flags = 0;                    // of a COFF program
    std::uint32_t stack = 0;                            // so much of `size` is the stack, whose room the loader of Windows makes
    bool is_code = false, is_32 = false;
    SegmentTraits traits;
};

struct Location {
    std::size_t loaded = 0;
    std::uint32_t offset = 0;
};

class Program {
public:
    using Say = std::function<void(int number, const std::string& text)>;               // a warning, from 2000 on an error

    // More modules are taken out of `libraries`, which grow by those that the modules ask for.
    Program(Plan plan, std::vector<ObjectModule> modules, Libraries& libraries, Say say);

    const Plan& plan() const { return plan_; }
    const std::vector<ObjectModule>& modules() const { return modules_; }
    const std::vector<CombinedSegment>& segments() const { return segments_; }
    const std::vector<LoadedSegment>& loaded() const { return loaded_; }
    // The number of a loaded segment in the file, from 1 on. In a program for 16-bit Windows an empty one is not in the file, and what stands in it has
    // the number of the next: so LINK has it.
    std::size_t number(std::size_t loaded) const;
    std::size_t count_in_file() const { return number(loaded_.size()) - 1; }
    // Where the first of them stands in a program for Windows NT: behind the headers, that may be large.
    std::uint32_t first_address() const { return first_address_; }
    std::size_t sections_left_out() const { return sections_left_out_; }                // of a COFF program: names of sections that nothing of is in it
    void begin_at(std::uint32_t address);

    // In a program for DOS or a raw image: the place in memory from the program's beginning on, and the paragraphs that a segment register holds for a
    // loaded segment and for a module's segment.
    std::uint32_t linear(const Location& at) const;
    std::uint16_t paragraph(std::size_t loaded) const;
    const CombinedSegment& combined(std::size_t module, std::size_t segment) const { return segments_[placed_[module][segment]->segment]; }
    std::uint16_t paragraph(std::size_t module, std::size_t segment) const;
    struct Stack {
        std::uint16_t segment = 0, end = 0;
    };
    std::optional<Stack> stack() const;
    const std::map<std::string, Symbol>& symbols() const { return symbols_; }

    const Symbol* symbol(const std::string& name) const;
    // The symbol that an external of a module is.
    const Symbol& external(std::size_t module, std::size_t index) const { return *externals_[module][index]; }

    std::optional<Location> start() const;
    bool is_driver() const { return plan_.format == Format::WindowsDriver; }
    bool is_for_windows_16() const { return plan_.format == Format::Windows || plan_.format == Format::WindowsLibrary; }
    bool is_for_dos() const { return plan_.format == Format::Dos || plan_.format == Format::DosCom || plan_.format == Format::RawBinary; }
    // All of it is one space of 32 bits.
    bool is_flat() const { return plan_.format == Format::Nt || plan_.format == Format::NtLibrary; }
    std::optional<Location> location(const Symbol& symbol) const;                      // none: imported, not defined, or a number
    Location location(std::size_t module, std::size_t segment, std::uint32_t offset) const;
    // One of the variables that no module defined and several may have asked for.
    bool is_common(const Symbol& symbol) const { return symbol.place && symbol.place->module == commons_; }
    // The module of our own with the tables of imports.
    bool is_imports(std::size_t module) const { return module == imports_; }
    // The room for the directory of what is for debuggers: a module of our own with one segment.
    std::optional<std::size_t> debug_directory() const { return debug_directory_; }
    // 0: it was given as an object; otherwise the number of its library, from 1 on.
    std::size_t libraries_searched() const { return libraries_searched_; }              // the first so many, when a debugger is to know them
    std::size_t library_of(std::size_t module) const { return module < source_.size() ? source_[module] : 0; }
    // It was left out, for another module has it as well or because nothing asks for it.
    bool is_left_out(std::size_t module, std::size_t segment) const { return !placed_[module][segment]; }
    bool is_double(std::size_t module, std::size_t segment) const { return doubles_.contains({module, segment}); }
    std::uint32_t stack_size() const { return stack_size_; }
    bool has_stack() const { return has_stack_; }                                      // a module has a segment for it, or its size was said
    std::optional<std::size_t> group(const std::string& name) const;                   // its loaded segment
    // The names nothing defines, with the modules that ask for them.
    std::vector<const Symbol*> undefined() const;

private:
    void link_sections(Libraries& libraries);
    std::string key(const std::string& name) const;
    void define(std::size_t module);
    void define(const Alias& alias);
    Symbol& asked(const std::string& name);
    void ask(std::size_t module);
    void bring(ObjectModule module, std::size_t library, Libraries& libraries);
    void take_wishes_of(std::size_t module);
    void cannot_open(const std::string& library, const Libraries& libraries);
    bool is_looked_for(const Symbol& s) const;
    void say_what_is_not_there() const;
    void take_libraries_of(std::size_t module, Libraries& libraries);
    std::optional<std::size_t> module_with(const std::string& name, const Library& library) const;
    bool take_by_name(Libraries& libraries);
    bool take_wave(std::size_t library, Libraries& libraries);
    void resolve(Libraries& libraries);
    void take_stand_ins();
    void leave_out_unused();
    void make_commons();
    void resolve_in_turn(Libraries& libraries);
    void leave_out_unreached();
    void make_common_section();
    void name_exports();
    bool find_export(PlannedExport& e) const;
    void check_first_functions() const;
    std::string merged_into(const std::string& section) const;
    void make_debug_directory();
    void make_sections();
    void sort_imports(CombinedSegment& segment);
    void find_asked_sections();
    void place_parts(CombinedSegment& segment, std::uint32_t begin);
    void make_imports();
    bool is_imported_from_itself(const Symbol& s) const;
    void take_as_import(ObjectModule& module, const Library& library);
    void check_import_pieces() const;
    void make_own_addresses();
    void combine();
    void combine(std::size_t module, std::size_t segment);
    bool has_dos_order() const;
    // Where a combined segment stands among the others.
    struct Rank {
        std::size_t class_at = 0, segment_at = 0;
        int dos = 0;
        std::size_t first_of_class = 0;
        bool is_behind_first = false;
        auto operator<=>(const Rank&) const = default;
    };
    using Ranked = std::pair<Rank, std::size_t>;        // ... and its number
    void put_in_order();
    void gather_sections(std::vector<Ranked>& segments) const;
    void load();
    void load_for_dos();
    void name_ends_of_data();

    Plan plan_;
    Say say_;
    struct NotThere {
        std::string file;
        std::size_t before;     // the libraries that are searched before it
    };
    std::vector<NotThere> libraries_not_there_;
    std::vector<ObjectModule> modules_;
    std::map<std::string, Symbol> symbols_;             // by key()
    std::set<std::pair<std::size_t, std::size_t>> taken_;                       // library and number: what has been brought; nothing is twice
    std::vector<Symbol*> asked_in_turn_;                // each symbol once, in the order in which they were asked for
    std::vector<std::size_t> source_;                   // of each module: 0 for the objects given, else the number of the library from 1 on
    std::map<std::string, std::string> aliases_;        // by key(): the other name
    std::vector<std::unique_ptr<Symbol>> local_;
    std::vector<std::pair<std::size_t, Symbol*>> asked_sections_;               // a module, and the section of its name that it asks for
    std::vector<std::vector<Symbol*>> externals_;       // by module
    std::vector<CombinedSegment> segments_;
    struct Placed {
        std::size_t segment = 0, part = 0;              // of the combined segments
    };
    std::vector<std::vector<std::optional<Placed>>> placed_;                    // by module and segment
    std::set<std::pair<std::size_t, std::size_t>> left_out_;                    // module and segment
    std::set<std::pair<std::size_t, std::size_t>> doubles_;                     // those of them that another module has as well
    std::optional<std::size_t> imports_;                // as well
    std::size_t libraries_searched_ = 0;
    std::optional<std::size_t> debug_directory_;        // as well
    std::size_t sections_left_out_ = 0;
    std::optional<std::size_t> commons_;                // the module of our own that has them
    std::vector<LoadedSegment> loaded_;
    std::uint32_t stack_size_ = 0, first_address_ = 0;
    bool has_stack_ = false;
};

}  // namespace cb::build::linking
