#include "formats/format_compare.hpp"

#include <algorithm>
#include <format>
#include <functional>

#include "core/error.hpp"
#include "core/text.hpp"
#include "formats/dos.hpp"
#include "formats/le.hpp"
#include "formats/format_compare_kit.hpp"
#include "formats/ne.hpp"
#include "formats/nes.hpp"
#include "formats/pe.hpp"

namespace cb::formats::engine {

bool covered_equal(const Tree& tree) {
    const Bytes out = write(tree, true);
    bool ok = out.size() == tree.source.size();
    walk(tree.root, [&](const std::string&, const Node& n) {
        if (n.kind != Kind::Int && n.kind != Kind::Str && n.kind != Kind::Bytes) return;
        if (n.offset + n.size > out.size() || !std::equal(out.begin() + static_cast<std::ptrdiff_t>(n.offset),
                                                            out.begin() + static_cast<std::ptrdiff_t>(n.offset + n.size),
                                                            tree.source.begin() + static_cast<std::ptrdiff_t>(n.offset)))
            ok = false;
    });
    return ok;
}

namespace {

std::uint64_t u(const Node& n, std::string_view path) { return n.get(path).value; }

// ---- mz ----

void check_mz(Checker& k, Comparison& c, const Tree& t, ByteView data) {
    const auto h = dos::mz_header(data, true);
    const Node& d = t.root;
    k.eq("header.reloc_count", u(d, "header.reloc_count"), h->relocation_count);
    k.eq("header.header_size", u(d, "header.header_size"), h->header_size);
    k.eq("header.min_alloc", u(d, "header.min_alloc"), h->min_alloc);
    k.eq("header.max_alloc", u(d, "header.max_alloc"), h->max_alloc);
    k.eq("header.ss", u(d, "header.ss"), h->ss);
    k.eq("header.sp", u(d, "header.sp"), h->sp);
    k.eq("header.ip", u(d, "header.ip"), h->ip);
    k.eq("header.cs", u(d, "header.cs"), h->cs);
    k.eq("header.reloc_offset", u(d, "header.reloc_offset"), h->relocation_offset);
    const std::int64_t image = d.i("header.image_size");
    const std::uint64_t size = image > static_cast<std::int64_t>(h->header_size)
                                   ? std::min<std::uint64_t>(static_cast<std::uint64_t>(image), data.size())
                                   : data.size();
    k.eq("program size", size, h->size);

    // The relocation table against what the reader's program model lists (a plain, unpacked MZ program only: a packed one
    // lists the unpacked program's relocations).
    dos::Program p;
    try {
        p = dos::read_program(data, "compare", false);
    } catch (const Error&) {
        c.note = "relocations not compared (the reader's program model does not take the file)";
        return;
    }
    if (p.kind != dos::Kind::Mz || p.packer) {
        c.note = "relocations not compared (not a plain MZ program)";
        return;
    }
    const std::uint64_t body = h->header_size < data.size() ? std::min<std::uint64_t>(h->size > h->header_size ? h->size - h->header_size : 0, data.size() - h->header_size) : 0;
    std::vector<std::uint32_t> mine;
    const Node& relocs = d.get("header.relocs");
    for (const Node& r : relocs.children) {
        const std::uint32_t at = static_cast<std::uint32_t>(r.u("segment")) * 16 + static_cast<std::uint32_t>(r.u("offset"));
        if (at + 2 <= body) mine.push_back(dos::kLoadSegment * 16 + at);
    }
    std::sort(mine.begin(), mine.end());
    k.eq("relocation count", mine.size(), p.relocations.size());
    for (std::size_t i = 0; i < std::min(mine.size(), p.relocations.size()); ++i) k.eq(std::format("relocation[{}]", i), mine[i], p.relocations[i]);
}

// ---- ne ----

void check_ne(Checker& k, const Tree& t, ByteView data) {
    const auto module = ne::Module::try_open(data);
    const Node& d = t.root;
    const std::vector<ne::Segment> segments = module->segments();
    const Node& segs = d.get("ne.segments");
    k.eq("segment count (table)", segs.children.size(), segments.size());
    for (std::size_t i = 0; i < std::min(segs.children.size(), segments.size()); ++i) {
        const Node& s = segs.children[i];
        const ne::Segment& r = segments[i];
        const std::string p = std::format("segment[{}].", i);
        k.eq(p + "file_offset", u(s, "file_offset"), r.file_offset);
        k.eq(p + "length", u(s, "byte_length"), r.length);
        k.eq(p + "flags", u(s, "flags"), r.flags);
        k.eq(p + "min_alloc", u(s, "min_alloc") ? u(s, "min_alloc") : 0x10000, r.min_alloc);
    }

    // The entry table: the bundles flattened to numbered entries, as the reader does.
    const std::vector<ne::Entry> entries = module->entries();
    struct Flat {
        std::uint32_t ordinal;
        int kind;
        std::uint64_t segment, flags, offset;
    };
    std::vector<Flat> mine;
    std::uint32_t ordinal = 1;
    for (const Node& b : d.get("ne.entry_table").children) {
        const std::uint64_t count = u(b, "count");
        if (count == 0) break;
        const std::uint64_t kind = u(b, "kind");
        if (kind == 0) {
            for (std::uint64_t i = 0; i < count; ++i) mine.push_back({ordinal++, static_cast<int>(ne::Entry::Kind::Unused), 0, 0, 0});
        } else if (kind == 0xFF) {
            for (const Node& e : b.get("moveable").children)
                mine.push_back({ordinal++, static_cast<int>(ne::Entry::Kind::Moveable), e.u("segment"), e.u("flags"), e.u("offset")});
        } else {
            for (const Node& e : b.get("fixed").children)
                mine.push_back({ordinal++, static_cast<int>(ne::Entry::Kind::Fixed), kind, e.u("flags"), e.u("offset")});
        }
    }
    k.eq("entry count", mine.size(), entries.size());
    for (std::size_t i = 0; i < std::min(mine.size(), entries.size()); ++i) {
        const std::string p = std::format("entry[{}].", i);
        k.eq(p + "ordinal", mine[i].ordinal, entries[i].ordinal);
        k.eq(p + "kind", static_cast<std::uint64_t>(mine[i].kind), static_cast<std::uint64_t>(entries[i].kind));
        k.eq(p + "segment", mine[i].segment, entries[i].segment);
        k.eq(p + "flags", mine[i].flags, entries[i].flags);
        k.eq(p + "offset", mine[i].offset, entries[i].offset);
    }
}

// ---- ines ----

void check_ines(Checker& k, const Tree& t, ByteView data, const nes::Rom& rom) {
    const Node& d = t.root;
    k.eq("nes2", u(d, "header.nes2"), rom.nes2);
    k.eq("mapper", u(d, "header.mapper"), rom.mapper);
    k.eq("submapper", u(d, "header.submapper"), rom.submapper);
    k.eq("mirroring", u(d, "header.mirroring"), static_cast<std::uint64_t>(rom.mirroring));
    k.eq("battery", u(d, "header.battery"), rom.battery);
    k.eq("trainer size", d.find("trainer") ? d.get("trainer").size : 0, rom.trainer.size());
    k.eq("prg size", d.get("prg").size, rom.prg.size());
    k.eq("chr size", d.get("chr").size, rom.chr.size());
    k.eq("extra size", d.get("extra").size, rom.extra.size());
    k.eq_bytes("header bytes", data.subspan(0, 16), rom.header);
    k.eq_bytes("prg bytes", data.subspan(d.get("prg").offset, d.get("prg").size), rom.prg);
    k.eq_bytes("chr bytes", data.subspan(d.get("chr").offset, d.get("chr").size), rom.chr);
    k.eq_bytes("extra bytes", data.subspan(d.get("extra").offset, d.get("extra").size), rom.extra);
    if (const Node* tr = d.find("trainer")) k.eq_bytes("trainer bytes", data.subspan(tr->offset, tr->size), rom.trainer);
}

}  // namespace

Comparison compare(const Registry& registry, std::string_view format, ByteView data) {
    Comparison c;
    c.format = std::string(format);
    c.file_size = data.size();
    if (compare_console(c, registry, format, data)) return c;
    Checker k(c);

    std::optional<nes::Rom> rom;
    if (format == "mz") c.reader_accepts = dos::mz_header(data, true).has_value();
    else if (format == "pe") c.reader_accepts = pe::Image::try_parse(data).has_value();
    else if (format == "ne") c.reader_accepts = ne::Module::try_open(data).has_value();
    else if (format == "le") {
        try {
            (void)le::Module::from_buffer(Bytes(data.begin(), data.end()));
            c.reader_accepts = true;
        } catch (const FormatError&) {
        }
    }
    else if (format == "ines") {
        try {
            rom = nes::parse(data);
            c.reader_accepts = true;
        } catch (const FormatError&) {
        }
    } else {
        throw UsageError("compare: no hand-written reader to compare '" + std::string(format) + "' with");
    }

    std::optional<Tree> tree;
    try {
        ReadOptions every_part;   // the tables behind the headers too
        every_part.all_parts = true;
        tree = registry.read(format, data, every_part);
        c.engine_accepts = true;
    } catch (const FormatError& e) {
        c.engine_error = e.what();
    }
    if (!tree) {
        if (c.reader_accepts) c.mismatch_count = 1;   // the reader reads it and the description does not
        return c;
    }
    if (!c.reader_accepts) {
        c.mismatch_count = 1;   // the description reads what the reader refuses
        return c;
    }
    try {
        // The independent reader first (winnt.h's layouts), then the hand-written readers' own logic over the same tree:
        // the relocations of a loaded program, the entry bundles flattened, the tables' forwarders and hints. Those readers
        // read through the same .fmt, so a field they place agrees with itself; the winnt checks are what prove the layout.
        compare_winnt(k, format, *tree, data);
        if (format == "mz") check_mz(k, c, *tree, data);
        else if (format == "pe") compare_pe_tables(k, *tree, data);
        else if (format == "ne") check_ne(k, *tree, data), compare_ne_tables(k, *tree, data);
        else if (format == "le") compare_le_tables(k, *tree, data);
        else check_ines(k, *tree, data, *rom);
    } catch (const Error& e) {   // a path the description should have given: a mismatch
        k.add("(reading the tree)", e.what(), "");
    }
    c.round_trip = equal_bytes(write(*tree), data);
    c.covered_round_trip = covered_equal(*tree);
    c.covered = covered_bytes(*tree);
    return c;
}

}  // namespace cb::formats::engine
