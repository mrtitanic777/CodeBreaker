// decompile/describe_ne.cpp -- describe16: a 16-bit Windows module to the decompiler (see describe.hpp).
// cb-unity: alone

#include "core/env.hpp"
#include "core/fs.hpp"
#include "decompile/describe_internal.hpp"

namespace cb::decompile::describe {

using namespace detail;
using formats::ne::Entry;
using formats::ne::Segment;

namespace {

constexpr std::string_view kReader = "describe16";

std::filesystem::path native_path(const std::filesystem::path& p) {
    return std::filesystem::absolute(p).lexically_normal().make_preferred();
}

// KERNEL's exports that are plain numbers, the same in every protected-mode Windows (by ordinal, and by name): a huge
// pointer's selector step
std::optional<std::int64_t> kernel_constant(std::string_view name) {
    if (name == "KERNEL_113" || name == "__AHSHIFT") return 3;
    if (name == "KERNEL_114" || name == "__AHINCR") return 8;
    return std::nullopt;
}
// the import's name without its module: KERNEL_n stays whole
std::string bare_name(std::string_view name) {
    const std::string up = text::upper(name);
    if (up.starts_with("KERNEL_")) return up;
    const std::size_t k = up.rfind('.');
    return k == std::string::npos ? up : up.substr(k + 1);
}

void put16(Bytes& img, std::int64_t off, std::int64_t v) {
    if (v < 0 || v > 0xFFFF) throw FormatError(kReader, static_cast<std::uint64_t>(off), "a relocated word does not fit 16 bits");
    img[static_cast<std::size_t>(off)] = static_cast<std::uint8_t>(v & 0xFF);
    img[static_cast<std::size_t>(off) + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
}

std::map<std::uint32_t, Entry> entry_table(const formats::ne::Module& m) {
    std::map<std::uint32_t, Entry> entries;
    for (const Entry& e : m.entries())
        if (e.kind != Entry::Kind::Unused) entries[e.ordinal] = e;
    return entries;
}

// The names of the module's resident and non-resident tables without the first of each (the module's own name and its
// description), in that order.
std::vector<formats::ne::Name> exported_names(const formats::ne::Module& m) {
    std::vector<formats::ne::Name> all;
    const std::vector<formats::ne::Name> resident = m.resident_names(), nonresident = m.nonresident_names();
    if (resident.size() > 1) all.insert(all.end(), resident.begin() + 1, resident.end());
    if (nonresident.size() > 1) all.insert(all.end(), nonresident.begin() + 1, nonresident.end());
    return all;
}

// KERNEL's DOS3Call, by its number.
constexpr std::uint32_t kDos3Call = 102;

// The made-up numbers imports get that are used for their selector or offset, the best first. One that the program's code has as a number of
// its own would be written as the import there (TAPI compares with D000h, and "less than D001h" became "less than KERNEL.621's offset"), so a
// number counts as used when it, or one beside it, is in the code anywhere. They are four apart: "up to this one" is "less than the next".
std::vector<Va> numbers_not_used(const std::vector<Segment>& segs, ByteView file) {
    std::vector<std::uint32_t> times(0x10000);
    for (const Segment& s : segs) {
        if (s.is_data() || s.file_offset == 0 || s.file_offset >= file.size()) continue;
        const ByteView code = file.subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
        for (std::size_t i = 0; i + 1 < code.size(); ++i) ++times[code[i] | code[i + 1] << 8];
    }
    std::vector<Va> out;
    for (Va n = kImportSelector; n < kExternSelector; n += 4) out.push_back(n);
    for (Va n = 0x9000; n < kImportSelector; n += 4) out.push_back(n);
    const auto used = [&](Va n) { return times[static_cast<std::size_t>(n - 1)] + times[static_cast<std::size_t>(n)] + times[static_cast<std::size_t>(n + 1)]; };
    std::ranges::stable_sort(out, {}, used);
    return out;
}

}  // namespace

std::map<Va, std::string> decorated_names(const formats::ne::Module& m) {
    std::map<Va, std::string> out;
    const std::map<std::uint32_t, Entry> entries = entry_table(m);
    for (const formats::ne::Name& nm : exported_names(m)) {
        const auto e = entries.find(nm.ordinal);
        if (e != entries.end() && !text::is_identifier(nm.name)) out.try_emplace(address(e->second.segment, e->second.offset), nm.name);
    }
    return out;
}

std::map<std::string, std::string> import_names16(const formats::ne::Module& m, Knowledge& knowledge) {
    const std::vector<std::string> refs = m.module_refs();
    std::map<std::string, std::optional<std::string>> got;   // the first ask of each symbol stands
    for (const Segment& s : segments_read(m)) {
        for (const formats::ne::Relocation& r : m.relocations(s)) {
            const auto* by_number = std::get_if<formats::ne::ImportOrdinalRef>(&r.target);
            if (by_number && 0 < by_number->module && by_number->module <= refs.size()) {
                const std::string& mod = refs[by_number->module - 1];
                const std::string symbol = text::sanitize_identifier(mod + "_" + std::to_string(by_number->ordinal));
                if (!got.contains(symbol)) got[symbol] = knowledge.export_name(mod, by_number->ordinal);
            }
        }
    }
    std::map<std::string, std::string> out;
    for (const auto& [symbol, name] : got)
        if (name && !name->empty()) out[symbol] = *name;
    return out;
}

void relocate_far_pointers(NeDescription& d, const formats::ne::Module& m, std::int64_t seg) {
    const auto bytes = d.segment_bytes.find(seg);
    if (bytes == d.segment_bytes.end()) return;
    Bytes img = bytes->second;
    const std::int64_t len = static_cast<std::int64_t>(img.size());
    std::optional<std::map<std::uint32_t, Entry>> entries;
    for (const Segment& s : segments_read(m)) {
        if (s.index != seg) continue;
        for (const formats::ne::Relocation& r : m.relocations(s)) {
            if (r.source != 2 && r.source != 3) continue;   // (a segment alone, its offset in the file already; a whole far pointer)
            const bool whole = r.source == 3;
            Va tsel = kExternSelector, toff = 0;
            if (const auto* in = std::get_if<formats::ne::InternalRef>(&r.target)) {
                Va tseg = in->segment;
                toff = in->entry;
                if (in->segment == 0xFF) {   // by entry-table ordinal
                    if (!entries) entries = entry_table(m);
                    const auto e = entries->find(in->entry);
                    if (e == entries->end()) continue;
                    tseg = e->second.segment;
                    toff = e->second.offset;
                }
                tsel = selector(tseg);
            }
            std::int64_t off = r.offset;
            for (std::int64_t hops = 0; off != 0xFFFF && off + (whole ? 3 : 1) < len && hops < 0x10000; ++hops) {   // (one target's places are a chain)
                const std::int64_t next = word_at(img, off);
                if (whole) put16(img, off, (toff + (r.additive() ? next : 0)) & 0xFFFF);
                put16(img, whole ? off + 2 : off, tsel);
                if (r.additive()) break;
                off = next;
            }
        }
    }
    d.images[seg] = std::move(img);
}

// Write the description (and the relocated image it points at).
NeDescription describe16(const formats::ne::Module& m, const std::filesystem::path& outdir, Knowledge& knowledge, const Policy& policy) {
    const std::vector<Segment> segs = segments_read(m);
    const std::map<std::uint32_t, Entry> entries = entry_table(m);
    const std::vector<std::string> refs = m.module_refs();
    const ByteView file = m.data();
    std::map<std::int64_t, Bytes> images;
    for (const Segment& s : segs) {
        Bytes data;
        if (s.file_offset != 0 && s.file_offset < file.size()) {   // (cut to the file, as the segment reads elsewhere)
            const ByteView part = file.subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
            data.assign(part.begin(), part.end());
        }
        const std::int64_t size = std::max<std::int64_t>(static_cast<std::int64_t>(data.size()), std::min<std::int64_t>(s.min_alloc, 0x10000));
        data.resize(static_cast<std::size_t>(size), 0);
        images[s.index] = std::move(data);
    }
    std::map<std::string, Va> imports;   // name -> stand-in address
    std::vector<std::string> order;
    auto extern_address = [&](const std::string& name) {
        if (!imports.contains(name)) {
            imports[name] = (kExternSelector << 16) + 16 * static_cast<Va>(order.size());
            order.push_back(name);
        }
        return imports[name];
    };
    // (import name, its selector or its offset) -> a made-up value of its own: a far pointer to an import stored as two words needs both
    // (SUWIN's 9:0396 keeps DefDlgProc's address so, and with one value for the two the segment went into both)
    std::map<std::string, std::pair<std::string, std::string>> named_imports;
    std::map<std::pair<std::string, SelectorUse>, Va> import_values;
    std::vector<std::pair<std::int64_t, std::int64_t>> dos_calls;   // the calls of DOS3Call: segment, offset
    std::vector<Va> unused;
    auto import_value = [&](const std::string& name, SelectorUse use) {
        const auto [at, fresh] = import_values.try_emplace({name, use}, 0);
        if (fresh) {
            if (unused.empty()) unused = numbers_not_used(segs, file);
            at->second = unused.at((import_values.size() - 1) % unused.size());
        }
        return at->second;
    };

    for (const Segment& s : segs) {
        Bytes& img = images[s.index];
        for (const formats::ne::Relocation& r : m.relocations(s)) {
            Va tsel, toff;
            std::string nm;
            bool is_import = false;
            if (const auto* internal = std::get_if<formats::ne::InternalRef>(&r.target)) {
                Va tseg;
                if (internal->segment == 0xFF) {   // by entry-table ordinal
                    const auto e = entries.find(internal->entry);
                    if (e == entries.end()) continue;
                    tseg = e->second.segment;
                    toff = e->second.offset;
                } else {
                    tseg = internal->segment;
                    toff = internal->entry;
                }
                tsel = selector(tseg);
            } else if (const auto* by_number = std::get_if<formats::ne::ImportOrdinalRef>(&r.target)) {
                const std::string mod = (0 < by_number->module && by_number->module <= refs.size()) ? refs[by_number->module - 1] : "?";
                nm = mod + "_" + std::to_string(by_number->ordinal);
                const Va a = extern_address(text::sanitize_identifier(nm));
                tsel = a >> 16;
                toff = a & 0xFFFF;
                is_import = true;
            } else if (const auto* by_name = std::get_if<formats::ne::ImportNameRef>(&r.target)) {
                nm = m.imported_name(by_name->name_offset);
                if (0 < by_name->module && by_name->module <= refs.size()) named_imports.try_emplace(text::sanitize_identifier(nm), refs[by_name->module - 1], nm);
                const Va a = extern_address(text::sanitize_identifier(nm));
                tsel = a >> 16;
                toff = a & 0xFFFF;
                is_import = true;
            } else {
                continue;   // floating-point emulator fixups
            }
            const auto* ordinal = std::get_if<formats::ne::ImportOrdinalRef>(&r.target);
            const bool is_dos = ordinal && ordinal->ordinal == kDos3Call && nm == std::format("KERNEL_{}", kDos3Call) && !s.is_data() && !r.additive();
            const std::string nid = is_import ? text::sanitize_identifier(nm) : std::string();
            // Where the same target is needed in several places the file chains them: each place holds the offset of the next,
            // ending at 0xFFFF. An "additive" record is one place.
            std::int64_t off = r.offset, hops = 0;
            const std::int64_t len = static_cast<std::int64_t>(img.size());
            while (off != 0xFFFF && off + 1 < len && hops < 0x10000) {
                const std::int64_t nxt = word_at(img, off);
                const int src = r.source;
                const std::int64_t add = r.additive() ? nxt : 0;
                if (src == 3 && off + 3 < len) {   // far pointer: offset, selector
                    put16(img, off, (toff + add) & 0xFFFF);
                    put16(img, off + 2, tsel);
                    if (is_dos && off > 0) dos_calls.emplace_back(s.index, off - 1);
                } else if (src == 2) {   // selector only
                    // an imported selector is a segment of its own: what is read through it is told apart, and named by its
                    // import (not one shared made-up selector)
                    Va sel;
                    if (is_import) {
                        sel = import_value(nid, SelectorUse::Segment);
                    } else {
                        sel = tsel;
                    }
                    put16(img, off, sel);
                } else if (src == 0 && is_import && kernel_constant(bare_name(nm))) {
                    // the same number in one byte: `mov cl, __AHSHIFT` (SETUPX's decompressor finds where a buffer over 64K ends with it)
                    img[static_cast<std::size_t>(off)] = static_cast<std::uint8_t>((*kernel_constant(bare_name(nm)) + add) & 0xFF);
                } else if (src == 5 && is_import && kernel_constant(bare_name(nm))) {
                    // a number that is the same in every protected-mode Windows (__AHSHIFT 3, __AHINCR 8: a huge pointer's step):
                    // the number itself -- a made-up one would be folded into the arithmetic as if it were the value
                    put16(img, off, (*kernel_constant(bare_name(nm)) + add) & 0xFFFF);
                } else if (src == 5 && is_import) {
                    // an import's offset alone: a value KERNEL exports (__0040H, __WINFLAGS ...), which the loader writes in. A value
                    // of its own, so it is told apart
                    put16(img, off, (import_value(nid, SelectorUse::Offset) + add) & 0xFFFF);
                } else if (src == 5) {   // offset only
                    put16(img, off, (toff + add) & 0xFFFF);
                } else if (src == 0) {   // low byte
                    img[static_cast<std::size_t>(off)] = static_cast<std::uint8_t>((toff + add) & 0xFF);
                }
                if (r.additive()) break;
                off = nxt;
                ++hops;
            }
        }
    }

    // (a function framed by Windows 1.x's helper is read as the frame the helper makes: describe.hpp, frame_helper_calls_as_enter)
    for (const Segment& s : segs) {
        if (s.is_data()) continue;
        if (const auto img = images.find(s.index); img != images.end()) frame_helper_calls_as_enter(img->second);
    }
    // (DOS3Call is `int 21h` by another door)
    for (const auto& [segment, at] : dos_calls) dos_call_as_interrupt(images.at(segment), at);
    // (a stack probe's call likewise: the room it makes)
    std::map<std::uint16_t, std::int64_t> code_behind;   // selector -> segment
    for (const Segment& s : segs)
        if (!s.is_data()) code_behind[static_cast<std::uint16_t>(selector(s.index))] = s.index;
    const auto code_of = [&](std::uint16_t sel) {
        const auto s = code_behind.find(sel);
        const auto img = s == code_behind.end() ? images.end() : images.find(s->second);
        return img == images.end() ? ByteView{} : ByteView(img->second);
    };
    for (const auto& [sel, index] : code_behind)
        if (const auto img = images.find(index); img != images.end()) stack_probe_calls_as_sub(img->second, code_of);
    const std::filesystem::path blob = native_path(outdir / "describe.bin");
    std::vector<std::string> lines;
    lines.push_back("arch\t" + std::string(kArchNe));
    Bytes blob_bytes;
    for (const Segment& s : segs) {
        const Bytes& img = images[s.index];
        if (img.empty()) continue;
        lines.push_back(std::format("bytes\t{}\t{}\t{}\t{}", hx(address(s.index, 0)), blob.string(), hx(static_cast<Va>(blob_bytes.size())), hx(static_cast<Va>(img.size()))));
        append(blob_bytes, img);
    }
    fs::write_file(blob, blob_bytes);
    const std::int64_t data_seg = m.header().autodata_segment;
    if (data_seg) lines.push_back("reg\tDS\t" + hx(selector(data_seg)));
    std::map<SegOff, std::string> exported;   // lookup only
    for (const formats::ne::Name& nm : exported_names(m)) {
        const auto e = entries.find(nm.ordinal);
        if (e != entries.end() && text::is_identifier(nm.name)) exported.try_emplace(SegOff{e->second.segment, e->second.offset}, nm.name);
    }
    NeDescription d;
    d.library = (m.header().flags & 0x8000) != 0;
    d.policy = policy;
    std::vector<std::tuple<Va, std::string, Distance>> funcs;
    // A far call whose offset the linker wrote and whose selector the loader fills in (a fix-up of the selector word alone)
    // calls a far function: `call far seg:off` in the relocated code.
    std::map<Va, std::int64_t> code_sel;
    for (const Segment& s : segs)
        if (!s.is_data()) code_sel[selector(s.index)] = s.index;
    for (const Segment& s : segs) {
        if (s.is_data()) continue;
        const Bytes& img = images[s.index];
        for (std::size_t i = 0; i + 4 < img.size(); ++i) {
            if (img[i] != 0x9A) continue;
            const std::int64_t o = word_at(img, static_cast<std::int64_t>(i) + 1), sl = word_at(img, static_cast<std::int64_t>(i) + 3);
            if (const auto cs = code_sel.find(sl); cs != code_sel.end())
                d.far_called.insert(SegOff{static_cast<std::uint32_t>(cs->second), static_cast<std::uint32_t>(o)});
        }
    }
    for (const auto& [place, found] : find_functions(m)) {   // (ascending: segment, then offset)
        const Distance dist = d.far_called.contains(place) ? Distance::Far : found;
        const Va va = address(place.seg, place.off);
        const auto ex = exported.find(place);
        std::string nm = ex != exported.end() ? ex->second : std::string();
        if (nm.empty() || imports.contains(nm)) nm = std::format("sub_{}_{}", place.seg, hex_upper(place.off, 4));
        d.names[va] = nm;
        d.where_map[va] = place;
        funcs.emplace_back(va, nm, dist);
    }
    d.imports = order;
    d.named_imports = std::move(named_imports);
    d.import_names = import_names16(m, knowledge);   // symbol -> the import's real name
    for (const auto& [symbol, name] : d.import_names)  // ... and how the SDK declares it
        if (std::optional<Declared> declared = knowledge.declared16(name)) d.import_declared.emplace(symbol, std::move(*declared));
    {
        Knowledge* k = &knowledge;   // (it outlives the description: the lane's)
        auto names = std::make_shared<const std::map<std::string, std::string>>(d.import_names);
        d.constant_of = [k, names](const std::string& symbol, std::size_t index, std::size_t count, std::int64_t value) -> std::optional<std::string> {
            const auto name = names->find(symbol);
            return name == names->end() ? std::nullopt : k->constant16(name->second, index, count, value);
        };
        d.constant_value = [k](std::string_view name) { return k->constant_value(name); };
        d.result_of = [k](std::string_view function, std::int64_t value) { return k->result_constant16(function, value); };
    }
    for (const auto& [import, value] : import_values) d.selector_imports[value] = {import.first, import.second};   // made-up value -> what it is
    for (const Segment& s : segs)
        if (!s.is_data()) d.code[s.index] = s.length;   // segment -> bytes of code
    d.images = images;                                    // segment -> its bytes, relocated
    d.data_segment = data_seg;
    // (as the loader has them: the stored bytes, then zeros to the size it allocates -- a function's last instruction can end in
    // them: `retf 4` stored as CA 04, its 00 not stored)
    for (const Segment& s : segs) {
        if (!s.is_data() && s.file_offset != 0 && s.file_offset < file.size()) {
            const std::int64_t alloc = std::min<std::int64_t>(s.min_alloc ? s.min_alloc : 0x10000, 0x10000);
            const ByteView part = file.subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
            Bytes b(part.begin(), part.end());
            b.resize(b.size() + static_cast<std::size_t>(std::max<std::int64_t>(0, alloc - static_cast<std::int64_t>(s.length))), 0);
            d.segment_bytes[s.index] = std::move(b);
        }
    }
    for (const auto& [symbol, at] : imports)
        if (const auto declared = d.import_declared.find(symbol); declared != d.import_declared.end() && returns_long16(declared->second.returns)) d.long_imports.insert(at);
    if (policy.caller_results) {   // (one the SDK does not declare, as its callers use it)
        std::set<std::string> read;
        callers_read_dx(d, nullptr, &read);
        for (const std::string& symbol : read)
            if (!d.import_declared.contains(symbol)) {
                d.long_undeclared.insert(symbol);
                d.long_imports.insert(imports.at(symbol));
            }
    }
    for (const auto& [place, name] : exported)
        if (returns_long16(knowledge.export_returns16(name))) d.declared_long.insert(place);
    d.results = results(d);
    {
        std::set<SegOff> outside;
        for (const auto& [place, name] : exported) outside.insert(place);
        for (const formats::ne::Entry& e : m.entries())   // (by number alone, too)
            if (e.kind != formats::ne::Entry::Kind::Unused && (e.flags & 1)) outside.insert(SegOff{e.segment, e.offset});
        std::map<SegOff, SegOff> fixed;
        for (const Segment& s : segs)
            for (const formats::ne::InternalPlace& p : m.internal_places(s))
                fixed[SegOff{static_cast<std::uint32_t>(s.index), p.site}] = SegOff{p.segment, p.offset};
        for (const SegOff& place : unread_dx(d, outside, fixed)) {
            d.results[address(place.seg, place.off)] = 2;
            d.unread.insert(address(place.seg, place.off));
        }
        if (policy.caller_results)
            for (const Va va : byte_results(d)) d.results[va] = 1;
    }
    std::map<std::int64_t, std::vector<std::int64_t>> starts16;
    for (const auto& [va, nm, dist] : funcs) {
        const SegOff w = d.where_map.at(va);
        starts16[w.seg].push_back(w.off);
    }
    for (const auto& [va, nm, dist] : funcs) {
        const SegOff w = d.where_map.at(va);
        std::optional<std::int64_t> later;
        for (std::int64_t o : starts16[w.seg])
            if (o > w.off && (!later || o < *later)) later = o;
        if (dist == Distance::Near && !exported.contains(w) && policy.inline_helpers && register_helper(d.loaded(w.seg), w.off, later)) {
            d.inlined.insert(va);
            lines.push_back(std::format("F\t{}\t{}\t-1\tinline", hx(va), nm));
            continue;
        }
        lines.push_back(model_line(d, va, nm, dist));
    }
    std::map<std::string, std::int64_t> by_calls;
    const auto import_bytes = [&](const std::string& name) -> std::optional<std::int64_t> {   // (one imported by name is asked for as `VERX.GETFILEVERSIONINFO`)
        if (const auto told = by_calls.find(name); told != by_calls.end()) return told->second;
        const auto named = d.named_imports.find(name);
        return knowledge.win16_argument_bytes(named != d.named_imports.end() ? named->second.first + "." + named->second.second : name);
    };
    d.caller_cleaned = caller_cleaned_imports(d, import_bytes);
    // An import whose module does not show what it takes -- KRNL386's entries to 32-bit code, `mov cx, n / jmp 41F8` -- takes what the calls here push for
    // it, where most say the same. USER calls KERNEL.485 with three words, and without their number the C gave none: the stack was six bytes off after it.
    // A function of its own whose return is not seen (one that goes on through a table) is told the same way.
    if (policy.call_overrides) {
        std::map<std::string, std::vector<std::int64_t>> said;
        call_overrides(d, import_bytes, &said);
        for (auto& [nm, sizes] : said) {
            std::sort(sizes.begin(), sizes.end());
            const std::int64_t middle = sizes[sizes.size() / 2];   // (what more than half say is the middle one)
            if (std::count(sizes.begin(), sizes.end(), middle) * 2 > static_cast<std::ptrdiff_t>(sizes.size())) by_calls[nm] = middle;
        }
        for (std::string& l : lines) {
            const auto f = text::split(l, '\t');
            if (f.size() < 5 || f[0] != "F" || f[3] != "-1" || !f[4].starts_with("__stdcall16")) continue;
            const auto told = by_calls.find(std::string(f[1]));
            if (told == by_calls.end() || told->second == 0) continue;
            const std::size_t at = f[0].size() + f[1].size() + f[2].size() + 3;
            l.replace(at, 2, std::to_string(told->second));
        }
    }
    if (policy.call_overrides)
        for (std::string& l : call_overrides(d, import_bytes)) lines.push_back(std::move(l));
    for (std::string& l : jump_tables(d)) lines.push_back(std::move(l));
    // (each return that is a jump -- jump_by_return -- is a call through the address pushed, followed by a return: the
    // decompiler's CALL_RETURN flow override, `R <address>`)
    for (Va va : return_jumps(d)) lines.push_back("R\t" + hx(va));
    // (`U <address> <name>`: what the function leaves in DX no caller reads; for the build, the decompiler has its result)
    for (Va va : d.unread)
        if (const auto name = d.names.find(va); name != d.names.end()) lines.push_back("U\t" + hx(va) + "\t" + name->second);
    for (const std::string& nm : order) {   // Windows API: far, and the callee removes its arguments --
        const std::optional<std::int64_t> size = import_bytes(nm);   // how many bytes is read from the module that exports it
        lines.push_back(std::format("X\t{}\t{}\t{}\t{}", hx(imports.at(nm)), nm, size ? *size : -1,
                                    d.caller_cleaned.contains(nm) ? "__cdecl16far" : "__stdcall16far"));   // (or its caller does)
        // Four bytes returned, where the SDK says so: left to the analysis each call was guessed for itself, and NETDI's 46:0000 lost the
        // segment of what GlobalLock returned
        if (const auto declared = d.import_declared.find(nm); declared != d.import_declared.end() && returns_long16(declared->second.returns)) lines.back() += "\t4";
        else if (d.long_undeclared.contains(nm)) lines.back() += "\t4";
    }
    d.lines = std::move(lines);
    d.forget_instructions();
    d.write(outdir / "description.txt");
    if (const auto keep = env::get("CB_DESCRIBE_KEEP")) {   // (the description kept, for decompiler.exe on one function of it: --at)
        fs::make_dirs(fs::from_text(*keep));
        fs::write_text(fs::from_text(*keep) / "description.txt", fs::read_text(d.path));
        for (const auto& f : std::filesystem::directory_iterator(outdir))
            if (f.path().extension() == ".bin") std::filesystem::copy_file(f.path(), fs::from_text(*keep) / f.path().filename(), std::filesystem::copy_options::overwrite_existing);
    }
    return d;
}

bool returns_long16(std::string_view type) {
    if (const std::size_t pointer = type.find('*'); pointer != std::string_view::npos)   // (far, but for those that say `near`: LocalLock's, one word)
        return text::lower(type.substr(0, pointer)).find("near") == std::string::npos;
    if (type.starts_with("LP") || type.ends_with("PROC")) return true;   // (what a Windows function returns is far)
    return eq_any(type, {"LONG", "DWORD", "ULONG", "LRESULT", "COLORREF", "HHOOK", "long", "unsigned long"});
}

}  // namespace cb::decompile::describe
