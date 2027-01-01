// Names of DLLs, and names that are asked for as if they were a DLL's.
#include <algorithm>
#include <format>

#include "build/link/fault.hpp"
#include "build/link/import_module.hpp"
#include "build/link/program.hpp"

namespace cb::build::linking {
using namespace section_flags;

// The object of an import library becomes a name of a DLL, as other libraries have it: the directives' tables of imports are made of those.
void Program::take_as_import(ObjectModule& module, const Library& library) {
    std::optional<ImportObject> found = import_object(module);
    if (!found) return;
    const auto at = library.find(found->descriptor);
    std::optional<std::string> dll = at ? dll_of_descriptor(library.module(*at)) : std::nullopt;
    if (!dll) throw Fault(fault::kBadObject, std::format("{}: the library does not say which DLL has {}", library.name(), found->import.name));
    found->import.module = std::move(*dll);
    ObjectModule as_import;
    as_import.file = std::move(module.file);
    as_import.name = std::move(module.name);
    as_import.is_member = module.is_member;
    as_import.imports.push_back(std::move(found->import));
    module = std::move(as_import);
}

// Pieces of tables that came another way would be in the program, and Windows would not know of them.
void Program::check_import_pieces() const {
    for (const ObjectModule& m : modules_)
        if (std::ranges::any_of(m.segments, is_import_piece))
            throw Fault(fault::kNotSupported, std::format("{}({}): pieces of an import table that belong to no function; an import library is to be named with 'library'", m.file, m.name));
}

// The functions of DLLs get their places in a module of our own: the jump to it, and for __imp_NAME the place with its address.
void Program::make_imports() {
    std::vector<const ImportedName*> all;
    const auto take = [&](const std::vector<ImportedName>& some) {
        for (const ImportedName& i : some)
            if (const Symbol* const s = symbol(name_in_program(i)); s != nullptr && s->import == &i) all.push_back(&i);
    };
    take(plan_.imports);
    for (const ObjectModule& m : modules_) take(m.imports);
    if (all.empty()) return;
    ImportModule made = import_module(all);
    imports_ = modules_.size();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Symbol::Place slot{*imports_, ImportModule::kTables, made.addresses[i]};
        symbols_.at(key(name_in_program(*all[i]))).place = all[i]->kind == ImportedName::Kind::Function ? Symbol::Place{*imports_, ImportModule::kJumps, made.jumps[i]} : slot;
        const auto address = symbols_.find(key(std::string(kAddressOfImport) + all[i]->name));
        if (address != symbols_.end() && address->second.is_missing()) address->second.place = slot;
    }
    modules_.push_back(std::move(made.module));
    externals_.emplace_back();
}

// Somebody asks for the address of the symbol as if it were a DLL's (__declspec(dllimport)), and it is the program's own.
bool Program::is_imported_from_itself(const Symbol& s) const {
    if (!is_flat() || s.import != nullptr || !(s.place || s.may_be_common)) return false;
    const auto at = symbols_.find(key(std::string(kAddressOfImport) + s.name));
    if (at == symbols_.end()) return false;
    const Symbol& address = at->second;
    return address.is_missing() && !address.may_be_common && (address.is_wanted || !address.users.empty());
}

// Those get places with their addresses as well, in a module of our own: at the end of .rdata as LINK 2.50 has them, in the order in which they
// were asked for, or behind the jumps to the functions of DLLs, the first one last.
void Program::make_own_addresses() {
    constexpr std::uint32_t kSize = 4;
    std::vector<Symbol*> addresses;
    ObjectModule own;
    for (Symbol* const address : asked_in_turn_) {
        if (!address->name.starts_with(kAddressOfImport)) continue;
        const Symbol* const s = symbol(address->name.substr(kAddressOfImport.size()));
        if (s == nullptr || !is_imported_from_itself(*s)) continue;
        say_(fault::kOwnSymbolImported, std::format("{} is asked for as an import, and the program has it itself", s->name));
        addresses.push_back(address);
        own.externals.push_back({.name = s->name});
    }
    if (addresses.empty()) return;
    const auto size = static_cast<std::uint32_t>(kSize * addresses.size());
    ObjectSegment places = plan_.is_like_link_32 ? ObjectSegment{.name = ".rdata", .class_name = "DATA", .alignment = kSize, .is_32 = true, .section_flags = kData | kReadable}
                                                 : ObjectSegment{.name = "TRANSFER CODE", .class_name = "CODE", .alignment = 1, .is_32 = true};
    places.size = size;
    places.bytes.resize(size);
    for (std::size_t i = 0; i < addresses.size(); ++i) {
        const auto at = static_cast<std::uint32_t>(kSize * (plan_.is_like_link_32 ? i : addresses.size() - 1 - i));
        places.fixups.push_back({.place = Fixup::Place::Offset32, .offset = at, .target = {Reference::Kind::External, i}, .frame = std::nullopt, .displacement = 0});
        addresses[i]->place = Symbol::Place{modules_.size(), 0, at};
    }
    own.segments.push_back(std::move(places));
    modules_.push_back(std::move(own));
    ask(modules_.size() - 1);
}

}  // namespace cb::build::linking
