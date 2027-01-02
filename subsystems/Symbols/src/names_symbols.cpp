// cb-unity: alone (file-local helpers named for this module)
// Debug symbols: CodeView records appended to an executable, and Microsoft's .DBG (with the .PDB beside it) and .SYM files.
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
    bool empty() const { return moves_.empty(); }
    std::uint32_t first() const { return moves_.front().first; }   // where the linker put the first of it
    void sort() {
        std::stable_sort(moves_.begin(), moves_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [from, to] : moves_)
            if (to != 0) begins_.push_back(to);
        std::sort(begins_.begin(), begins_.end());
    }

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
                auto length = static_cast<std::uint32_t>(stop - at);
                // (a whole piece ends where the next begins: the branch at its end may have another size than it had)
                if (next != moves_.end() && stop == next->first) {
                    const auto behind = std::upper_bound(begins_.begin(), begins_.end(), *now);
                    if (behind != begins_.end() && *behind - *now <= length + 16) length = *behind - *now;
                }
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
    std::vector<std::uint32_t> begins_;                              // where each piece is now, ascending
};

struct CoffName {
    std::string name;
    bool external = false;
    bool function = false;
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
        const auto [there, added] = out.try_emplace(value, CoffName{name, external, type == 0x20});
        if (!added && external && !there->second.external) there->second = {std::move(name), true, type == 0x20};
    }
    return out;
}

// The assembly files a COFF symbol table lists (each a `.file` record, and behind it a record for every section it gave something to), the places as linked.
std::vector<SeparateDebug::Object> assembly_files(ByteView table) {
    constexpr std::uint8_t kFile = 103, kStatic = 3;
    io::ByteReader r(table, "COFF symbols");
    const std::uint64_t count = r.u32(), first = r.u32();
    std::vector<SeparateDebug::Object> out;
    bool open = false;   // the file whose records these are is one of assembly
    for (std::uint64_t i = 0; i < count;) {
        const std::uint64_t at = first + i * 18;
        r.seek(at);
        const std::uint8_t lead = r.u8();
        r.seek(at + 8);
        const std::uint32_t value = r.u32();
        const std::int16_t section = r.i16();
        const std::uint16_t type = r.u16();
        const std::uint8_t storage = r.u8(), more = r.u8();
        i += 1 + std::uint64_t{more};
        if (storage == kFile) {
            const ByteView held = r.bytes(std::size_t{18} * more);
            std::string name = text::from_latin1(held.first(static_cast<std::size_t>(std::find(held.begin(), held.end(), std::uint8_t{0}) - held.begin())));
            open = text::lower(name).ends_with(".asm");
            if (open) out.push_back({std::move(name), {}});
        } else if (open && storage == kStatic && type == 0 && more == 1 && section > 0 && lead != '$') {   // (`$$$00001`: a procedure's record of its frame)
            if (const std::uint32_t size = r.u32(); size != 0) out.back().spans.emplace_back(value, size);
        }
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

// What a program database (.PDB, the 2.00 format of Visual C++ 4 to 6) says of a program: its public names and its object files, by segment.
struct ProgramDatabase {
    std::map<core16::SegOff, std::string> publics;
    std::vector<LinkedObject> objects;
    std::vector<std::uint32_t> segment_sizes;   // as linked, from segment 1
};

// The streams of a 2.00 .PDB, each put together from its pages; throws for a file that is not one.
std::vector<Bytes> database_streams(ByteView file) {
    constexpr std::string_view kMagic = "Microsoft C/C++ program database 2.00\r\n\x1AJG";
    if (!text::from_latin1(file.first(std::min(file.size(), kMagic.size()))).starts_with(kMagic)) throw FormatError("PDB", 0, "not a program database of the 2.00 format");
    io::ByteReader r(file, "PDB");
    r.seek(44);
    const std::uint32_t page = r.u32();
    r.skip(4);   // the free page map's page, the number of pages
    const std::uint32_t root_size = r.u32();
    r.skip(4);
    if (page < 512 || page > 65536 || root_size > file.size()) throw FormatError("PDB", 0, "a damaged header");
    const auto gather = [&](io::ByteReader& numbers, std::uint32_t size) {   // `numbers` is at the list of the pages
        if (size > file.size()) throw FormatError("PDB", 0, "a stream longer than the file");
        Bytes out;
        out.reserve(size);
        while (out.size() < size) {
            const std::uint64_t at = std::uint64_t{numbers.u16()} * page;
            const std::size_t take = std::min<std::size_t>(page, size - out.size());
            if (at + take > file.size()) throw TruncatedError("PDB", static_cast<std::size_t>(at), take, file.size());
            const ByteView part = file.subspan(static_cast<std::size_t>(at), take);
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    };
    const Bytes root = gather(r, root_size);
    io::ByteReader list(root, "PDB streams");
    const std::uint32_t count = list.u16();
    list.u16();
    std::vector<std::uint32_t> sizes;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t size = list.u32();
        list.u32();
        sizes.push_back(size == 0xFFFFFFFFu ? 0 : size);   // (a stream taken out)
    }
    std::vector<Bytes> out;
    for (const std::uint32_t size : sizes) out.push_back(gather(list, size));
    return out;
}

// What the database says, or nullopt when it is not the one with `signature`.
std::optional<ProgramDatabase> program_database(ByteView file, std::uint32_t signature) {
    const std::vector<Bytes> streams = database_streams(file);
    if (streams.size() < 4) throw FormatError("PDB", 0, "streams are missing");
    io::ByteReader about(streams[1], "PDB info");
    about.u32();   // the version
    if (about.u32() != signature) return std::nullopt;
    const ByteView debug = streams[3];
    io::ByteReader r(debug, "PDB debug information");
    if (r.u32() != 0xFFFFFFFFu) throw FormatError("PDB", 0, "debug information older than Visual C++ 5's");
    r.seek(20);
    const std::uint32_t records = r.u16();
    r.seek(24);
    const std::uint32_t modules_size = r.u32(), pieces_size = r.u32(), map_size = r.u32();
    constexpr std::uint64_t kHeader = 64;
    ProgramDatabase out;
    if (records >= streams.size()) throw FormatError("PDB", 0, "no stream of names");
    io::ByteReader names(streams[records], "PDB names");
    while (names.pos() + 4 <= streams[records].size()) {
        const std::size_t at = names.pos();
        const std::uint32_t length = names.u16(), kind = names.u16();
        if (length < 2) break;
        if (kind == 0x1009) {   // a public symbol
            names.u32();   // what it is
            const std::uint32_t offset = names.u32(), segment = names.u16();
            std::string name = pascal_name(streams[records], names.pos());
            if (!name.empty() && segment) out.publics.try_emplace(core16::SegOff{segment, offset}, std::move(name));
        }
        names.seek(at + 2 + length);
    }
    for (std::uint64_t at = kHeader; at + 64 < kHeader + modules_size;) {
        r.seek(at + 64);
        LinkedObject object;
        object.name = text::from_latin1(r.cstr());
        r.cstr();   // the library it came out of, or the file again
        at = (r.pos() + 3) / 4 * 4;
        out.objects.push_back(std::move(object));
    }
    r.seek(kHeader + modules_size);
    if (pieces_size >= 4 && r.u32() == 0xF12EBA2Du) {   // what each object gave to the image, in order of place
        for (std::uint32_t i = 0; i < (pieces_size - 4) / 28; ++i) {
            r.seek(kHeader + modules_size + 4 + std::uint64_t{i} * 28);
            const std::uint32_t segment = r.u16();
            r.u16();
            const std::uint32_t offset = r.u32(), size = r.u32();
            r.u32();   // the section's flags
            const std::uint32_t owner = r.u16();
            if (segment == 0 || size == 0 || owner >= out.objects.size()) continue;
            std::vector<LinkedObject::Span>& spans = out.objects[owner].spans;
            if (!spans.empty() && spans.back().segment == segment && spans.back().offset + spans.back().size == offset) spans.back().size += size;
            else spans.push_back({segment, offset, size});
        }
    }
    // ("* Linker *" is what the linker made itself: no object file)
    std::erase_if(out.objects, [](const LinkedObject& o) { return o.name.empty() || o.name.front() == '*' || o.spans.empty(); });
    if (map_size >= 4) {   // the segments: twenty bytes each, the last four the size
        const std::uint64_t map = kHeader + modules_size + pieces_size;
        r.seek(map);
        const std::uint32_t segments = r.u16();
        for (std::uint32_t i = 0; i < segments && 4 + (i + 1) * 20 <= map_size; ++i) {
            r.seek(map + 4 + std::uint64_t{i} * 20 + 16);
            const std::uint32_t size = r.u32();
            if (size == 0xFFFFFFFFu) break;   // (the one for absolute values)
            out.segment_sizes.push_back(size);
        }
    }
    return out;
}

}  // namespace

std::optional<SeparateDebug> read_dbg(ByteView data, ByteView database) {
    try {
        io::ByteReader r(data, "dbg");
        if (r.u16() != 0x4944) return std::nullopt;   // "DI"
        r.u16();
        SeparateDebug out;
        out.machine = r.u16();
        r.u16();
        out.timestamp = r.u32();
        r.skip(12);   // the checksum, the image's base and size
        const std::uint32_t sections = r.u32(), exported = r.u32(), directory = r.u32(), alignment = r.u32();
        std::map<std::uint32_t, std::uint32_t> bases;   // segment number -> rva, as linked
        for (std::uint32_t i = 0; i < sections; ++i) {
            r.seek(48 + std::uint64_t{i} * 40 + 12);
            bases[i + 1] = r.u32();
        }
        ByteView coff, codeview_block;
        std::uint32_t signature = 0;   // the .PDB's
        Reordering moved;
        for (std::uint32_t i = 0; i < directory / 28; ++i) {
            r.seek(48 + std::uint64_t{sections} * 40 + exported + std::uint64_t{i} * 28 + 12);
            const std::uint32_t type = r.u32(), size = r.u32();
            r.u32();   // where it would be in memory
            r.seek(r.u32());
            const ByteView part = r.bytes(size);
            if (type == 1) coff = part;
            else if (type == 2 && size >= 8 && (text::from_latin1(part.first(4)) == "NB09" || text::from_latin1(part.first(4)) == "NB11")) codeview_block = part;
            else if (type == 2 && size > 16 && text::from_latin1(part.first(4)) == "NB10") {   // the names are in a .PDB
                io::ByteReader named(part, "CodeView");
                named.seek(8);
                signature = named.u32();
                named.seek(16);
                out.database = text::from_latin1(named.cstr());
            } else if (type == 8) {   // OMAP: from where the linker put it to where it is
                io::ByteReader pairs(part, "OMAP");
                for (std::uint32_t k = 0; k < size / 8; ++k) {
                    const std::uint32_t from = pairs.u32(), to = pairs.u32();
                    moved.add(from, to);
                }
                moved.sort();
            }
        }
        ProgramDatabase kept;
        if (!out.database.empty() && !database.empty()) {
            try {
                kept = program_database(database, signature).value_or(ProgramDatabase{});
            } catch (const FormatError&) {   // damaged, or a later format: what the .DBG has itself stays
            }
        }
        if (!moved.empty() && !kept.segment_sizes.empty() && alignment != 0) {
            // The names' places are those before the reordering, and the headers give the sections' after it: each section lay behind the one before.
            std::uint64_t at = moved.first() != 0 ? moved.first() : bases[1];
            for (std::size_t i = 0; i < kept.segment_sizes.size() && i < sections; ++i) {
                bases[static_cast<std::uint32_t>(i + 1)] = static_cast<std::uint32_t>(at);
                at = (at + kept.segment_sizes[i] + alignment - 1) / alignment * alignment;
            }
        }
        const std::map<core16::SegOff, std::string> publics = codeview_block.empty() ? std::move(kept.publics) : codeview(codeview_block);
        std::map<std::uint32_t, std::string> linked;   // rva as linked -> name
        if (!coff.empty()) {
            std::map<std::string, std::uint32_t> places;
            for (auto& [rva, found] : coff_names(coff)) {
                places.try_emplace(found.name, rva);
                if (const auto now = moved.place(rva); now && (found.external || found.function)) {
                    if (found.external) out.shared.insert(*now);
                    if (found.function) out.functions.insert(*now);
                }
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
        for (LinkedObject& object : codeview_block.empty() ? std::move(kept.objects) : linked_objects(codeview_block)) {
            SeparateDebug::Object placed{std::move(object.name), {}};
            for (const LinkedObject::Span& span : object.spans)
                if (const auto base = bases.find(span.segment); base != bases.end())
                    for (const auto& piece : moved.spans(base->second + span.offset, span.size)) placed.spans.push_back(piece);
            if (!placed.spans.empty()) out.objects.push_back(std::move(placed));
        }
        if (!coff.empty())
            for (SeparateDebug::Object& file : assembly_files(coff)) {
                SeparateDebug::Object placed{std::move(file.name), {}};
                for (const auto& [rva, size] : file.spans) std::ranges::copy(moved.spans(rva, size), std::back_inserter(placed.spans));
                if (!placed.spans.empty()) out.assembly.push_back(std::move(placed));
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
