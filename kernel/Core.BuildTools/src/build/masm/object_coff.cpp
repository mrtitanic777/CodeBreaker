// The object file as Visual C++ for Windows NT has it (COFF): the sections with their relocations, then the names, and for the linker the libraries, the
// exports and the place where the program starts.
#include <algorithm>
#include <map>
#include <optional>
#include <utility>

#include "build/masm/assembler.hpp"

namespace cb::build::own_masm {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kHeaderSize = 20, kSectionSize = 40, kRelocationSize = 10, kNameSize = 18;
constexpr std::uint32_t kCode = 0x60000020, kData = 0xC0000040, kConstants = 0x40000040, kZeros = 0xC0000080, kForTheLinker = 0x00000A00, kSixteenBits = 0x00020000, kManyRelocations = 0x01000000;
constexpr std::uint8_t kExternal = 2, kStatic = 3, kFile = 103, kWeak = 105;
constexpr std::int16_t kNowhere = 0, kNumber = -1, kSource = -2;
constexpr std::uint32_t kLibrarySearch = 2;         // of a name with another in its place: libraries are searched for the name first
constexpr std::uint16_t kFunction = 0x20;

void put(Bytes& to, std::uint32_t number, unsigned size) {
    for (unsigned i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(number >> (8 * i)));
}
void put_text(Bytes& to, std::string_view text) { to.insert(to.end(), text.begin(), text.end()); }

// The table of names, and the long ones that stand behind it.
class Names {
public:
    Bytes table, texts;

    std::uint32_t count() const { return static_cast<std::uint32_t>(table.size()) / kNameSize; }
    std::uint32_t place_of(std::string_view text) {
        const auto at = static_cast<std::uint32_t>(texts.size()) + 4;
        put_text(texts, text);
        texts.push_back(0);
        return at;
    }
    std::uint32_t add(std::string_view name, std::uint32_t value, int section, std::uint16_t type, std::uint8_t storage, std::uint8_t more = 0) {
        const std::uint32_t number = count();
        if (name.size() <= 8) {
            put_text(table, name);
            table.resize(table.size() + 8 - name.size());
        } else {
            put(table, 0, 4);
            put(table, place_of(name), 4);
        }
        put(table, value, 4);
        put(table, static_cast<std::uint32_t>(section), 2);
        put(table, type, 2);
        table.push_back(storage);
        table.push_back(more);
        return number;
    }
};

struct Section {
    std::string name;
    std::uint32_t marks = 0, size = 0, name_number = 0;
    Bytes bytes, relocations;               // (no bytes: all of them are zero when the program starts)
    std::uint32_t relocation_count = 0;
};

// _TEXT, _DATA, _BSS and CONST have names of their own in this format, also with a part behind a "$".
std::string section_name(const std::string& segment, const std::string& written) {
    constexpr std::pair<std::string_view, std::string_view> kNames[] = {{"_text", ".text"}, {"_data", ".data"}, {"_bss", ".bss"}, {"const", ".rdata"}};
    const std::string small = in_small(segment);
    for (const auto& [from, to] : kNames)
        if (small == from || (small.starts_with(from) && small[from.size()] == '$')) return std::string(to) + segment.substr(from.size());
    return written;
}

}  // namespace

std::vector<std::uint8_t> Assembler::coff_file(const std::string& module_name) const {
    std::vector<const Segment*> segments;
    for (const auto& s : segments_)
        if (s->number != 0) segments.push_back(s.get());
    std::ranges::sort(segments, {}, &Segment::number);

    Names names;
    const auto source_records = static_cast<std::uint8_t>((module_name.size() + kNameSize - 1) / kNameSize);
    names.add(".file", 0, kSource, 0, kFile, source_records);
    put_text(names.table, module_name);
    names.table.resize(kNameSize * (1 + std::size_t{source_records}));

    std::vector<Section> sections;
    std::map<const Segment*, int> number_of_section;
    const auto add_section = [&](Section s, std::size_t relocations) {
        s.name_number = names.add(s.name, 0, static_cast<int>(sections.size()) + 1, 0, kStatic, 1);
        put(names.table, s.size, 4);
        put(names.table, static_cast<std::uint32_t>(std::min<std::size_t>(relocations, 0xFFFF)), 2);
        names.table.resize(names.table.size() + kNameSize - 6);
        sections.push_back(std::move(s));
    };
    for (const Segment* s : segments) {
        Section one;
        one.name = section_name(s->name, shown(s->name));
        one.size = s->size;
        const std::string kind = in_small(s->class_name);
        const bool has_values = is_among(s->is_written, true);
        const bool is_constant = s->is_read_only || one.name.starts_with(".rdata");
        one.marks = kind.ends_with("code") ? kCode : is_constant ? kConstants : kind == "bss" && !has_values ? kZeros : kData;
        // (from a byte on; 64 bytes are the most that this format has)
        one.marks |= std::min(s->alignment + 1, 7u) << 20 | (s->is_32 ? 0 : kSixteenBits);
        if (one.marks & 0x80) {
            // (nothing to be written)
        } else {
            one.bytes = s->bytes;
            one.bytes.resize(s->size);
        }
        number_of_section[s] = static_cast<int>(sections.size()) + 1;
        add_section(std::move(one), s->fixups.size());
    }

    // The names of others.
    std::map<const Symbol*, std::uint32_t> number_of_name;
    const auto type_of = [](const Symbol& s) { return s.type != nullptr && s.type->kind == Type::Kind::Code ? kFunction : std::uint16_t{0}; };
    for (const Symbol* s : externals_) {
        if (!s->second.empty() || number_of_name.contains(s)) continue;
        const bool is_common = s->kind == Symbol::Kind::Common;
        number_of_name[s] = names.add(written_name(*s), is_common ? s->count * s->type->size : 0, kNowhere, type_of(*s), kExternal);
    }
    // Those defined here: what others may use, the procedures, and where the program starts.
    const Symbol* const start = entry_ ? entry_->symbol : nullptr;
    const auto add_own = [&](const Symbol& s, std::uint8_t storage) {
        if (number_of_name.contains(&s)) return;
        if (s.kind == Symbol::Kind::Number) number_of_name[&s] = names.add(written_name(s), static_cast<std::uint32_t>(s.value), kNumber, 0, storage);
        else if (s.kind == Symbol::Kind::Label && s.segment != nullptr)
            number_of_name[&s] = names.add(written_name(s), static_cast<std::uint32_t>(s.value), number_of_section.at(s.segment), type_of(s), storage);
    };
    for (const Symbol* s : publics_) add_own(*s, kExternal);
    if (start != nullptr) add_own(*start, kExternal);
    std::vector<const Symbol*> procedures;
    for (const auto& [_, s] : symbols_)
        if (s->is_procedure && s->pass == pass_) procedures.push_back(s.get());
    std::ranges::sort(procedures, {}, [](const Symbol* s) { return std::pair(s->segment != nullptr ? s->segment->number : 0, s->value); });
    for (const Symbol* s : procedures) add_own(*s, kStatic);
    // A name with another one that is taken when nobody has it.
    for (const Symbol* s : externals_) {
        if (s->second.empty()) continue;
        const auto other = symbols_.find(key(s->second));
        if (other != symbols_.end()) add_own(*other->second, kStatic);
        const bool is_known = other != symbols_.end() && number_of_name.contains(other->second.get());
        number_of_name[s] = names.add(written_name(*s), 0, kNowhere, type_of(*s), is_known ? kWeak : kExternal, is_known ? 1 : 0);
        if (!is_known) continue;
        put(names.table, number_of_name[other->second.get()], 4);
        put(names.table, kLibrarySearch, 4);
        names.table.resize(names.table.size() + kNameSize - 8);
    }

    // The places the linker fills in.
    for (const Segment* s : segments) {
        Section& in = sections[static_cast<std::size_t>(number_of_section[s]) - 1];
        std::vector<Fixup> fixups = s->fixups;
        std::ranges::stable_sort(fixups, {}, &Fixup::at);
        for (const Fixup& f : fixups) {
            const bool is_wide = f.kind == Fixup::Kind::Offset32;
            for (unsigned i = 0; i < f.width(); ++i) in.bytes[f.at + i] = static_cast<std::uint8_t>(f.plus >> (8 * i));
            put(in.relocations, f.at, 4);
            put(in.relocations, f.external != nullptr ? number_of_name.at(f.external) : sections[static_cast<std::size_t>(number_of_section.at(f.segment)) - 1].name_number, 4);
            put(in.relocations, is_wide ? (f.is_relative ? 0x14 : 0x06) : f.is_relative ? 0x02 : 0x01, 2);
        }
        in.relocation_count = static_cast<std::uint32_t>(fixups.size());
        if (in.relocation_count >= 0xFFFF) {        // (more than the header can say: the first one has their number)
            Bytes first;
            put(first, ++in.relocation_count, 4);
            first.resize(kRelocationSize);
            in.relocations.insert(in.relocations.begin(), first.begin(), first.end());
            in.marks |= kManyRelocations;
        }
    }

    // What is said to the linker.
    std::string said;
    for (const Symbol* s : exports_) said += "-export:" + written_name(*s) + " ";
    for (const std::string& library : libraries_) said += library.find(' ') != std::string::npos ? "-defaultlib:\"" + library + "\" " : "-defaultlib:" + library + " ";
    if (start != nullptr) {
        const std::string name = written_name(*start);
        said += "-entry:" + (name.starts_with('_') ? name.substr(1) : name) + " ";
    }
    if (!said.empty()) add_section({.name = ".drectve", .marks = kForTheLinker, .size = static_cast<std::uint32_t>(said.size()), .bytes = Bytes(said.begin(), said.end())}, 0);

    Bytes out, headers;
    std::uint32_t at = kHeaderSize + kSectionSize * static_cast<std::uint32_t>(sections.size());
    for (const Section& s : sections) {
        const std::string name = s.name.size() <= 8 ? s.name : "/" + std::to_string(names.place_of(s.name));
        put_text(headers, name);
        headers.resize(headers.size() + 8 - name.size());
        put(headers, 0, 8);
        put(headers, s.size, 4);
        put(headers, s.bytes.empty() ? 0 : at, 4);
        at += static_cast<std::uint32_t>(s.bytes.size());
        put(headers, s.relocations.empty() ? 0 : at, 4);
        at += static_cast<std::uint32_t>(s.relocations.size());
        put(headers, 0, 4);
        put(headers, std::min(s.relocation_count, 0xFFFFu), 2);
        put(headers, 0, 2);
        put(headers, s.marks, 4);
    }
    put(out, 0x14C, 2);
    put(out, static_cast<std::uint32_t>(sections.size()), 2);
    put(out, 0, 4);                         // (no time: the same source gives the same file)
    put(out, at, 4);
    put(out, names.count(), 4);
    put(out, 0, 4);
    const auto add = [&](const Bytes& more) { out.insert(out.end(), more.begin(), more.end()); };
    add(headers);
    for (const Section& s : sections) {
        add(s.bytes);
        add(s.relocations);
    }
    add(names.table);
    put(out, static_cast<std::uint32_t>(names.texts.size()) + 4, 4);
    add(names.texts);
    return out;
}

}  // namespace cb::build::own_masm
