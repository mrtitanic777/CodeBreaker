#include "build/front/link_exports.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <format>
#include <map>
#include <utility>

#include "build/front/archive.hpp"
#include "build/front/command_line.hpp"
#include "build/front/object_writer.hpp"

namespace cb::build::front {
namespace {

using Bytes = std::vector<std::uint8_t>;
using O = ObjectWriter;

std::uint32_t number_at(std::string_view bytes, std::size_t at, int size) {
    std::uint32_t v = 0;
    for (int i = 0; i < size && at + static_cast<std::size_t>(i) < bytes.size(); ++i) v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(i)])) << (8 * i);
    return v;
}
// ... that ends with a zero
std::string text_at(std::string_view bytes, std::size_t at) {
    bytes.remove_prefix(std::min(at, bytes.size()));
    return std::string(bytes.substr(0, bytes.find('\0')));
}

// Ends with a zero, and at an even place.
void put_even(Bytes& to, std::string_view text) {
    put_text(to, text);
    to.push_back(0);
    if (to.size() % 2 != 0) to.push_back(0);
}

// An object file's parts, as far as a .exp file has them.
class ObjectReader {
public:
    struct Part {
        std::string name;
        std::string_view bytes;
        std::size_t relocations = 0, count = 0;     // where they are in the file, and how many
    };

    explicit ObjectReader(std::string_view file) : file_(file) {
        constexpr std::uint32_t kMachine = 0x14C;
        if (number_at(file, 0, 2) != kMachine) return;
        symbols_ = number_at(file, 8, 4);
        texts_ = symbols_ + kSymbol * number_at(file, 12, 4);
        const std::size_t first = 20 + number_at(file, 16, 2), count = number_at(file, 2, 2);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t at = first + 40 * i, begin = std::min<std::size_t>(number_at(file, at + 20, 4), file.size());
            parts_.push_back({text_at(file.substr(0, std::min(at + 8, file.size())), at), file.substr(begin, number_at(file, at + 16, 4)), number_at(file, at + 24, 4), number_at(file, at + 32, 2)});
        }
    }
    const Part* part(std::string_view name) const {
        const auto at = std::ranges::find(parts_, name, &Part::name);
        return at == parts_.end() ? nullptr : &*at;
    }
    struct Symbol {
        std::string name;
        std::uint32_t value = 0, section = 0;
    };
    // The one that a relocation names.
    Symbol symbol(std::size_t relocation) const {
        const std::size_t at = symbols_ + kSymbol * number_at(file_, relocation + 4, 4);
        const bool is_long = number_at(file_, at, 4) == 0;
        return {is_long ? text_at(file_, texts_ + number_at(file_, at + 4, 4)) : text_at(file_.substr(0, std::min(at + 8, file_.size())), at), number_at(file_, at + 8, 4), number_at(file_, at + 12, 2)};
    }

private:
    static constexpr std::size_t kSymbol = 18;
    std::string_view file_;
    std::vector<Part> parts_;
    std::size_t symbols_ = 0, texts_ = 0;
};

}  // namespace

std::vector<Export> listed_exports(std::string_view list) {
    std::vector<Export> out;
    while (!list.empty()) {
        std::string_view line = list.substr(0, list.find('\n'));
        list.remove_prefix(std::min(line.size() + 1, list.size()));
        std::vector<std::string_view> parts;
        for (bool is_more = true; is_more;) {
            const std::size_t end = line.find('\t');
            parts.push_back(line.substr(0, end));
            is_more = end != std::string_view::npos;
            if (is_more) line.remove_prefix(end + 1);
        }
        constexpr std::size_t kParts = 5;
        if (parts.size() != kParts) continue;
        Export e;
        std::from_chars(parts[0].data(), parts[0].data() + parts[0].size(), e.number);
        e.name = parts[1];
        e.inside = parts[2];
        e.outside = parts[3];
        const auto has = [&](std::string_view word) { return parts[4].find(word) != std::string_view::npos; };
        e.is_by_number = has("NUMBER");
        e.has_name = !has("NONAME");
        e.is_data = has("DATA");
        e.is_constant = has("CONSTANT");
        e.is_private = has("PRIVATE");
        e.is_passed_on = has("PASSEDON");
        out.push_back(std::move(e));
    }
    return out;
}

std::optional<DllExports> read_exports_object(std::string_view bytes) {
    constexpr std::size_t kDirectory = 40;
    const ObjectReader object(bytes);
    const ObjectReader::Part* const table = object.part(".edata");
    if (table == nullptr || table->bytes.size() < kDirectory) return std::nullopt;
    const std::string_view t = table->bytes;
    DllExports out;
    out.dll = text_at(t, number_at(t, 12, 4));
    if (const auto* const description = object.part(".rdata")) out.description = description->bytes;
    if (const auto* const notes = object.part(".drectve")) out.for_linker = text_at(notes->bytes, 0);

    const std::uint32_t first = number_at(t, 16, 4);
    const std::size_t count = std::min<std::size_t>(number_at(t, 20, 4), t.size() / 4), names = std::min<std::size_t>(number_at(t, 24, 4), t.size() / 4);
    const std::size_t functions = number_at(t, 28, 4), name_places = number_at(t, 32, 4), numbers = number_at(t, 36, 4);
    std::map<std::size_t, std::string> name_of;
    for (std::size_t i = 0; i < names; ++i) name_of[number_at(t, numbers + 2 * i, 2)] = text_at(t, number_at(t, name_places + 4 * i, 4));
    std::map<std::size_t, ObjectReader::Symbol> symbols;
    for (std::size_t i = 0; i < table->count; ++i) {
        constexpr std::size_t kRelocation = 10;
        const std::size_t at = table->relocations + kRelocation * i, place = number_at(bytes, at, 4);
        if (place >= functions && place < functions + 4 * count) symbols[(place - functions) / 4] = object.symbol(at);
    }
    for (const auto& [i, symbol] : symbols) {
        Export e;
        e.number = first + static_cast<std::uint32_t>(i);
        const auto name = name_of.find(i);
        e.has_name = name != name_of.end();
        e.is_passed_on = symbol.section != 0;           // (it is a text in this table)
        e.inside = e.is_passed_on ? text_at(t, symbol.value) : symbol.name;
        e.name = e.has_name ? name->second : e.inside;
        out.all.push_back(std::move(e));
    }
    return out;
}

bool exports_something(std::string_view object) {
    const ObjectReader reader(object);
    const ObjectReader::Part* const notes = reader.part(".drectve");
    return notes != nullptr && lower_case(notes->bytes).find("export:") != std::string::npos;
}

std::string entry_of_object(std::string_view object) {
    const ObjectReader reader(object);
    const ObjectReader::Part* const notes = reader.part(".drectve");
    if (notes == nullptr) return {};
    constexpr std::string_view kEntry = "entry:";
    const std::string all = lower_case(notes->bytes);
    for (std::size_t at = 0; (at = all.find(kEntry, at)) != std::string::npos; at += kEntry.size()) {
        const bool is_option = at != 0 && (all[at - 1] == '-' || all[at - 1] == '/') && (at == 1 || all[at - 2] == ' ');
        if (!is_option) continue;
        const std::string_view rest = notes->bytes.substr(at + kEntry.size());
        return std::string(rest.substr(0, rest.find_first_of(std::string_view(" \0", 2))));
    }
    return {};
}

std::string export_directive(const Export& e) {
    std::string out = std::format("export '{}'", e.name);
    if (e.number != 0) out += std::format(".{}", e.number);
    if (!e.inside.empty()) out += "='" + e.inside + "'";
    for (const auto& [is_so, word] : {std::pair{!e.has_name, " noname"}, {e.is_data, " data"}, {e.is_constant, " constant"}, {e.is_private, " private"}})
        if (is_so) out += word;
    return out;
}

std::vector<std::uint8_t> import_library_of_4(const DllExports& dll) {
    const std::string stem = base_name(dll.dll), its_entry = "__IMPORT_DESCRIPTOR_" + stem, end_of_lists = "\x7F" + stem + "_NULL_THUNK_DATA";
    constexpr const char* kLastEntry = "__NULL_IMPORT_DESCRIPTOR";
    std::vector<ArchiveMember> members;
    {
        O o;
        Bytes name_bytes;
        put_even(name_bytes, dll.dll);
        const int entry = o.section(".idata$2", Bytes(20), O::kData | O::kAlign4), name = o.section(".idata$6", std::move(name_bytes), O::kData | O::kAlign2);
        o.symbol(its_entry, entry);
        const int its_name = o.symbol(".idata$6", name, O::Static), lookup = o.symbol(".idata$4", 0, O::Section), addresses = o.symbol(".idata$5", 0, O::Section);
        o.symbol(kLastEntry, 0);
        o.symbol(end_of_lists, 0);
        o.relocate(entry, 12, its_name, O::WithoutBase);
        o.relocate(entry, 0, lookup, O::WithoutBase);
        o.relocate(entry, 16, addresses, O::WithoutBase);
        members.push_back({dll.dll, o.bytes(), {its_entry}});
    }
    {
        O o;
        o.symbol(kLastEntry, o.section(".idata$3", Bytes(20), O::kData | O::kAlign4));
        members.push_back({dll.dll, o.bytes(), {kLastEntry}});
    }
    {
        O o;
        o.symbol(end_of_lists, o.section(".idata$5", Bytes(4), O::kData | O::kAlign4));
        o.section(".idata$4", Bytes(4), O::kData | O::kAlign4);
        members.push_back({dll.dll, o.bytes(), {end_of_lists}});
    }
    for (const Export& e : dll.all) {
        if (e.is_private) continue;
        constexpr std::uint32_t kIsNumber = 0x80000000;
        const bool has_code = !e.is_data && !e.is_constant;
        const std::string address_name = "__imp_" + e.outside;
        O o;
        const int code = has_code ? o.section(".text", {0xFF, 0x25, 0, 0, 0, 0}, O::kCode | O::kAlign2) : 0;       // jmp [address]
        Bytes place;
        put_number(place, e.is_by_number ? kIsNumber | e.number : 0, 4);
        const int addresses = o.section(".idata$5", place, O::kData | O::kAlign4), lookup = o.section(".idata$4", place, O::kData | O::kAlign4);
        if (!e.is_data) o.symbol(e.outside, has_code ? code : addresses);
        const int address = o.symbol(address_name, addresses), entry = o.symbol(its_entry, 0);
        if (has_code) o.relocate(code, 2, address, O::Address);
        o.relocate(o.section(".idata$7", Bytes(4), O::kData | O::kAlign4), 0, entry, O::WithoutBase);
        if (!e.is_by_number) {
            Bytes text(2);              // (the place among the names is not known here)
            put_even(text, e.name);
            const int its_name = o.symbol(".idata$6", o.section(".idata$6", std::move(text), O::kData | O::kAlign2), O::Static);
            o.relocate(addresses, 0, its_name, O::WithoutBase);
            o.relocate(lookup, 0, its_name, O::WithoutBase);
        }
        std::vector<std::string> names = {address_name};
        if (!e.is_data) names.push_back(e.outside);
        members.push_back({dll.dll, o.bytes(), std::move(names)});
    }
    return members.size() == 3 ? std::vector<std::uint8_t>() : make_archive(members);
}

}  // namespace cb::build::front
