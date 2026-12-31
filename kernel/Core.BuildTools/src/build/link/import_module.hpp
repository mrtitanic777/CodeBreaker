// What a program for Windows NT needs to reach the functions of DLLs, made as a module of the linker's own.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "build/link/object_module.hpp"

namespace cb::build::linking {

inline constexpr std::string_view kAddressOfImport = "__imp_";     // begins the name of the place that has the address of a function of a DLL

// The name under which the program knows it.
inline std::string name_in_program(const ImportedName& i) { return i.kind == ImportedName::Kind::Variable ? std::string(kAddressOfImport) + i.name : i.name; }

struct ImportModule {
    static constexpr std::size_t kJumps = 0, kTables = 1;       // its segments: a jump to each function, and the tables (.idata)
    ObjectModule module;
    // For each function: its jump, and the place where the loader writes its address.
    std::vector<std::uint32_t> jumps, addresses;
};
ImportModule import_module(const std::vector<const ImportedName*>& functions);

// Microsoft's import libraries have ordinary objects instead of records of imports: each brings its pieces of the tables (.idata$4, $5, $6), which only
// the order of LINK puts together.
struct ImportObject {
    ImportedName import;                    // without the DLL
    std::string descriptor;                 // the name that the library's object with the name of the DLL defines
};
std::optional<ImportObject> import_object(const ObjectModule& module);      // none: it is another object
std::optional<std::string> dll_of_descriptor(const ObjectModule& module);
// A piece of such tables.
bool is_import_piece(const ObjectSegment& segment);

}  // namespace cb::build::linking
