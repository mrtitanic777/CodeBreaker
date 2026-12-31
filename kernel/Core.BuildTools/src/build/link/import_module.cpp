#include "build/link/import_module.hpp"

#include <algorithm>
#include <string>

#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint32_t kDescriptorSize = 20, kEntrySize = 4, kJumpSize = 6, kByOrdinal = 0x80000000;

struct Dll {
    std::string name;
    std::vector<std::size_t> functions;         // their numbers in the list of all
};

// The DLL named last comes first. The functions of each: those with a number, again the last first, and then the names in the order of their letters.
std::vector<Dll> by_dll(const std::vector<const ImportedName*>& functions) {
    std::vector<Dll> out;
    for (std::size_t i = 0; i < functions.size(); ++i) {
        auto at = std::ranges::find(out, functions[i]->module, &Dll::name);
        if (at == out.end()) at = out.insert(out.end(), {functions[i]->module, {}});
        at->functions.push_back(i);
    }
    std::ranges::reverse(out);
    for (Dll& d : out) {
        const auto names = std::ranges::stable_partition(d.functions, [&](std::size_t i) { return functions[i]->entry.empty(); });
        std::reverse(d.functions.begin(), names.begin());
        std::ranges::stable_sort(names, {}, [&](std::size_t i) { return functions[i]->entry; });
    }
    return out;
}

const ObjectSegment* piece(const ObjectModule& module, std::string_view name) {
    const auto at = std::ranges::find(module.segments, name, &ObjectSegment::name);
    return at == module.segments.end() ? nullptr : &*at;
}
std::string text_at(ByteView bytes, std::size_t at) {
    const std::string_view text = as_text(bytes).substr(std::min(at, bytes.size()));
    return std::string(text.substr(0, text.find('\0')));
}

// The object with the name of the DLL: KERNEL32_IMPORT_DESCRIPTOR in the libraries of the older librarians, __IMPORT_DESCRIPTOR_KERNEL32 in later ones.
bool is_descriptor(const ExternalName& e) { return e.name.ends_with("_IMPORT_DESCRIPTOR") || e.name.starts_with("__IMPORT_DESCRIPTOR_"); }

}  // namespace

bool is_import_piece(const ObjectSegment& segment) { return segment.name.starts_with(".idata$"); }

std::optional<ImportObject> import_object(const ObjectModule& module) {
    const ObjectSegment* const address = piece(module, ".idata$5");
    const auto place = std::ranges::find_if(module.publics, [](const PublicName& p) { return p.name.starts_with(kAddressOfImport); });
    const auto descriptor = std::ranges::find_if(module.externals, is_descriptor);
    if (address == nullptr || address->bytes.size() < kEntrySize || place == module.publics.end() || descriptor == module.externals.end()) return std::nullopt;
    ImportObject out{.import = {.name = place->name.substr(kAddressOfImport.size())}, .descriptor = descriptor->name};
    const auto own = std::ranges::find(module.publics, out.import.name, &PublicName::name);
    if (own == module.publics.end()) out.import.kind = ImportedName::Kind::Variable;
    else if (own->segment == place->segment) out.import.kind = ImportedName::Kind::Constant;
    if (address->fixups.empty()) {
        out.import.ordinal = static_cast<std::uint16_t>(number_at(address->bytes, 0, 2));
        return out;
    }
    constexpr std::size_t kHint = 2;
    const ObjectSegment* const name = piece(module, ".idata$6");
    if (name == nullptr) return std::nullopt;
    out.import.entry = text_at(name->bytes, kHint);
    return out.import.entry.empty() ? std::nullopt : std::optional(std::move(out));
}

std::optional<std::string> dll_of_descriptor(const ObjectModule& module) {
    const ObjectSegment* const name = piece(module, ".idata$6");
    std::string dll = name == nullptr ? std::string() : text_at(name->bytes, 0);
    return dll.empty() ? std::nullopt : std::optional(std::move(dll));
}

ImportModule import_module(const std::vector<const ImportedName*>& functions) {
    ImportModule out;
    out.jumps.resize(functions.size());
    out.addresses.resize(functions.size());
    out.module.file = out.module.name = "imports";
    out.module.groups.push_back({".idata", {ImportModule::kTables}});
    ObjectSegment jumps{.name = "TRANSFER CODE", .class_name = "CODE", .alignment = 4, .is_32 = true}, tables{.name = ".idata", .class_name = ".idata", .alignment = 4, .is_32 = true};
    const Reference in_tables{Reference::Kind::Segment, ImportModule::kTables};
    const std::vector<Dll> dlls = by_dll(functions);

    // Descriptors, the lists of what is wanted, the lists of addresses (the same until the program is loaded), the names.
    Bytes& t = tables.bytes;
    const auto here = [&] { return static_cast<std::uint32_t>(t.size()); };
    const auto refer = [&](std::uint32_t at, std::uint32_t to) { tables.fixups.push_back({.place = Fixup::Place::FromBase32, .offset = at, .target = in_tables, .frame = std::nullopt, .displacement = to}); };
    t.resize(kDescriptorSize * (dlls.size() + 1));
    std::uint32_t lists_size = 0;
    for (const Dll& d : dlls) lists_size += static_cast<std::uint32_t>(d.functions.size() + 1) * kEntrySize;
    std::uint32_t wanted = here(), given = here() + lists_size;
    t.resize(t.size() + 2 * lists_size);
    std::uint32_t descriptor = 0;
    for (const Dll& d : dlls) {
        constexpr std::uint32_t kName = 12, kAddresses = 16;
        refer(descriptor, wanted);
        refer(descriptor + kName, here());
        refer(descriptor + kAddresses, given);
        append(t, as_bytes(d.name));
        t.push_back(0);
        for (const std::size_t f : d.functions) {
            out.addresses[f] = given;
            wanted += kEntrySize;
            given += kEntrySize;
        }
        wanted += kEntrySize;
        given += kEntrySize;
        descriptor += kDescriptorSize;
    }
    for (const Dll& d : dlls) {
        std::uint32_t hint = 0;
        for (const std::size_t f : d.functions) {
            const std::uint32_t second = out.addresses[f], first = second - lists_size;
            if (functions[f]->entry.empty()) {
                for (const std::uint32_t at : {first, second}) put_at(t, at, kByOrdinal | functions[f]->ordinal, 4);
                continue;
            }
            fill_up_to(t, 2);
            for (const std::uint32_t at : {first, second}) refer(at, here());
            put(t, ++hint, 2);
            append(t, as_bytes(functions[f]->entry));
            t.push_back(0);
        }
    }

    jumps.bytes.resize(kJumpSize * functions.size());
    for (std::size_t f = 0; f < functions.size(); ++f) {        // (the first function has the last jump)
        const auto at = static_cast<std::uint32_t>(kJumpSize * (functions.size() - 1 - f));
        out.jumps[f] = at;
        put_at(jumps.bytes, at, 0x25FF, 2);
        jumps.fixups.push_back({.place = Fixup::Place::Offset32, .offset = at + 2, .target = in_tables, .frame = std::nullopt, .displacement = out.addresses[f]});
    }
    jumps.size = static_cast<std::uint32_t>(jumps.bytes.size());
    tables.size = here();
    out.module.segments.push_back(std::move(jumps));
    out.module.segments.push_back(std::move(tables));
    return out;
}

}  // namespace cb::build::linking
