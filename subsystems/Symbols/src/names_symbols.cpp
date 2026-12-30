// cb-unity: alone (file-local helpers named for this module)
// Debug symbols: CodeView records appended to an executable, and Microsoft's .DBG and .SYM files.
#include <algorithm>

#include "core/error.hpp"
#include "core/io.hpp"
#include "core/text.hpp"
#include "symbols/name_data.hpp"

namespace cb::symbols::names {

namespace {

// Where `needle` first occurs in `data` at or after `from`.
std::optional<std::size_t> find_marker(ByteView data, std::string_view needle, std::size_t from) {
    if (from >= data.size()) return std::nullopt;
    const ByteView marker = as_bytes(needle);
    const auto at = std::search(data.begin() + static_cast<std::ptrdiff_t>(from), data.end(), marker.begin(), marker.end());
    return at == data.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(at - data.begin()));
}

// A length-prefixed name at `at`, as text; what is past the end of the data is cut off (a name that runs past the end is read as far as it goes).
std::string pascal_name(ByteView data, std::size_t at) {
    if (at >= data.size()) throw TruncatedError("symbols", at, 1, 0);
    const std::size_t length = data[at];
    const std::size_t from = at + 1;
    const std::size_t to = std::min(data.size(), from + length);
    return text::from_latin1(data.subspan(from, to - from));
}

}  // namespace

std::map<core16::SegOff, std::string> codeview(ByteView data) {
    std::map<core16::SegOff, std::string> out;
    std::optional<std::size_t> found = find_marker(data, "NB09", 0);
    while (found && out.empty()) {
        const std::size_t base = *found;
        try {
            io::ByteReader r(data, "codeview");
            r.seek(base + 4);
            const std::uint64_t directory = base + r.u32();
            r.seek(directory);
            const std::uint64_t head = r.u16(), entry = r.u16(), count = r.u32();
            // the directory's entries: a kind of subsection, the module it is of, where it is (from the marker) and how long it is
            for (std::uint64_t i = 0; i < (12 <= entry && entry <= 32 ? count : 0); ++i) {
                r.seek(directory + head + i * entry);
                const std::uint32_t kind = r.u16();
                r.u16();   // the module
                const std::uint64_t offset = r.u32();
                const std::int64_t size = r.i32();
                if (kind != 0x129 && kind != 0x12A && kind != 0x134) continue;   // public symbols, procedure symbols, global symbols
                std::uint64_t s = base + offset + (kind == 0x134 ? 0 : 16);
                const std::uint64_t end = std::min<std::uint64_t>(base + offset + static_cast<std::uint64_t>(std::max<std::int64_t>(size, 0)), data.size());
                while (s + 4 <= end) {
                    r.seek(s);
                    const std::uint32_t length = r.u16(), record = r.u16();
                    if (length < 2) break;
                    std::optional<std::uint64_t> at;
                    if (record == 0x0203) at = s + 4;   // a public symbol
                    else if (record == 0x0204 || record == 0x0205) at = s + 28;   // a procedure
                    if (at) {
                        r.seek(*at);
                        const std::uint32_t symbol_offset = r.u32(), segment = r.u16();
                        const std::string name = pascal_name(data, static_cast<std::size_t>(*at + (record == 0x0203 ? 8 : 9)));
                        if (!name.empty() && segment) out.try_emplace(core16::SegOff{segment, symbol_offset}, name);   // (the first at a place stays)
                    }
                    s += 2 + length;
                }
            }
        } catch (const FormatError&) {
            out.clear();   // damaged: nothing of this one, and the next marker, if any, is tried
        }
        found = find_marker(data, "NB09", base + 4);
    }
    return out;
}

namespace {

// Where the linker put a place of the image, and where a later reordering of its code (OMAP) moved it.
class Reordering {
public:
    void add(std::uint32_t from, std::uint32_t to) { moves_.emplace_back(from, to); }
    void sort() { std::stable_sort(moves_.begin(), moves_.end(), [](const auto& a, const auto& b) { return a.first < b.first; }); }

    // nullopt: what was there is no longer in the image.
    std::optional<std::uint32_t> place(std::uint32_t rva) const {
        if (moves_.empty()) return rva;
        const auto after = first_after(rva);
        if (after == moves_.begin()) return std::nullopt;
        const auto& [from, to] = *std::prev(after);
        return to == 0 ? std::nullopt : std::optional<std::uint32_t>(to + (rva - from));
    }

    // The pieces [rva, rva + size) is in now.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> spans(std::uint32_t rva, std::uint32_t size) const {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
        if (moves_.empty()) return {{rva, size}};
        const std::uint64_t end = std::uint64_t{rva} + size;
        auto next = first_after(rva);
        for (std::uint64_t at = rva; at < end;) {
            const std::uint64_t stop = next == moves_.end() ? end : std::min<std::uint64_t>(end, next->first);
            if (const auto now = place(static_cast<std::uint32_t>(at)); now && stop > at) {
                const auto length = static_cast<std::uint32_t>(stop - at);
                if (!out.empty() && out.back().first + out.back().second == *now) out.back().second += length;
                else out.emplace_back(*now, length);
            }
            at = stop;
            if (next != moves_.end()) ++next;
        }
        return out;
    }

private:
    std::vector<std::pair<std::uint32_t, std::uint32_t>>::const_iterator first_after(std::uint32_t rva) const {
        return std::upper_bound(moves_.begin(), moves_.end(), rva, [](std::uint32_t at, const auto& move) { return at < move.first; });
    }
    std::vector<std::pair<std::uint32_t, std::uint32_t>> moves_;   // (from, to), by where each piece came from
};

struct CoffName {
    std::string name;
    bool external = false;
};

// The names of a COFF symbol table, by address as linked: of several at one place, one that other files see before a private one.
std::map<std::uint32_t, CoffName> coff_names(ByteView table) {
    io::ByteReader r(table, "COFF symbols");
    const std::uint64_t count = r.u32(), first = r.u32();
    const std::uint64_t strings = first + count * 18;
    if (strings > table.size()) throw TruncatedError("COFF symbols", static_cast<std::size_t>(first), static_cast<std::size_t>(count * 18), table.size());
    std::map<std::uint32_t, CoffName> out;
    for (std::uint64_t i = 0; i < count;) {
        const std::uint64_t at = first + i * 18;
        r.seek(at);
        const std::uint32_t zeroes = r.u32(), offset = r.u32(), value = r.u32();
        const std::int16_t section = r.i16();
        const std::uint16_t type = r.u16();
        const std::uint8_t storage = r.u8(), more = r.u8();
        i += 1 + std::uint64_t{more};
        const bool external = storage == 2, is_private = storage == 3;
        if (section <= 0 || !(external || is_private)) continue;
        if (is_private && type != 0x20 && more != 0) continue;   // (a section's own symbol: .text, PAGE, INIT)
        std::string name;
        if (zeroes == 0) {
            r.seek(strings + offset);
            name = text::from_latin1(r.cstr());
        } else {
            const ByteView in_place = table.subspan(static_cast<std::size_t>(at), 8);
            name = text::from_latin1(in_place.first(static_cast<std::size_t>(std::find(in_place.begin(), in_place.end(), std::uint8_t{0}) - in_place.begin())));
        }
        if (name.empty() || name.front() == '.' || name.front() == '$') continue;   // (the compiler's own labels)
        const auto [there, added] = out.try_emplace(value, CoffName{name, external});
        if (!added && external && !there->second.external) there->second = {std::move(name), true};
    }
    return out;
}

struct LinkedObject {
    std::string name;
    struct Span {
        std::uint32_t segment = 0, offset = 0, size = 0;
    };
    std::vector<Span> spans;
};

// The object files a CodeView block (NB09, NB11) lists, and what each gave to the image.
std::vector<LinkedObject> linked_objects(ByteView block) {
    std::vector<LinkedObject> out;
    io::ByteReader r(block, "CodeView");
    r.seek(4);
    const std::uint64_t directory = r.u32();
    r.seek(directory);
    const std::uint64_t head = r.u16(), entry = r.u16(), count = r.u32();
    if (entry < 12) return out;
    for (std::uint64_t i = 0; i < count; ++i) {
        r.seek(directory + head + i * entry);
        const std::uint32_t kind = r.u16();
        r.u16();   // the module's number
        const std::uint64_t at = r.u32();
        if (kind != 0x120) continue;   // (sstModule)
        r.seek(at + 4);
        const std::uint32_t segments = r.u16();
        r.u16();   // the style
        LinkedObject object;
        for (std::uint32_t s = 0; s < segments; ++s) {
            const std::uint32_t segment = r.u16();
            r.u16();
            const std::uint32_t offset = r.u32(), size = r.u32();
            if (segment != 0 && size != 0) object.spans.push_back({segment, offset, size});
        }
        object.name = pascal_name(block, r.pos());
        if (!object.name.empty() && !object.spans.empty()) out.push_back(std::move(object));
    }
    return out;
}

}  // namespace

std::optional<SeparateDebug> read_dbg(ByteView data) {
    try {
        io::ByteReader r(data, "dbg");
        if (r.u16() != 0x4944) return std::nullopt;   // "DI"
        r.u16();
        SeparateDebug out;
        out.machine = r.u16();
        r.u16();
        out.timestamp = r.u32();
        r.skip(12);   // the checksum, the image's base and size
        const std::uint32_t sections = r.u32(), exported = r.u32(), directory = r.u32();
        std::map<std::uint32_t, std::uint32_t> bases;   // segment number -> rva, as linked
        for (std::uint32_t i = 0; i < sections; ++i) {
            r.seek(48 + std::uint64_t{i} * 40 + 12);
            bases[i + 1] = r.u32();
        }
        ByteView coff, codeview_block;
        Reordering moved;
        for (std::uint32_t i = 0; i < directory / 28; ++i) {
            r.seek(48 + std::uint64_t{sections} * 40 + exported + std::uint64_t{i} * 28 + 12);
            const std::uint32_t type = r.u32(), size = r.u32();
            r.u32();   // where it would be in memory
            r.seek(r.u32());
            const ByteView part = r.bytes(size);
            if (type == 1) coff = part;
            else if (type == 2 && size >= 8 && (text::from_latin1(part.first(4)) == "NB09" || text::from_latin1(part.first(4)) == "NB11")) codeview_block = part;
            else if (type == 8) {   // OMAP: from where the linker put it to where it is
                io::ByteReader pairs(part, "OMAP");
                for (std::uint32_t k = 0; k < size / 8; ++k) {
                    const std::uint32_t from = pairs.u32(), to = pairs.u32();
                    moved.add(from, to);
                }
                moved.sort();
            }
        }
        const std::map<core16::SegOff, std::string> publics = codeview(codeview_block);
        std::map<std::uint32_t, std::string> linked;   // rva as linked -> name
        if (!coff.empty()) {
            std::map<std::string, std::uint32_t> places;
            for (auto& [rva, found] : coff_names(coff)) {
                places.try_emplace(found.name, rva);
                linked.emplace(rva, std::move(found.name));
            }
            // The headers give the sections' places after a reordering, the CodeView block its places before it: what most of the
            // names in both tables agree on is where each section was.
            std::map<std::uint32_t, std::map<std::uint32_t, std::size_t>> votes;
            for (const auto& [at, name] : publics)
                if (const auto found = places.find(name); found != places.end() && found->second >= at.off) ++votes[at.seg][found->second - at.off];
            for (const auto& [segment, counted] : votes)
                bases[segment] = std::max_element(counted.begin(), counted.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
        } else {
            for (const auto& [at, name] : publics)
                if (const auto base = bases.find(at.seg); base != bases.end()) linked.emplace(base->second + at.off, name);
        }
        for (auto& [rva, name] : linked)
            if (const auto now = moved.place(rva)) out.symbols.try_emplace(*now, std::move(name));
        if (!codeview_block.empty()) {
            for (LinkedObject& object : linked_objects(codeview_block)) {
                SeparateDebug::Object placed{std::move(object.name), {}};
                for (const LinkedObject::Span& span : object.spans)
                    if (const auto base = bases.find(span.segment); base != bases.end())
                        for (const auto& piece : moved.spans(base->second + span.offset, span.size)) placed.spans.push_back(piece);
                if (!placed.spans.empty()) out.objects.push_back(std::move(placed));
            }
        }
        return out;
    } catch (const FormatError&) {
        return std::nullopt;
    }
}

std::optional<std::vector<SymSegment>> read_sym(ByteView data) {
    try {
        io::ByteReader r(data, "sym");
        r.seek(10);
        const std::uint32_t count = r.u16();
        std::uint64_t seg = std::uint64_t{r.u16()} * 16;
        std::vector<SymSegment> out;
        for (std::uint32_t k = 0; k < count; ++k) {
            if (seg == 0 || seg + 21 > data.size()) break;
            r.seek(seg);
            const std::uint32_t next = r.u16(), symbol_count = r.u16(), table = r.u16(), number = r.u16();
            r.seek(seg + 14);
            const bool wide = (r.u8() & 1) != 0;   // a 32-bit symbol file: its values are four bytes
            SymSegment segment;
            segment.number = number;
            for (std::uint32_t i = 0; i < symbol_count; ++i) {
                r.seek(seg + table + 2 * std::uint64_t{i});
                const std::uint64_t at = seg + r.u16();
                if (at + 5 > data.size()) break;
                r.seek(at);
                const std::uint32_t value = wide ? r.u32() : r.u16();
                const std::size_t length_at = static_cast<std::size_t>(at + (wide ? 4 : 2));
                segment.symbols[value] = pascal_name(data, length_at);
            }
            out.push_back(std::move(segment));
            if (std::uint64_t{next} * 16 <= seg) break;
            seg = std::uint64_t{next} * 16;
        }
        return out;
    } catch (const FormatError&) {
        return std::nullopt;
    }
}

std::map<std::uint32_t, std::string> sym_objects(ByteView data) {
    std::map<std::uint32_t, std::string> out;
    try {
        io::ByteReader r(data, "sym");
        r.seek(10);
        const std::uint32_t count = r.u16();
        std::uint64_t seg = std::uint64_t{r.u16()} * 16;
        for (std::uint32_t k = 0; k < count; ++k) {
            if (seg == 0 || seg + 21 > data.size()) break;
            r.seek(seg);
            const std::uint32_t next = r.u16();
            r.skip(4);   // the symbol count and the table's place
            const std::uint32_t number = r.u16();
            const std::string name = pascal_name(data, static_cast<std::size_t>(seg + 20));
            if (!name.empty()) out[number] = name;
            if (std::uint64_t{next} * 16 <= seg) break;
            seg = std::uint64_t{next} * 16;
        }
        return out;
    } catch (const FormatError&) {
        return {};
    }
}

}  // namespace cb::symbols::names
