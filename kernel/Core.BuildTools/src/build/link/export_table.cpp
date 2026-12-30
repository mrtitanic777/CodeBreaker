#include "build/link/export_table.hpp"

#include <algorithm>
#include <format>
#include <map>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {

Bytes export_table(std::vector<ExportEntry> entries, const std::string& library, std::uint32_t address, std::optional<std::uint32_t> time) {
    if (time) std::ranges::stable_sort(entries, {}, &ExportEntry::name);
    std::map<std::uint16_t, const ExportEntry*> by_ordinal;
    for (const ExportEntry& e : entries)
        if (e.ordinal && !by_ordinal.emplace(*e.ordinal, &e).second) throw Fault(fault::kNotSupported, std::format("two exports have the ordinal {}", *e.ordinal));
    std::uint16_t next = time && !by_ordinal.empty() ? by_ordinal.begin()->first : std::uint16_t{1};          // (LINK 2.50 goes on from the first one said)
    for (ExportEntry& e : entries) {
        if (e.ordinal) continue;
        while (by_ordinal.contains(next)) ++next;
        e.ordinal = next;
        by_ordinal.emplace(next, &e);
    }
    std::vector<const ExportEntry*> named;
    for (const ExportEntry& e : entries)
        if (!e.name.empty()) named.push_back(&e);
    std::ranges::stable_sort(named, {}, [](const ExportEntry* e) { return e->name; });
    const std::uint32_t first = by_ordinal.empty() ? 1 : by_ordinal.begin()->first, count = by_ordinal.empty() ? 0 : by_ordinal.rbegin()->first - first + 1;

    constexpr std::uint32_t kHead = 40, kTimeField = 4, kNameField = 12, kFunctionsField = 28, kNamesField = 32, kOrdinalsField = 36;
    Bytes out(kNameField + 4);
    put(out, first, 4);
    put(out, count, 4);
    put(out, static_cast<std::uint32_t>(named.size()), 4);
    out.resize(kHead);
    const auto begins = [&](std::size_t field) { put_at(out, field, address + static_cast<std::uint32_t>(out.size()), 4); };
    const auto put_library = [&] {
        begins(kNameField);
        append(out, as_bytes(library));
        out.push_back(0);
    };
    if (time) {
        put_at(out, kTimeField, *time, 4);
    } else {
        put_library();
        fill_up_to(out, 4);
    }
    begins(kFunctionsField);
    const std::size_t functions = out.size();
    out.resize(functions + 4 * count);
    for (const auto& [ordinal, e] : by_ordinal) put_at(out, functions + 4 * (ordinal - first), e->address, 4);
    begins(kNamesField);
    const std::size_t names = out.size();
    out.resize(names + 4 * named.size());
    begins(kOrdinalsField);
    for (const ExportEntry* const e : named) put(out, *e->ordinal - first, 2);
    if (time) put_library();
    for (std::size_t i = 0; i < named.size(); ++i) {
        begins(names + 4 * i);
        append(out, as_bytes(named[i]->name));
        out.push_back(0);
    }
    for (const auto& [ordinal, e] : by_ordinal) {
        if (e->passed_on.empty()) continue;
        begins(functions + 4 * (ordinal - first));
        append(out, as_bytes(e->passed_on));
        out.push_back(0);
    }
    return out;
}

}  // namespace cb::build::linking
