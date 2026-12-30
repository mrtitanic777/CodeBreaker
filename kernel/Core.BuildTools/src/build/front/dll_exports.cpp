#include "build/front/dll_exports.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <map>
#include <numeric>
#include <set>
#include <string_view>
#include <utility>

#include "build/front/archive.hpp"
#include "build/front/command_line.hpp"
#include "build/front/object_writer.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;
using O = ObjectWriter;

// Ends with a zero, and at an even place.
Bytes text_bytes(std::string_view s) {
    Bytes out(s.begin(), s.end());
    out.push_back(0);
    if (out.size() % 2 != 0) out.push_back(0);
    return out;
}

// The places of the exports, sorted.
template <typename Less>
std::vector<std::size_t> sorted(const std::vector<Export>& all, Less less) {
    std::vector<std::size_t> out(all.size());
    std::iota(out.begin(), out.end(), std::size_t{0});
    std::ranges::stable_sort(out, [&](std::size_t a, std::size_t b) { return less(all[a], all[b]); });
    return out;
}
// ... as LIB goes through them.
std::vector<std::size_t> by_symbol(const std::vector<Export>& all) {
    return sorted(all, [](const Export& a, const Export& b) { return a.outside < b.outside; });
}
// ... those with a name, as Windows looks for them.
std::vector<std::size_t> by_name(const std::vector<Export>& all) {
    std::vector<std::size_t> out = sorted(all, [](const Export& a, const Export& b) { return a.name < b.name; });
    std::erase_if(out, [&](std::size_t i) { return !all[i].has_name; });
    return out;
}

std::string descriptor_name(const std::string& stem) { return stem + "_IMPORT_DESCRIPTOR"; }
std::string end_of_lists_name(const std::string& stem) { return "\x7F" + stem + "_NULL_THUNK_DATA"; }
constexpr const char* kLastDescriptor = "NULL_IMPORT_DESCRIPTOR";

// The table of imports is put together from the parts of the library's members: .idata$2 the DLL's entry, $3 the end of the entries, $4 and $5 the two
// lists of what is taken, $6 the names.
Bytes descriptor(const std::string& dll, const std::string& stem) {
    O o;
    o.has_program_header();
    const int entry = o.section(".idata$2", Bytes(20), O::kData | O::kNoGap), name = o.section(".idata$6", text_bytes(dll), O::kData | O::kAlign2);
    o.symbol(descriptor_name(stem), entry);
    o.symbol(".idata$2", entry, O::Section, O::kData);
    const int its_name = o.symbol(".idata$6", name, O::Static);
    const int lookup = o.symbol(".idata$4", 0, O::Section, O::kData), addresses = o.symbol(".idata$5", 0, O::Section, O::kData);
    o.symbol(kLastDescriptor, 0);
    o.symbol(end_of_lists_name(stem), 0);
    o.relocate(entry, 12, its_name, O::WithoutBase);
    o.relocate(entry, 0, lookup, O::WithoutBase);
    o.relocate(entry, 16, addresses, O::WithoutBase);
    return o.bytes();
}
Bytes last_descriptor() {
    O o;
    o.symbol(kLastDescriptor, o.section(".idata$3", Bytes(20), O::kData | O::kNoGap));
    return o.bytes();
}
Bytes end_of_lists(const std::string& stem) {
    O o;
    o.symbol(end_of_lists_name(stem), o.section(".idata$5", Bytes(4), O::kData | O::kAlign4));
    o.section(".idata$4", Bytes(4), O::kData | O::kAlign4);
    return o.bytes();
}

// What a debugger is told about the jump to a function: a thunk of its name (CodeView's S_THUNK32 and S_END).
Bytes debug_notes(const std::string& name) {
    constexpr std::uint32_t kSignature = 1, kThunk = 0x0206, kEnd = 0x0006, kEndSize = 2;
    constexpr std::size_t kFixedPart = 24;      // of the record, behind its size
    Bytes out;
    put_number(out, kSignature, 4);
    put_number(out, static_cast<std::uint32_t>(kFixedPart + name.size()), 2);
    put_number(out, kThunk, 2);
    out.resize(out.size() + kFixedPart - 3);
    put_number(out, static_cast<std::uint32_t>(name.size()), 1);
    put_text(out, name);
    put_number(out, kEndSize, 2);
    put_number(out, kEnd, 2);
    return out;
}

// The member for one export; `hint` is its place among the sorted names.
Bytes imported(const Export& e, std::size_t hint, const std::string& stem, bool has_debug_information) {
    constexpr std::uint32_t kIsNumber = 0x80000000;
    const bool has_code = !e.is_data && !e.is_constant;
    O o;
    Bytes entry;
    put_number(entry, e.is_by_number ? kIsNumber | e.number : 0, 4);
    const int code = has_code ? o.section(".text", {0xFF, 0x25, 0, 0, 0, 0}, O::kCode | O::kAlign2 | O::kMayRepeat) : 0;       // jmp [address]
    const int addresses = o.section(".idata$5", entry, O::kData | O::kAlign4 | O::kMayRepeat);
    const int lookup = o.section(".idata$4", entry, O::kData | O::kAlign4 | O::kMayRepeat);
    int name = 0;
    if (!e.is_by_number) {
        Bytes text;
        put_number(text, static_cast<std::uint32_t>(hint), 2);
        const Bytes letters = text_bytes(e.name);
        text.insert(text.end(), letters.begin(), letters.end());
        name = o.section(".idata$6", std::move(text), O::kData | O::kAlign2 | O::kMayRepeat);
    }
    const int notes = has_debug_information && has_code ? o.section(".debug$S", debug_notes(e.name), O::kDebugNotes) : 0;
    if (!e.is_by_number) {          // (first, so that the sections' symbols can count them)
        const int its_place = has_code ? 7 : e.is_constant ? 5 : 4;
        o.relocate(addresses, 0, its_place, O::WithoutBase);
        o.relocate(lookup, 0, its_place, O::WithoutBase);
    }
    if (has_code) o.repeatable(code);
    o.repeatable(addresses);
    o.repeatable(lookup, addresses);
    const int symbol = e.is_data ? 0 : o.symbol(e.outside, has_code ? code : addresses);
    if (!e.is_by_number) o.repeatable(name, addresses);
    o.symbol(descriptor_name(stem), 0);
    const int address = o.symbol("__imp_" + e.outside, addresses);
    if (has_code) o.relocate(code, 2, address, O::Address);
    if (notes != 0) {
        o.relocate(notes, 20, symbol, O::SectionOffset);
        o.relocate(notes, 24, symbol, O::SectionNumber);
    }
    return o.bytes();
}

}  // namespace

void number_exports(std::vector<Export>& exports) {
    std::set<std::uint32_t> taken;
    for (const Export& e : exports)
        if (e.number != 0) taken.insert(e.number);
    std::uint32_t next = taken.empty() ? 1 : *taken.begin();
    for (const std::size_t i : by_symbol(exports)) {
        if (exports[i].number != 0) continue;
        while (taken.contains(next)) ++next;
        exports[i].number = next++;
    }
}

std::vector<std::uint8_t> import_library_of(const DllExports& dll, bool has_debug_information) {
    const std::string stem = base_name(dll.dll);
    std::vector<ArchiveMember> members;
    members.push_back({dll.dll, descriptor(dll.dll, stem), {descriptor_name(stem)}});
    members.push_back({dll.dll, last_descriptor(), {kLastDescriptor}});
    members.push_back({dll.dll, end_of_lists(stem), {end_of_lists_name(stem)}});
    std::vector<std::size_t> hints(dll.all.size()), order = {0, 1, 2}, place(dll.all.size());
    std::size_t next = 0;
    for (const std::size_t i : by_name(dll.all)) hints[i] = next++;
    for (const std::size_t i : by_symbol(dll.all)) {
        const Export& e = dll.all[i];
        if (e.is_private) continue;
        std::vector<std::string> symbols = {"__imp_" + e.outside};
        if (!e.is_data) symbols.push_back(e.outside);
        std::ranges::sort(symbols);
        place[i] = members.size();
        members.push_back({dll.dll, imported(e, hints[i], stem, has_debug_information), std::move(symbols)});
    }
    for (std::size_t i = 0; i < dll.all.size(); ++i)
        if (!dll.all[i].is_private) order.push_back(place[i]);
    return make_archive(members, order);
}

std::vector<std::uint8_t> exports_object_of(const DllExports& dll) {
    constexpr std::uint32_t kDirectory = 40;
    const std::vector<std::size_t> names = by_name(dll.all), all = by_symbol(dll.all);
    std::uint32_t first = 1, last = 0;
    if (!dll.all.empty()) {
        const auto [low, high] = std::ranges::minmax(dll.all, {}, &Export::number);
        first = low.number;
        last = high.number;
    }
    const std::uint32_t count = last + 1 - first, name_count = static_cast<std::uint32_t>(names.size());
    const std::uint32_t functions = kDirectory, name_places = functions + 4 * count, numbers = name_places + 4 * name_count, texts = numbers + 2 * name_count;
    Bytes table(texts);
    const auto set = [&](std::uint32_t at, std::uint32_t v, int size) {
        for (int i = 0; i < size; ++i) table[at + static_cast<std::uint32_t>(i)] = static_cast<std::uint8_t>(v >> (8 * i));
    };
    const auto put = [&](std::string_view text) {
        const auto at = static_cast<std::uint32_t>(table.size());
        put_text(table, text);
        table.push_back(0);
        return at;
    };
    for (const auto& [at, value] : {std::pair{12u, texts}, {16u, first}, {20u, count}, {24u, name_count}, {28u, functions}, {32u, name_places}, {36u, numbers}}) set(at, value, 4);
    put(dll.dll);

    O o;
    struct Fix {
        std::uint32_t at;
        std::string symbol;             // empty: this table
        std::uint32_t place = 0;        // of a text that is passed on, else 0
    };
    std::vector<Fix> fixes;
    for (const std::uint32_t at : {12u, 28u, 32u, 36u}) fixes.push_back({at, ""});
    int passed_on = 0;
    std::uint32_t next_name = name_places;
    std::map<std::size_t, std::uint32_t> rank;
    for (std::uint32_t i = 0; i < name_count; ++i) rank[names[i]] = i;
    for (const std::size_t i : all) {
        const Export& e = dll.all[i];
        const std::uint32_t function = functions + 4 * (e.number - first);
        Fix fix{function, e.inside};
        std::uint32_t name = 0;
        if (e.has_name) name = put(e.name);
        if (e.is_passed_on) fix = {function, std::format("__F@{:03}", passed_on++), put(e.inside)};
        fixes.push_back(std::move(fix));
        if (!e.has_name) continue;
        set(name_places + 4 * rank[i], name, 4);
        set(numbers + 2 * rank[i], e.number - first, 2);
        fixes.push_back({next_name, ""});       // (each of them once, in whatever order)
        next_name += 4;
    }
    const int edata = o.section(".edata", std::move(table), O::kConstants);
    if (!dll.description.empty()) o.section(".rdata", Bytes(dll.description.begin(), dll.description.end()), O::kConstants);
    if (!dll.for_linker.empty()) {
        Bytes notes(dll.for_linker.begin(), dll.for_linker.end());
        notes.push_back(0);
        o.section(".drectve", std::move(notes), O::kLinkerNotes);
    }
    const int itself = o.symbol(".edata", edata, O::Static);
    for (const Fix& f : fixes) o.relocate(edata, f.at, f.symbol.empty() ? itself : o.symbol(f.symbol, f.place != 0 ? edata : 0, O::External, f.place), O::WithoutBase);
    o.symbol(base_name(dll.dll) + "_EXPORTS", edata);
    return o.bytes();
}

}  // namespace cb::build::front
