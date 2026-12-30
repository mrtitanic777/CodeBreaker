#include "build/link/export_table.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <string_view>
#include <utility>

#include "build/link/fault.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {

std::vector<ExportEntry> exports_of(const Program& program) {
    const Plan& plan = program.plan();
    std::vector<PlannedExport> all = plan.exports;
    for (const ObjectModule& m : program.modules())
        for (const ExportedName& e : m.exports) {
            if (!plan.takes_object_exports) continue;
            if (std::ranges::any_of(all, [&](const PlannedExport& p) { return p.name == e.name || (p.internal == e.internal && !plan.is_like_link_32); })) continue;
            PlannedExport more;
            static_cast<ExportedName&>(more) = e;
            all.push_back(std::move(more));
        }
    std::vector<ExportEntry> out;
    for (const PlannedExport& e : all) {
        ExportEntry entry{.name = e.has_no_name ? std::string() : e.name, .ordinal = e.ordinal, .passed_on = e.passed_on, .known_as = e.name, .internal = e.internal, .has_own_number = e.ordinal.has_value()};
        entry.is_data = e.is_data;
        entry.is_constant = e.is_constant;
        entry.is_private = e.is_private;
        if (e.passed_on.empty()) {
            const Symbol* const s = program.symbol(e.internal);
            if (s == nullptr || !s->place) throw Fault(fault::kNoExport, std::format("exported symbol {} not found", e.internal));
            const auto at = program.location(*s);
            entry.address = at ? program.loaded()[at->loaded].address + at->offset : s->place->offset;
        }
        out.push_back(std::move(entry));
    }
    number_exports(out, plan.is_like_link_32);
    return out;
}

void number_exports(std::vector<ExportEntry>& entries, bool is_like_link_32) {
    if (is_like_link_32) std::ranges::stable_sort(entries, {}, &ExportEntry::known_as);
    std::map<std::uint16_t, const ExportEntry*> by_ordinal;
    for (const ExportEntry& e : entries)
        if (e.ordinal && !by_ordinal.emplace(*e.ordinal, &e).second) throw Fault(fault::kNotSupported, std::format("two exports have the ordinal {}", *e.ordinal));
    std::uint16_t next = is_like_link_32 && !by_ordinal.empty() ? by_ordinal.begin()->first : std::uint16_t{1};          // (LINK 2.50 goes on from the first one said)
    for (ExportEntry& e : entries) {
        if (e.ordinal) continue;
        while (by_ordinal.contains(next)) ++next;
        e.ordinal = next;
        by_ordinal.emplace(next, &e);
    }
}

Bytes export_table(const std::vector<ExportEntry>& entries, const std::string& library, std::uint32_t address, std::optional<std::uint32_t> time) {
    std::map<std::uint16_t, const ExportEntry*> by_ordinal;
    for (const ExportEntry& e : entries) by_ordinal.emplace(e.ordinal.value_or(0), &e);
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

namespace {

// As LIB 2.50 names it: the name in place of the function's own, with what decorates that.
std::string name_for_programs(const ExportEntry& e) {
    if (e.known_as.find('@') != std::string::npos || e.known_as.starts_with('?')) return e.known_as;
    const std::string_view full = e.passed_on.empty() ? std::string_view(e.internal) : std::string_view();
    std::string out = full.starts_with('?') || full.starts_with('@') ? std::string(full.substr(0, 1)) : "_";
    out += e.known_as;
    if (const std::size_t rest = full.find('@', 1); rest != std::string_view::npos) out += full.substr(rest);
    return out;
}

}  // namespace

std::string export_list(const std::vector<ExportEntry>& entries) {
    std::string out;
    for (const ExportEntry& e : entries) {
        out += std::format("{}\t{}\t{}\t{}\t", e.ordinal.value_or(0), e.known_as, e.passed_on.empty() ? e.internal : e.passed_on, name_for_programs(e));
        for (const auto& [is_so, word] : {std::pair(e.has_own_number, " NUMBER"), {e.name.empty(), " NONAME"}, {e.is_data, " DATA"}, {e.is_constant, " CONSTANT"}, {e.is_private, " PRIVATE"}, {!e.passed_on.empty(), " PASSEDON"}})
            if (is_so) out += word;
        out += '\n';
    }
    return out;
}

}  // namespace cb::build::linking
