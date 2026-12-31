// What a link is asked for, whoever asked: the directives, or the commands `link` and `cl`.
#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "build/link/object_module.hpp"

namespace cb::build::linking {

enum class Format : std::uint8_t { Dos, DosCom, RawBinary, Windows, WindowsLibrary, WindowsDriver, Nt, NtLibrary };

// How the loader is to treat a segment, as far as it was said.
struct SegmentTraits {
    std::optional<bool> is_preloaded, is_moveable, is_discardable, is_shared, is_read_only, is_32, is_io_privileged, is_pageable, is_resident, is_conforming;
    bool operator==(const SegmentTraits&) const = default;

    // What `other` says goes before what was said here.
    void take(const SegmentTraits& other) {
        const auto one = [](std::optional<bool>& mine, const std::optional<bool>& its) {
            if (its) mine = its;
        };
        one(is_preloaded, other.is_preloaded);
        one(is_moveable, other.is_moveable);
        if (other.is_moveable == false) is_discardable.reset();     // (what stays at its place is not thrown away either)
        one(is_discardable, other.is_discardable);
        one(is_shared, other.is_shared);
        one(is_read_only, other.is_read_only);
        one(is_32, other.is_32);
        one(is_io_privileged, other.is_io_privileged);
        one(is_pageable, other.is_pageable);
        one(is_resident, other.is_resident);
        one(is_conforming, other.is_conforming);
    }
};
struct SegmentRule {
    enum class By : std::uint8_t { Type, Class, Name };
    By by = By::Name;
    std::string name;                       // of the segment or the class; `code` or `data`
    SegmentTraits traits;
};

// The classes in the order they are to have, each with the segments that come first in it.
struct ClassOrder {
    std::string name;
    std::vector<std::string> segments;
};

struct PlannedExport : ExportedName {
    bool is_entry_only = false;             // a place in the table of entries, without a name
    std::string passed_on;                  // DLL.NAME: that function of another DLL
};

struct Version {
    std::uint16_t major = 0, minor = 0;
};

struct Plan {
    Format format = Format::Dos;
    std::string output;                     // the program's file
    std::vector<std::string> objects, libraries, library_folders;
    std::vector<std::string> optional_libraries;            // of `libraries`: nothing is said when they are not there
    std::vector<std::string> system_libraries;              // the functions of the system, if they are there: searched behind the others
    std::optional<std::string> map;         // its file; empty: beside the program
    bool keeps_names = false;               // files are named as they were said, without an ending of our own
    std::string resources;                  // a .res file
    std::string stub;                       // the program for DOS in front
    std::string system_name = "Microsoft Windows";      // that our own stub asks for
    bool has_stub = true;
    bool has_full_header = false;           // of a program for DOS: 40h bytes, as newer programs have it
    bool stub_as_it_is = false;             // its header is not touched
    std::string module_name, description;
    std::string start;
    std::vector<std::string> wanted;        // names that are to be there though nothing asks for them
    std::vector<ImportedName> imports;
    std::vector<PlannedExport> exports;
    std::vector<Alias> aliases;

    std::vector<SegmentRule> segment_rules;
    std::vector<ClassOrder> order;
    bool has_dos_order = false;             // code, data, and the data group with BSS and STACK at its end

    std::optional<Version> version;         // of Windows, that the program is for
    std::optional<std::uint32_t> heap_size, heap_commit, stack_commit;
    std::optional<std::uint32_t> base;      // of a program for Windows NT: where it wants to be in memory
    std::uint32_t section_alignment = 0x1000;
    std::uint16_t subsystem = 2;            // its number in the PE file
    std::optional<Version> subsystem_version;
    std::optional<Version> system_version, linker_version;
    std::optional<std::uint32_t> stack_size;
    std::uint32_t alignment = 0;            // of what stands in the file; 0: the smallest that does
    std::uint32_t resource_alignment = 0;
    std::optional<std::uint32_t> packed_code, packed_data;      // segments are put together up to this size

    bool is_quiet = false;
    bool is_case_exact = true;
    bool uses_default_libraries = true;
    bool allows_undefined = false;
    bool allows_two_definitions = true;     // of one name: the first counts
    bool names_first_definition = false;    // the message says which module has the first
    bool has_code_view = false;             // information for debuggers
    bool is_protected_mode_only = false, is_real_mode = false;
    bool has_no_application_type = false;
    bool starts_each_instance = false;      // the start of a DLL runs for each program that uses it
    bool ends_each_instance = false, starts_each_thread = false, ends_each_thread = false;     // (of Windows NT)
    std::uint32_t most_memory = 0xFFFF;     // of a program for DOS, in paragraphs
    std::optional<bool> is_dynamic_driver;  // it may be loaded when Windows runs already; not said: its own block tells it
    bool is_font = false, runs_in_protected_mode = false;       // (programs of Windows 2: `memory`, `font`)
    bool keeps_far_calls = false;
    bool has_upper_case_exports = false;
    bool is_like_link = false;              // details as LINK 5.60 has them, where x86link differs
    bool is_like_link_32 = false;           // objects with sections, and details as LINK 2.50 has them
    std::vector<std::string> libraries_left_out;                // by plain_library_name(): they are not taken though objects ask for them
    std::vector<std::pair<std::string, std::string>> merged_sections;           // the first becomes a part of the second
    std::vector<std::pair<std::string, std::uint32_t>> section_flags;           // of a section with this name
    std::vector<std::string> first_functions;                   // what stands apart under these names is the first of its section
    std::vector<std::string> comments;      // stand behind the header
    std::string export_list;                // a file that names the exports, for the import library
    bool takes_object_exports = true;
    bool has_relocations = true, has_check_sum = false;
    bool uses_extended_dictionaries = true; // (when it is like LINK)
    bool leaves_out_functions = false;      // what nothing refers to
    enum class AutomaticData : std::uint8_t { None, One, Many };       // the data group: one for all, or one for each time the program runs
    std::optional<AutomaticData> automatic_data;
    bool fixes_selectors_only = false;      // a far pointer in the module: the loader gives the selector, the offset stands there
    bool fixes_offsets_by_entry = false;    // as LINK 4 and 5.0: the offsets that an object marks as the loader's, and those of the module's own entries
    std::set<int> disabled;                 // numbers of warnings

    // Where a program for Windows NT is loaded when nothing is in the way.
    std::uint32_t base_address() const { return base.value_or(0x400000); }
};

}  // namespace cb::build::linking
