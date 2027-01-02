#include "verify/gate16/isolated16.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <mutex>
#include <set>

#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "decompile/describe.hpp"
#include "formats/ne.hpp"
#include "jobs/pool.hpp"
#include "verify/gate16/handed16.hpp"
#include "verify/gate16/high_half16.hpp"
#include "verify/gate16/imports16.hpp"
#include "verify/gate16/pointer_calls16.hpp"

namespace cb::verify::gate16 {

namespace {

namespace w16 = emulate::windows16;
namespace stdfs = std::filesystem;
using lanes::Vector16;

using Places = std::map<std::pair<std::uint32_t, std::uint32_t>, std::string>;   // (segment, offset) -> the module's function there

constexpr std::uint32_t kMostWritten = 8;   // the bytes of one write that are recorded: a double's
constexpr std::uint32_t kImports = 0xFFFF;   // the segment of Places the imports' own addresses are under

// The module's own function a far pointer (offset, selector) names, if it names one -- or the import (NETDI's 36:03D4 hands VCPOPEN the address of
// SETUPX's 213, which each build's loader puts elsewhere).
std::optional<std::string> iso_place(std::int64_t offset, std::int64_t selector, const Places& places) {
    if (selector == w16::kImportSelector) {
        const auto import = places.find({kImports, static_cast<std::uint32_t>(offset)});
        return import != places.end() ? std::optional<std::string>(import->second) : std::nullopt;
    }
    const std::int64_t segment = (selector >> 3) - static_cast<std::int64_t>(w16::kModuleSlot) + 1;
    if (places.empty() || segment < 1 || offset < 0) return std::nullopt;
    // (a selector as the loader gives it, its low bits 0: the number 969h after a 0 is not "segment 2's first function" -- SUWIN's 6:74A2, whose
    // pointers' offsets are such numbers, and another function starts the rebuild's segment)
    if ((selector & 7) != 0) return std::nullopt;
    const auto it = places.find({static_cast<std::uint32_t>(segment), static_cast<std::uint32_t>(offset)});
    return it != places.end() ? std::optional<std::string>(it->second) : std::nullopt;
}

// An argument word as what it is, where two builds legitimately differ in its bits.
std::string iso_word(std::int64_t w, const w16::EntryRegisters& entry, std::optional<std::int64_t> next, const Places& places) {
    if (!places.empty() && next) {
        // (the offset half of a far pointer to one of the module's own functions -- a timer's or an enumeration's callback -- is that function: it sits
        // elsewhere in a rebuild. USER's SetCaretBlinkTime passes 13:0D65 in the original, 13:04B6 in the build: the same one)
        if (const std::optional<std::string> function = iso_place(w, *next, places)) return "&" + *function;
    }
    if (w == entry.ds) return "DS";
    if (w == entry.ss) return "SS";
    if ((next && *next == entry.ss) || (0xE000 <= w && w < 0xFFF0)) return "stack";   // a place in the stack (frames differ)
    return std::format("{:x}", w);
}

std::string iso_hex(ByteView bytes) {
    std::string s;
    for (std::uint8_t b : bytes) s += std::format("{:02x}", b);
    return s;
}

std::string iso_list(const std::vector<std::string>& items, std::size_t from) {
    std::vector<std::string> part;
    for (std::size_t i = from; i < items.size() && i < from + 2; ++i) part.push_back(items[i]);
    return "[" + text::join(part, ", ") + "]";
}

std::string iso_result_text(GatePrint::ResultKind kind, std::int64_t value) {
    switch (kind) {
    case GatePrint::ResultKind::Absent: return "none";
    case GatePrint::ResultKind::Number: return std::format("{:x}", value);
    case GatePrint::ResultKind::DataSelector: return "DS";
    case GatePrint::ResultKind::NoResult: return "no result";
    case GatePrint::ResultKind::Byte: return std::format("byte {:x}", value);
    }
    return "?";
}

// The same fingerprints of an input the original and the rebuild made: equal where they agree.
// Whether a run reached what lies at the very end of a segment and what lies at its start: a record there goes on at the segment's first byte, piece by
// piece, each within the segment.
bool iso_goes_round(const w16::Trace16& t) {
    std::set<std::uint64_t> ends, starts;
    const auto look = [&](const auto& accesses) {
        for (const auto& a : accesses) {
            const std::uint64_t at = a.addr;
            if ((at & 0xFFFF) + a.size == 0x10000) ends.insert(at >> 16);
            if ((at & 0xFFFF) == 0) starts.insert(at >> 16);
        }
    };
    look(t.observed.mem_reads);
    look(t.observed.mem_writes);
    return std::any_of(ends.begin(), ends.end(), [&](std::uint64_t segment) { return starts.contains(segment); });
}

// Whether a run read one of these bytes of its data segment by itself, as the characters of a text are read.
bool iso_reads_as_text(const w16::Trace16* t, const std::set<std::uint32_t>& bytes) {
    if (t == nullptr || !t->layout.data_base) return false;
    const std::uint64_t base = *t->layout.data_base;
    return std::any_of(t->observed.mem_reads.begin(), t->observed.mem_reads.end(), [&](const auto& read) {
        return read.size == 1 && read.addr >= base && read.addr < base + 0x10000 && bytes.contains(static_cast<std::uint32_t>(read.addr - base));
    });
}

// What a run did until it first read or wrote the byte at `place` of its data segment: the calls it had made, the bytes of that segment it had read, and what it had
// written anywhere but in its stack. nullopt where it never came there, or its record was full before.
struct IsoUntil {
    std::size_t calls = 0;
    std::set<std::uint64_t> read;
    std::map<std::uint64_t, std::uint8_t> written;
    bool operator==(const IsoUntil&) const = default;
};

std::optional<IsoUntil> iso_until(const w16::Trace16* t, std::int64_t place) {
    if (t == nullptr || !t->layout.data_base) return std::nullopt;
    const std::uint64_t base = *t->layout.data_base, at = base + static_cast<std::uint64_t>(place);
    std::optional<std::uint64_t> first;
    const auto look = [&](const auto& accesses) {
        for (const auto& access : accesses)
            if (access.addr <= at && at < access.addr + access.size && (!first || access.n < *first)) first = access.n;
    };
    look(t->observed.mem_reads);
    look(t->observed.mem_writes);
    if (!first) return std::nullopt;
    IsoUntil out;
    const auto before = [&](const auto& call) { return call.n < static_cast<std::int64_t>(*first); };
    out.calls = static_cast<std::size_t>(std::count_if(t->calls_out.begin(), t->calls_out.end(), before) + std::count_if(t->imports_hit.begin(), t->imports_hit.end(), before));
    for (const auto& read : t->observed.mem_reads)
        if (read.n < *first && base <= read.addr && read.addr < base + 0x10000)
            for (std::uint64_t i = 0; i < read.size; ++i) out.read.insert(read.addr + i);
    for (const auto& write : t->observed.mem_writes)
        if (write.n < *first && (write.addr < w16::kStackBase || write.addr >= w16::kStackBase + 0x10000ull))
            for (std::uint64_t i = 0; i < write.size; ++i) out.written[write.addr + i] = static_cast<std::uint8_t>(write.value >> (8 * i));
    return out;
}

bool iso_same_input(const Vector16& a, const Vector16& b) {
    if (a.args != b.args || a.stub_ret != b.stub_ret || a.vary != b.vary || a.registers != b.registers || a.answers != b.answers || a.mem.size() != b.mem.size()) return false;
    for (std::size_t i = 0; i < a.mem.size(); ++i) {
        if (a.mem[i].data != b.mem[i].data) return false;
        const auto* la = std::get_if<std::uint32_t>(&a.mem[i].where);
        const auto* lb = std::get_if<std::uint32_t>(&b.mem[i].where);
        if ((la == nullptr) != (lb == nullptr)) return false;
        if (la != nullptr ? *la != *lb : std::get<w16::DataOffset>(a.mem[i].where).offset != std::get<w16::DataOffset>(b.mem[i].where).offset) return false;
    }
    return true;
}

}  // namespace

// ---- tables ----------------------------------------------------------------------------------------------------------------------------------

knowledge::Value IsolatedTables::to_value() const {
    using KV = knowledge::Value;
    KV::Map f, p;
    for (const auto& [name, fn] : funcs) f.insert_or_assign(name, KV(KV::List{KV(fn.removes), KV(fn.far), KV(fn.byte)}));
    for (const auto& [name, at] : place) p.insert_or_assign(name, KV(KV::List{KV(static_cast<std::int64_t>(at.seg)), KV(static_cast<std::int64_t>(at.off))}));
    KV::List w;
    for (const std::string& n : wide) w.emplace_back(n);
    KV::Map out{{"funcs", KV(std::move(f))}, {"wide", KV(std::move(w))}, {"place", KV(std::move(p))}};
    for (const auto& [key, names] : {std::pair{"declared_wide", &declared_wide}, {"wide_imports", &wide_imports}}) {
        if (names->empty()) continue;
        KV::List l;
        for (const std::string& n : *names) l.emplace_back(n);
        out.insert_or_assign(key, KV(std::move(l)));
    }
    return KV(std::move(out));
}

IsolatedTables IsolatedTables::from_value(const knowledge::Value& doc) {
    IsolatedTables out;
    const knowledge::Value* f = doc.get("funcs");
    const knowledge::Value* w = doc.get("wide");
    const knowledge::Value* p = doc.get("place");
    if (f == nullptr || f->map() == nullptr || w == nullptr || w->list() == nullptr || p == nullptr || p->map() == nullptr)
        throw FormatError("gate tables", 0, "the document has no funcs, wide and place");
    for (const auto& [name, row] : *f->map()) {
        const knowledge::Value::List* l = row.list();
        if (l == nullptr || l->size() < 2 || !(*l)[0].integer() || !(*l)[1].boolean()) throw FormatError("gate tables", 0, "a function is not [removes, far]: " + name);
        out.funcs.insert_or_assign(name, Function{*(*l)[0].integer(), *(*l)[1].boolean(), l->size() > 2 && (*l)[2].boolean().value_or(false)});
    }
    for (const knowledge::Value& n : *w->list()) {
        if (n.text() == nullptr) throw FormatError("gate tables", 0, "a wide function is not a name");
        out.wide.push_back(*n.text());
    }
    for (const auto& [key, names] : {std::pair{"declared_wide", &out.declared_wide}, {"wide_imports", &out.wide_imports}}) {
        const knowledge::Value* given = doc.get(key);
        if (given == nullptr) continue;
        if (given->list() == nullptr) throw FormatError("gate tables", 0, std::string(key) + " is not a list");
        for (const knowledge::Value& n : *given->list()) {
            if (n.text() == nullptr) throw FormatError("gate tables", 0, std::string(key) + ": not a name");
            names->push_back(*n.text());
        }
    }
    for (const auto& [name, row] : *p->map()) {
        const knowledge::Value::List* l = row.list();
        if (l == nullptr || l->size() < 2 || !(*l)[0].integer() || !(*l)[1].integer()) throw FormatError("gate tables", 0, "a place is not [segment, offset]: " + name);
        out.place[name] = {static_cast<std::uint32_t>(*(*l)[0].integer()), static_cast<std::uint32_t>(*(*l)[1].integer())};
    }
    return out;
}

std::map<std::string, core16::SegOff> built_places(const stdfs::path& folder) {
    // `0001:0000049e  _NAME@8` -- a line of the linker's map: the segment, the offset, the symbol (its underscore and `@bytes` are the compiler's).
    static const Regex line_re(R"(^([0-9a-f]{4}):([0-9a-f]{4,8})[+*]?\s+_?([A-Za-z_]\w*?)(?:@\d+)?\s*$)");
    const std::string map = fs::read_text(folder / "m.map");
    std::map<std::string, core16::SegOff> out;
    for (const std::string_view raw : text::lines(map)) {
        const std::string_view line = text::trim(raw);
        const auto m = line_re.match(line);
        if (!m) continue;
        const auto seg = text::parse_int<std::uint32_t>(m->group(1), 16);
        const auto off = text::parse_int<std::uint32_t>(m->group(2), 16);
        if (seg && off) out.try_emplace(std::string(m->group(3)), core16::SegOff{*seg, *off});
    }
    return out;
}

// ---- what a run is given ----------------------------------------------------------------------------------------------------------------------

Bytes behind_pointers(std::uint32_t seed) {
    Bytes out(0x10000);
    std::uint32_t h = seed * 0x9E3779B1u;
    for (std::size_t i = 0; i + 1 < out.size(); i += 2) {
        h = h * 1664525u + 1013904223u;
        const std::uint32_t kind = h >> 29, some = (h >> 8) & 0xFFFF;
        std::uint32_t word = kind < 3 ? w16::kSafeSelector : kind < 5 ? w16::kOtherSelector : kind == 5 ? 0 : kind == 6 ? some & 0xFF : some & 0x7FFE;
        // (never the selector the addresses of imports are in: a number before it that is some import's place names one import in the original and another
        // in the build, and SUWIN's 2:3592, which copies memory, "stored" USER's 125 on one side and USER's 39 on the other)
        if (word == w16::kImportSelector) word = 0;
        out[i] = static_cast<std::uint8_t>(word);
        out[i + 1] = static_cast<std::uint8_t>(word >> 8);
    }
    return out;
}

// ---- what a run did ---------------------------------------------------------------------------------------------------------------------------

CodeDataPlaces code_data_places(const stdfs::path& folder, const std::map<std::string, core16::SegOff>& built) {
    static const Regex structure(R"(_Packed struct codebreaker_code_(\d+) \{([^}]*)\})");
    static const Regex member(R"(((?:__far )?\*?)\b(at|gap)_([0-9a-f]{4})\[(\d+)\])");
    CodeDataPlaces out;
    const stdfs::path header = folder / "m.h";
    if (std::error_code ec; !stdfs::exists(header, ec)) return out;
    const std::string text = fs::read_text(header);
    structure.for_each_match(text, [&](const RegexMatch& s) {
        const std::uint32_t segment = text::parse_int<std::uint32_t>(s.group(1), 10).value_or(0);
        const auto base = built.find("codebreaker_code_" + std::string(s.group(1)));
        if (base == built.end()) return true;   // (no function of the segment is C: nothing holds the data)
        std::uint32_t at = 0;
        member.for_each_match(std::string(s.group(2)), [&](const RegexMatch& m) {
            const std::uint32_t was = text::parse_int<std::uint32_t>(m.group(3), 16).value_or(0);
            const std::uint32_t size = text::parse_int<std::uint32_t>(m.group(4), 10).value_or(0) * (m.group(1).empty() ? 1 : m.group(1).starts_with("__far") ? 4 : 2);
            // (a gap: bytes of the segment that no C reads, where the data is the original's own and not a copy)
            for (std::uint32_t k = 0; k < size && m.group(2) == "at"; ++k) {
                const std::string name = std::format("code data {:04x}", was + k);
                out.original[{segment, was + k}] = name;
                out.built[{base->second.seg, base->second.off + at + k}] = name;
            }
            at += size;
            return true;
        });
        return true;
    });
    return out;
}

// The functions a build leaves as the original's instructions read the original's data, which stays where it was; what its C reads is a copy. The first are named
// as well, where the build has the same bytes at the same place (SYSDETMG's 3:75F2 hands two texts on, and was refused for them with its own instructions).
static void name_data_left(CodeDataPlaces& places, const formats::ne::Module& original, const formats::ne::Module& image) {
    const std::vector<formats::ne::Segment> was = original.segments(), is = image.segments();
    const auto held = [](const formats::ne::Module& m, const formats::ne::Segment& s) {
        if (s.file_offset == 0 || s.file_offset >= m.data().size()) return ByteView();
        return m.data().subspan(s.file_offset, std::min<std::uint64_t>(s.length, m.data().size() - s.file_offset));
    };
    for (auto it = places.original.begin(); it != places.original.end();) {
        auto end = std::next(it);   // (a run of bytes beside each other)
        while (end != places.original.end() && end->first.first == it->first.first && end->first.second == std::prev(end)->first.second + 1) ++end;
        const auto [segment, from] = it->first;
        const std::size_t size = std::prev(end)->first.second - from + 1;
        if (segment >= 1 && segment <= was.size() && segment <= is.size()) {
            const ByteView a = held(original, was[segment - 1]), b = held(image, is[segment - 1]);
            if (from + size <= a.size() && from + size <= b.size() && std::ranges::equal(a.subspan(from, size), b.subspan(from, size)))
                for (auto p = it; p != end; ++p) places.built.try_emplace(p->first, p->second);
        }
        it = end;
    }
}

// DOS functions (INT 21h, by AH) that take nothing in AL
static bool dos_leaves_al(int ah) {
    static constexpr std::uint8_t kFunctions[] = {0x02, 0x09, 0x0D, 0x0E, 0x19, 0x1A, 0x2A, 0x2C, 0x2F, 0x34, 0x36, 0x39, 0x3A, 0x3B, 0x3C, 0x3E, 0x3F, 0x40, 0x41,
                                                  0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4D, 0x4F, 0x50, 0x51, 0x54, 0x56, 0x59, 0x5A, 0x5B, 0x62, 0x68};
    return std::find(std::begin(kFunctions), std::end(kFunctions), ah) != std::end(kFunctions);
}

// The registers a DOS function takes nothing in, as bits in the order AX BX CX DX SI DI DS ES (IOCTL's questions of a drive or a handle, which is in BX:
// SETUPX's 24:02DE asks one, and its C hands on the DX the call before left).
static unsigned dos_ignores(std::uint16_t ax) {
    constexpr unsigned kBx = 2, kCx = 4, kDx = 8, kSi = 16, kDi = 32, kDs = 64, kEs = 128, kAll = 0xFE;
    // (the ones that take only a drive, a handle, a name: SETUPX's 22:6B92 sets a file's attributes and date, and its C hands SI and DI on as they came)
    switch (ax >> 8) {
    case 0x0E: case 0x36: return kAll & ~kDx;
    case 0x19: case 0x2A: case 0x2C: case 0x2F: case 0x30: case 0x35: case 0x4D: case 0x54: return kAll;
    case 0x1A: case 0x25: case 0x39: case 0x3A: case 0x3B: case 0x3D: case 0x41: return kAll & ~(kDx | kDs);
    case 0x3C: case 0x43: case 0x4E: return kAll & ~(kCx | kDx | kDs);
    case 0x3E: return kAll & ~kBx;
    case 0x3F: case 0x40: return kAll & ~(kBx | kCx | kDx | kDs);
    case 0x42: return kAll & ~(kBx | kCx | kDx);
    case 0x47: return kAll & ~(kDx | kSi | kDs);
    case 0x56: return kAll & ~(kDx | kDs | kDi | kEs);
    case 0x57: return (ax & 0xFF) <= 1 ? kAll & ~(kBx | kCx | kDx) : 0;
    default: break;
    }
    switch (ax) {
    case 0x4400: case 0x4406: case 0x4407: case 0x4408: case 0x4409: case 0x440A: case 0x440E: case 0x440F: return 0b11111100;
    default: return 0;
    }
}

// The register whose low byte alone a DOS function takes (a drive in DL, or in BL), by its place in that order; 0 when there is none.
static std::size_t dos_low_byte(std::uint16_t ax) {
    switch (ax >> 8) {
    case 0x0E: case 0x36: case 0x47: return 3;
    default: break;
    }
    switch (ax) {
    case 0x4404: case 0x4405: case 0x4408: case 0x4409: case 0x440D: case 0x440E: case 0x440F: return 1;
    default: return 0;
    }
}

// Whether the first `length` bytes of `code` can take the address of one of the function's own arguments: `lea` of a place above BP, or BP or SP copied to
// another register. Every byte is taken for the start of one, so that it is never missed. (DEFRAG's 1:1FC0 hands on a 32-bit count, the low word of which is a
// place among its arguments on some inputs: what the original and the build had left there was compared, and is no behavior.)
static bool takes_argument_place(ByteView code, std::size_t length) {
    const std::size_t end = std::min(length, code.size());
    for (std::size_t i = 0; i + 1 < end; ++i) {
        const std::uint8_t op = code[i], modrm = code[i + 1], mod = modrm >> 6, reg = modrm >> 3 & 7, rm = modrm & 7;
        constexpr std::uint8_t kSp = 4, kBp = 5;
        if (op == 0x8D && (rm == 6 || rm == 2 || rm == 3)) {   // [bp+d], [bp+si+d], [bp+di+d]
            if (mod == 0 && rm != 6) return true;
            if (mod == 1 && i + 2 < code.size() && code[i + 2] < 0x80) return true;
            if (mod == 2 && i + 3 < code.size() && code[i + 3] < 0x80) return true;
        }
        if (mod != 3 || (op != 0x8B && op != 0x89)) continue;
        const std::uint8_t from = op == 0x8B ? rm : reg, to = op == 0x8B ? reg : rm;
        if ((from == kBp && to != kSp) || (from == kSp && to != kBp)) return true;
    }
    return false;
}

GatePrint gate_print(const emulate::Run& r, bool wide, std::size_t data_length, const Places& places, bool stack_in_data) {
    const auto trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&r.raw);
    if (trace == nullptr || !*trace) throw InternalError("a 16-bit run without its record");
    const w16::Trace16& t = **trace;
    const w16::EntryRegisters& entry = t.entry_regs;
    GatePrint out;
    out.exit = t.exit_text();
    if (out.exit.find("exception") != std::string::npos || out.exit.find("fault") != std::string::npos) out.exit = "fault";
    // (the calls in the order they were made, the module's own and Windows' together, by the instruction each was made at: listed one kind and then
    // the other, a run cut off by the cap compared its Windows calls from where its own calls ended -- CONTROL's sub_6_06EA, whose loop made more calls
    // to its own functions in the original before the cap, "called" USER where the original called sub_9_02C1)
    struct Made {
        std::int64_t first;
        std::string second;
        std::optional<GatePrint::Open> open;
        std::optional<GatePrint::Interrupt> interrupt = std::nullopt;
    };
    std::vector<Made> made;
    // (what a call is handed the address of, where that is among the function's own arguments: they are at the same places in both builds)
    const auto own = [&](const std::vector<std::pair<std::size_t, std::vector<std::uint16_t>>>& all, std::size_t count) {
        std::string out;
        for (const auto& [k, there] : all) {
            if (k >= count) continue;
            std::vector<std::string> words;
            for (std::size_t i = 0; i < there.size(); ++i)
                words.push_back(iso_word(there[i], entry, i + 1 < there.size() ? std::optional<std::int64_t>(there[i + 1]) : std::nullopt, places));
            out += std::format(" with [{}] at argument {}", text::join(words, ","), k + 1);
        }
        return out;
    };
    std::map<std::string, const w16::CalleeCall*> last_calls;   // the last call of each
    for (const w16::CalleeCall& c : t.calls_out) {
        std::vector<std::string> words;
        const w16::CalleeCall*& last = last_calls[c.name];
        // (a word that was one less in the call before is a count, no selector, though it may come to look like one: NETDI's 21:1F7C asks for the 330h-th
        // part of a text at 400:400, and 330:400 is another imported function in the build)
        const auto counted = [&c, was = last](std::size_t i) { return was != nullptr && i < was->args.size() && was->args[i] + 1 == c.args[i]; };
        last = &c;
        for (std::size_t i = 0; i < c.args.size(); ++i) {
            // (where the next two words name one of its functions too, they are the pointer -- offset, selector -- and this word with the offset after it
            // only looks like one: MakeProcInstance's hInstance 0 before the procedure's offset is "segment 14's first function" when that offset happens
            // to be segment 14's selector)
            const bool later = i + 2 < c.args.size() && iso_place(c.args[i + 1], c.args[i + 2], places).has_value();
            const std::optional<std::int64_t> next = i + 1 < c.args.size() && !later && !counted(i + 1) ? std::optional<std::int64_t>(c.args[i + 1]) : std::nullopt;
            words.push_back(iso_word(c.args[i], entry, next, places));
        }
        made.push_back({c.n, std::format("{}({})", c.name, text::join(words, ",")) + own(c.own_arguments, c.args.size()), std::nullopt});
    }
    // (a callback passed to Windows -- MakeProcInstance's procedure, an enumeration's -- is the function it names, as one passed to the module's own)
    const lanes::PointerName callback = [&places](std::int64_t offset, std::int64_t selector) { return iso_place(offset, selector, places); };
    for (const emulate::ImportHit& h : t.imports_hit) {
        Made call{h.n, "api " + lanes::win16_call_text(h, {}, entry, {}, callback) + (h.arg_bytes ? own(h.own_arguments, static_cast<std::size_t>(*h.arg_bytes) / 2) : std::string()), std::nullopt};
        if (h.arg_bytes && *h.arg_bytes == 0 && !h.interrupt) {   // (it removes nothing: none, or the caller's to remove -- told by the caller)
            call.open.emplace();
            // (of more words than were kept, not the last: whether it is a pointer into the stack is told by the word after it)
            call.open->words = h.cleaned / 2 > h.args_stack.size() ? h.args_stack.size() - 1 : h.cleaned / 2;
            emulate::ImportHit with = h;
            for (std::size_t k = 0; k <= h.args_stack.size(); ++k) {
                with.arg_bytes = static_cast<std::uint32_t>(2 * k);
                call.open->as.push_back("api " + lanes::win16_call_text(with, {}, entry, {}, callback));
            }
        }
        if (!h.registers.empty()) {
            GatePrint::Interrupt& interrupt = call.interrupt.emplace();
            interrupt.set = h.registers_set;
            const std::uint16_t first[8] = {entry.ax, entry.bx, entry.cx, entry.dx, entry.si, entry.di, entry.ds, entry.es};
            for (std::size_t k = 0; k < 8; ++k)
                if (h.registers[k] == first[k]) interrupt.entered |= static_cast<std::uint16_t>(1u << k);
            // (a register that holds an offset is told with the segment it is used with: ES:BX and ES:DI, DS:SI and DS:DX)
            // (an ES the build did not set for it is what its C last used it for, no segment of BX: the record the registers go in is in the stack, and the BX = 0
            // of SHELL's 5:02D4, `int 2Fh` 4A11h, was "a place in the stack")
            const std::int64_t ds = h.registers[6];
            const std::optional<std::int64_t> es = h.registers_set & 0x80 ? std::optional<std::int64_t>(h.registers[7]) : std::nullopt;
            const std::optional<std::int64_t> beside[8] = {std::nullopt, es, std::nullopt, ds, ds, es, std::nullopt, std::nullopt};
            for (std::size_t k = 0; k < 8; ++k) interrupt.registers.push_back(iso_word(h.registers[k], entry, beside[k], places));
            // (a DOS function that takes nothing in AL has whatever was there: `mov ah, 19h / int 21h`, whose C passes 1900h)
            if (h.interrupt == 0x21 && dos_leaves_al(h.registers[0] >> 8)) interrupt.registers[0] = std::format("{:x}xxh", h.registers[0] >> 8);
            if (const std::size_t k = h.interrupt == 0x21 ? dos_low_byte(h.registers[0]) : 0; k != 0)
                interrupt.registers[k] = std::format("xx{:02x}h", h.registers[k] & 0xFF);
            if (h.interrupt == 0x21)
                for (std::size_t k = 1; k < 8; ++k)
                    if (dos_ignores(h.registers[0]) & (1u << k)) interrupt.registers[k] = "any";
        }
        made.push_back(std::move(call));
    }
    std::stable_sort(made.begin(), made.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (Made& call : made) {
        if (call.interrupt) out.interrupts.emplace(out.calls.size(), std::move(*call.interrupt));
        if (call.open) out.open.emplace(out.calls.size(), std::move(*call.open));
        out.calls.push_back(std::move(call.second));
    }
    out.writes_lost = t.observed.writes_seen.value_or(0) >= emulate::emulator::kMaxMem;
    const std::optional<std::uint32_t> ds = t.layout.data_base;
    // (a DLL's stack is its caller's: a near pointer to a local used through DS is another place, past its data. A program's is in its data segment, though the
    // run gives the two their own selectors: DEFRAG's sub_3_1806, `return 27;`, was refused for the BP it pushes)
    if (ds && !stack_in_data && entry.ss != entry.ds) {
        std::uint64_t low = 0xFFF0;
        for (const auto& w : t.observed.mem_writes)
            if (w16::kStackBase <= w.addr && w.addr < w16::kStackBase + 0x10000ull) low = std::min<std::uint64_t>(low, w.addr - w16::kStackBase);
        low = std::max<std::uint64_t>({low, data_length, 0xE000});
        std::uint64_t first = UINT64_MAX;
        const auto look = [&](const auto& accesses) {
            for (const auto& access : accesses)
                if (*ds + low <= access.addr && access.addr < *ds + 0xFFF0ull && access.n < first) {
                    first = access.n;
                    out.frame_through_ds = static_cast<std::int64_t>(access.addr - *ds);
                }
        };
        look(t.observed.mem_reads);
        look(t.observed.mem_writes);
    }
    // (and what it leaves anywhere else but its stack: a caller's buffer reached through a far pointer, a block it was given -- the same place on both
    // sides, the module's own segments sitting at the same bases. The data segment alone hid a function filling a RECT wrongly)
    std::map<std::int64_t, std::uint8_t> state, before, far, far_before;
    // (the GDT and the LDT after it: a descriptor's accessed bit is the CPU's, not the function's)
    const std::uint64_t gdt_low = w16::kGdtAddress, gdt_high = static_cast<std::uint64_t>(w16::kScratchLdtAddress) + w16::kGdtSlots * 8;
    for (const emulate::MemoryWrite& w : r.writes) {
        std::map<std::int64_t, std::uint8_t>* into = nullptr;
        std::map<std::int64_t, std::uint8_t>* at = nullptr;
        std::uint64_t base = 0;
        if (ds && *ds <= w.address && w.address < static_cast<std::uint64_t>(*ds) + data_length) {
            into = &state;
            at = &before;
            base = *ds;
        } else if (w16::kStackBase <= w.address && w.address < static_cast<std::uint64_t>(w16::kStackBase) + 0x10000) {
            continue;   // (its frame, its arguments)
        } else if (ds && *ds + std::max<std::uint64_t>(data_length, 0xE000) <= w.address && w.address < static_cast<std::uint64_t>(*ds) + 0x10000) {
            // (its frame seen through DS: an application's stack is in its data segment, SS == DS, so `lea ax, [bp-6]` handed on is a near
            // pointer its callee writes through DS. The run's stack is a segment of its own, from FFF0h down, and the place written is past the
            // data, where each build's frame puts the local -- WRITE's DialogCharFormats cleared 0FFA2h in the original and 0FF9Ch in its C, whose
            // frame saves SI and DI before its locals)
            continue;
        } else if (gdt_low <= w.address && w.address < gdt_high) {
            // (the processor marking a descriptor accessed as a selector is loaded -- `lds si, p` sets a bit at GDT+400h for selector 400h -- is not the
            // function's doing: GDI's sub_9_1110 loads DS before a loop that does not run; its C loads nothing)
            continue;
        } else {
            into = &far;
            at = &far_before;
        }
        for (std::uint32_t i = 0; i < std::min<std::uint32_t>(w.size, kMostWritten); ++i) {
            const std::int64_t k = static_cast<std::int64_t>(w.address - base) + i;
            at->try_emplace(k, static_cast<std::uint8_t>(w.old.value_or(0) >> (8 * i)));
            (*into)[k] = static_cast<std::uint8_t>(w.value >> (8 * i));
        }
    }
    // (a far pointer to one of the module's own functions it stored -- offset, then selector -- is the function it names: the function sits elsewhere
    // in a rebuild. PAINT's RegisterPaletteClass puts PALETTEWNDPROC, 2:0DCF in the original, into the class it registers, and its C "differed")
    const auto code_pointers = [&](std::map<std::int64_t, std::uint8_t>& written, std::int64_t kind) {
        std::vector<std::int64_t> at;
        for (const auto& kv : written) {
            const std::int64_t k = kv.first;
            const auto byte = [&](std::int64_t i) -> std::optional<std::int64_t> {
                const auto it = written.find(k + i);
                return it == written.end() ? std::nullopt : std::optional<std::int64_t>(it->second);
            };
            const auto b0 = byte(0), b1 = byte(1), b2 = byte(2), b3 = byte(3);
            if (!b1 || !b2 || !b3) continue;
            if (const auto name = iso_place(*b0 | (*b1 << 8), *b2 | (*b3 << 8), places)) {
                out.code_pointers[k * 2 + kind] = *name;
                at.push_back(k);
            }
        }
        for (const std::int64_t k : at)
            for (std::int64_t i = 0; i < 4; ++i) written.erase(k + i);
    };
    code_pointers(state, 0);
    code_pointers(far, 1);
    // (and a far pointer to one of its own locals it stored is a place in its frame, which each build lays out its own way: SUWIN's 3:434A keeps two of its
    // buffers' addresses in globals)
    const auto frame_pointers = [&](std::map<std::int64_t, std::uint8_t>& written) {
        std::vector<std::int64_t> at;
        for (const auto& [k, low] : written) {
            const auto b1 = written.find(k + 1), b2 = written.find(k + 2), b3 = written.find(k + 3);
            if (b1 == written.end() || b2 == written.end() || b3 == written.end()) continue;
            const int offset = low | b1->second << 8;
            if ((b2->second | b3->second << 8) == entry.ss && 0xE000 <= offset && offset < 0xFFF0) at.push_back(k);
        }
        for (const std::int64_t k : at) {
            written.erase(k);
            written.erase(k + 1);
        }
    };
    frame_pointers(state);
    frame_pointers(far);
    for (const auto& [k, x] : state) {
        const auto was = before.find(k);
        if (was == before.end() || was->second != x) out.data[k] = x;
    }
    // (through a far pointer: what is written, not whether it changed what was there -- the place may be in the module's own segments, whose bytes the two
    // builds lay out differently: USER's GetCaretPos wrote 0 over 56F8h in the original and over 007Bh in the build, and its high byte "changed" on one side only)
    out.far = far;
    // (kept: read before it is written, with the value it had, as `or dword ptr es:[si+22Eh], 1020008h` does. A plain store of what was there by chance says how
    // wide the store is: COMMCTRL's 6:2404 stores a new item's parent, and its C, which wrote one byte of the four, was taken for right over zeros)
    std::map<std::uint64_t, std::uint64_t> written_first;   // (a byte's address: the instruction that first wrote it)
    for (const auto& w : t.observed.mem_writes)
        for (std::uint64_t i = 0; i < std::min<std::uint64_t>(w.size, kMostWritten); ++i) written_first.try_emplace(w.addr + i, w.n);
    std::set<std::int64_t> read_first;
    if (!far.empty())
        for (const auto& read : t.observed.mem_reads)
            for (std::uint64_t i = 0; i < std::min<std::uint64_t>(read.size, kMostWritten); ++i)
                if (const auto w = written_first.find(read.addr + i); w != written_first.end() && read.n <= w->second) read_first.insert(static_cast<std::int64_t>(read.addr + i));
    for (const auto& [k, x] : far)
        if (const auto was = far_before.find(k); was != far_before.end() && was->second == x && read_first.contains(k)) out.far_kept.insert(k);
    if (out.exit != "ret") return out;
    std::int64_t result = static_cast<std::int64_t>(wide ? t.dx_ax : t.ax);
    out.result_kind = GatePrint::ResultKind::Number;
    out.result = result;
    if (t.unsure) return out;   // a callee removing it is not known how many bytes: the stack after it says nothing
    if (wide && result == ((static_cast<std::int64_t>(entry.dx) << 16) | entry.ax)) {
        out.result_kind = GatePrint::ResultKind::NoResult;   // (DX:AX as they came in)
    } else if (wide) {
        out.low_word_only = entry.dx == w16::kEntryDx && (result >> 16) == w16::kEntryDx;
        out.result_place = iso_place(result & 0xFFFF, (result >> 16) & 0xFFFF, places);   // (the function sits elsewhere in a rebuild: SYSDETMG's 5:37FA looks one up)
    } else if ((result & 0xFFFF) == entry.ds && !wide) {
        out.result_kind = GatePrint::ResultKind::DataSelector;
    } else if ((result & 0xFFFF) == entry.ax && !wide) {
        out.result_kind = GatePrint::ResultKind::NoResult;   // (AX as it came in: no result set)
    } else if (!wide && (((result & 0xFFFF) == w16::kEntryBx && entry.bx == w16::kEntryBx) || ((result & 0xFFFF) == w16::kEntryCx && entry.cx == w16::kEntryCx))) {
        out.result_kind = GatePrint::ResultKind::NoResult;   // (BX as it came in: SETUPX's 22:231C goes into its table with `xchg bx, ax`)
    } else if ((result & 0xFF00) == (entry.ax & 0xFF00) && !wide) {
        out.result_kind = GatePrint::ResultKind::Byte;       // (AL set, AH the caller's: a byte result)
        out.result = result & 0xFF;
    }
    out.pop = t.sp_delta;
    out.kept = std::array<bool, 3>{t.exit_regs.si == entry.si, t.exit_regs.di == entry.di, t.exit_regs.ds == entry.ds};
    return out;
}

// The first call of a function that leaves its arguments to the caller made with other arguments, of the first `calls`, which are the same
// functions': as many words as the original takes off after it, or, where it leaves them to its LEAVE, as ours does. (They were not compared at all:
// such a function removes nothing, and was shown with no arguments -- SUWIN's sub_3_5E72 passed SETUPX.132 three words of nine)
static std::optional<std::string> open_difference(const GatePrint& a, const GatePrint& b, std::size_t calls) {
    for (const auto& [i, x] : a.open) {
        const auto y = b.open.find(i);
        if (i >= calls || y == b.open.end()) continue;
        const std::size_t words = x.words != 0 ? x.words : y->second.words;
        if (words < x.as.size() && words < y->second.as.size() && x.as[words] != y->second.as[words])
            return std::format("calls: original [{}], ours [{}]", x.as[words], y->second.as[words]);
    }
    return std::nullopt;
}

// The first interrupt, of the first `calls`, taken with another value in a register the build set for it. (What it did not set, the original only
// happens to have something in, as its code was read -- but every one is told what is asked of it, in AH: INT 11h and 12h apart, which take nothing.)
static std::optional<std::string> interrupt_difference(const GatePrint& a, const GatePrint& b, std::size_t calls) {
    static constexpr const char* kNames[8] = {"AX", "BX", "CX", "DX", "SI", "DI", "DS", "ES"};
    // (what a register the build did not set held at an interrupt, on each side: read after it and set for the next, it is what the interrupt before left, and
    // still what each side happened to have there -- SETUPX's 37:0000, whose C hands on the DI it found after the first of two)
    std::array<std::optional<std::pair<std::string, std::string>>, 8> passing;
    for (const auto& [i, x] : a.interrupts) {
        const auto y = b.interrupts.find(i);
        if (i >= calls || y == b.interrupts.end()) continue;
        if (!(y->second.set & 1) && a.calls[i] != "api INT 11h" && a.calls[i] != "api INT 12h") return std::format("{}: ours does not set AX", a.calls[i]);
        for (std::size_t k = 0; k < 8; ++k)
            if (!(y->second.set & (1u << k))) {
                if (x.entered & (1u << k)) passing[k] = {x.registers[k], y->second.registers[k]};
            } else if ((x.set & (1u << k)) && x.registers[k] != y->second.registers[k] && passing[k] != std::pair(x.registers[k], y->second.registers[k]))
                return std::format("{}: original {} = {}, ours {}", a.calls[i], kNames[k], x.registers[k], y->second.registers[k]);
    }
    return std::nullopt;
}

// Whether two runs' calls differ in nothing but words one side has a name for (`&sub_8_0000`, `stack`) and the other has not, or names another way.
bool names_alone_differ(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    if (a.size() != b.size()) return false;
    const auto named = [](std::string_view w) { return w.starts_with('&') || w == "stack" || w == "DS" || w == "SS"; };
    bool any = false;
    for (std::size_t k = 0; k < a.size(); ++k) {
        if (a[k] == b[k]) continue;
        const std::vector<std::string_view> x = text::split(a[k], ","), y = text::split(b[k], ",");
        if (x.size() != y.size()) return false;
        for (std::size_t w = 0; w < x.size(); ++w) {
            if (x[w] == y[w]) continue;
            const auto bare = [](std::string_view s) {
                if (const std::size_t open = s.find('('); open != std::string_view::npos && !s.ends_with('(')) s.remove_prefix(open + 1);
                while (s.ends_with(')')) s.remove_suffix(1);
                return s;
            };
            if (w == 0 && x[0].substr(0, x[0].find('(')) != y[0].substr(0, y[0].find('('))) return false;
            if (!named(bare(x[w])) && !named(bare(y[w]))) return false;
            any = true;
        }
    }
    return any;
}

// Ours alone reads or writes its frame through DS: `*p` where p is the near address of a local. (NETDI's 13:1186, 36:3148, 5:12A8: nothing else told of it.)
static std::optional<std::string> frame_difference(const GatePrint& a, const GatePrint& b) {
    if (a.frame_through_ds || !b.frame_through_ds) return std::nullopt;
    return std::format("uses its frame through DS: ours at DS:{:04x}, the original never", *b.frame_through_ds);
}

std::optional<std::string> gate_difference(const GatePrint& a, const GatePrint& b) {
    if (a.exit == "truncated" || b.exit == "truncated") {
        // (a run stopped at the instruction cap says nothing past where it stopped: a long loop -- a count read from the patterned memory -- ran its
        // 1,052nd pass in the original and not in the build, whose body is a few instructions longer. What both did, the calls up to the shorter run's last,
        // is what compares)
        const std::size_t n = std::min(a.calls.size(), b.calls.size());
        for (std::size_t i = 0; i < n; ++i)
            if (a.calls[i] != b.calls[i]) return std::format("calls: original {}, ours {}", iso_list(a.calls, i), iso_list(b.calls, i));
        if (const std::optional<std::string> interrupt = interrupt_difference(a, b, n)) return interrupt;
        if (const std::optional<std::string> open = open_difference(a, b, n)) return open;
        return frame_difference(a, b);
    }
    if (a.exit != b.exit) return std::format("ends: original {}, ours {}", a.exit, b.exit);
    if (a.calls != b.calls) {
        std::size_t i = 0;
        while (i < a.calls.size() && i < b.calls.size() && a.calls[i] == b.calls[i]) ++i;
        return std::format("calls: original {}, ours {}", iso_list(a.calls, i), iso_list(b.calls, i));
    }
    if (const std::optional<std::string> open = open_difference(a, b, a.calls.size())) return open;
    if (const std::optional<std::string> interrupt = interrupt_difference(a, b, a.calls.size())) return interrupt;
    // (a run that writes more than its record keeps is told by its calls and its result: SYSDETMG's 2:23B4 clears and copies tens of thousands of bytes, the
    // original by words and its C byte by byte, and the C's record ended at an earlier place)
    const bool whole_record = !a.writes_lost && !b.writes_lost;
    if (whole_record && a.code_pointers != b.code_pointers) {
        const auto show = [](const std::map<std::int64_t, std::string>& m) {
            std::vector<std::string> out;
            for (const auto& [k, n] : m) out.push_back(std::format("{}{:04x}=&{}", k & 1 ? "" : "DS:", k >> 1, n));
            return text::join(out, ", ");
        };
        return std::format("stores pointers to functions: original [{}], ours [{}]", show(a.code_pointers), show(b.code_pointers));
    }
    for (const auto& [what, x, y] : {std::tuple{"leaves in the data segment", &a.data, &b.data}, std::tuple{"leaves through a far pointer", &a.far, &b.far}}) {
        if (!whole_record || *x == *y) continue;
        std::set<std::int64_t> at;
        // (a byte one side alone writes, with the value it has: `or dword ptr es:[si+22Eh], 1020008h` is a byte's and a word's `or` to the compiler, which
        // leaves the byte between alone -- SETUPX's 5:633E)
        const bool far = x == &a.far;
        for (const auto& [o, v] : *x)
            if (y->contains(o) ? y->at(o) != v : !(far && a.far_kept.contains(o))) at.insert(o);
        for (const auto& [o, v] : *y)
            if (x->contains(o) ? x->at(o) != v : !(far && b.far_kept.contains(o))) at.insert(o);
        if (at.empty()) continue;
        std::vector<std::string> mine, theirs;
        for (const std::int64_t o : at) {
            if (mine.size() == 4) break;
            mine.push_back(std::format("{:04x}={}", o, x->contains(o) ? std::to_string(x->at(o)) : "none"));
            theirs.push_back(std::format("{:04x}={}", o, y->contains(o) ? std::to_string(y->at(o)) : "none"));
        }
        return std::format("{}: original [{}], ours [{}]", what, text::join(mine, ", "), text::join(theirs, ", "));
    }
    // the result: a function that sets none matches anything; a byte result is matched by its low byte
    // (nor does one that leaves its own data selector in AX where it came in with it: a far function's Windows prologue loads AX with DS -- `push ds / pop
    // ax`, `mov ax, ds` -- and a function that sets no result leaves it there: WRITE's sub_18_0483, all of whose returns are bare, "returned" DS and its C
    // the 5 last in AX)
    if (a.result_kind != GatePrint::ResultKind::NoResult && a.result_kind != GatePrint::ResultKind::DataSelector) {
        bool same = a.result_kind == b.result_kind && a.result == b.result;
        if (!same && a.result_kind == GatePrint::ResultKind::Byte) {   // (the original returns a byte: AL is all)
            const std::int64_t low = b.result_kind == GatePrint::ResultKind::Byte ? b.result : b.result_kind == GatePrint::ResultKind::Number ? (b.result & 0xFF) : -1;
            same = low == a.result;
        }
        if (!same && a.result_place && a.result_place == b.result_place) same = true;
        if (!same && a.low_word_only && b.result_kind == GatePrint::ResultKind::Number) same = (a.result & 0xFFFF) == (b.result & 0xFFFF);
        if (!same) return std::format("returns: original {}, ours {}", iso_result_text(a.result_kind, a.result), iso_result_text(b.result_kind, b.result));
    }
    if (a.pop != b.pop) return std::format("removes argument bytes: original {}, ours {}", a.pop ? std::to_string(*a.pop) : "none", b.pop ? std::to_string(*b.pop) : "none");
    if (a.kept != b.kept) {
        const auto show = [](const std::optional<std::array<bool, 3>>& k) {
            return k ? std::format("{}/{}/{}", (*k)[0] ? "kept" : "changed", (*k)[1] ? "kept" : "changed", (*k)[2] ? "kept" : "changed") : std::string("none");
        };
        return std::format("keeps SI, DI, DS: original {}, ours {}", show(a.kept), show(b.kept));
    }
    return frame_difference(a, b);
}

std::string gate_input_text(const Vector16& v) {
    const auto bytes_of = [](const Bytes& data) {   // (a segment full: how it begins)
        constexpr std::size_t kMost = 256, kShown = 32;
        return data.size() <= kMost ? iso_hex(data) : std::format("{}... ({} bytes)", iso_hex(Bytes(data.begin(), data.begin() + kShown)), data.size());
    };
    std::vector<std::string> words;
    for (std::size_t i = 0; i < v.args.size() && i < 4; ++i) words.push_back(std::format("{:x}", v.args[i]));
    std::string out = "args " + text::join(words, " ");
    if (v.registers) out += std::format(", AX={:x} DX={:x} BX={:x}", (*v.registers)[0], (*v.registers)[1], (*v.registers)[2]);
    for (const auto& [call, answer] : v.answers) out += call.starts_with("=") ? std::format(", {}={:x}", call.substr(1), answer) : std::format(", {} answers {:x}", call, answer);
    if (v.vary != 0) return std::format("varied {}{}, {}", v.vary, v.noisy ? " over patterned data" : "", out);
    if (v.guided) {
        std::vector<std::string> extra;
        for (std::size_t i = 0; i < v.mem.size() && i < 2; ++i) {
            if (const auto* linear = std::get_if<std::uint32_t>(&v.mem[i].where)) extra.push_back(std::format("{:x}={}", *linear, bytes_of(v.mem[i].data)));
            else extra.push_back(std::format("DS:{:04x}={}", std::get<w16::DataOffset>(v.mem[i].where).offset, bytes_of(v.mem[i].data)));
        }
        if (v.stub_ret) extra.push_back(std::format("windows returns {:x}", *v.stub_ret));
        out = "guided " + out;
        for (const std::string& e : extra) out += ", " + e;
    }
    return out;
}

// ---- what a call has pushed ----------------------------------------------------------------------------------------------------------------------

namespace {

// Words pushed and not taken off again, each by what was pushed, instruction by instruction from the start of a function; `sure`: no outer call's arguments
// may be among them, nor some of its own be missing.
struct PushedWords {
    std::vector<std::string> what;
    bool sure = true;

    void put(const std::string& operand, std::int64_t n) { what.insert(what.end(), static_cast<std::size_t>(n), operand); }
    void take(std::int64_t n) { what.resize(what.size() - std::min(what.size(), static_cast<std::size_t>(std::max<std::int64_t>(0, n)))); }
    void forget(bool still_sure) { what.clear(), sure = still_sure; }
};

std::int64_t pushed_width(const decompile::describe::Insn& i) { return !i.bytes.empty() && i.bytes[0] == 0x66 ? 2 : 1; }

// How many of the words `pushed` before the call body[at] are its arguments: not registers saved around it, which the pops right after the call put back
// where they came from, nor the first arguments of a call that it gives one to (`SelectObject(dc, GetStockObject(n))`). nullopt: it does not tell. `entry`:
// the registers the function's start saves; `reached`: the places jumped to; `removes`: the words a call takes off, where that is known.
std::optional<std::size_t> argument_words(const std::vector<decompile::describe::Insn>& body, std::size_t at, const PushedWords& pushed, const std::vector<std::string>& entry,
                                          const std::map<std::int64_t, std::size_t>& reached, const std::function<std::optional<std::int64_t>(std::size_t)>& removes) {
    const std::vector<std::string>& what = pushed.what;
    std::vector<std::string> popped;   // (the first popped first)
    std::size_t k = at + 1;
    for (; k < body.size() && body[k].mn == "pop" && !reached.contains(body[k].address); ++k)
        popped.insert(popped.end(), static_cast<std::size_t>(pushed_width(body[k])), body[k].op_str);
    const auto saved_at_entry = [&](const std::string& r) { return std::ranges::find(entry, r) != entry.end(); };
    if (!popped.empty()) {
        const bool ends = k < body.size() && (body[k].mn == "leave" || body[k].mn.starts_with("ret") || (body[k].mn == "mov" && body[k].op_str.starts_with("sp, ")));
        if (popped.front() == "bp" || saved_at_entry(popped.front())) return ends ? std::optional<std::size_t>(what.size()) : std::nullopt;   // (the function's own end)
        for (std::size_t saved = std::min(popped.size(), what.size()); saved > 0; --saved)
            if (std::equal(what.begin(), what.begin() + static_cast<std::ptrdiff_t>(saved), std::make_reverse_iterator(popped.begin() + static_cast<std::ptrdiff_t>(saved))))
                return what.size() - saved;
        return std::nullopt;   // (its caller takes the arguments off with them, or they are of something before)
    }
    if (what.empty()) return 0;
    // (a register put back only after another call)
    if (!saved_at_entry(what.front()))
        for (std::size_t j = k; j < body.size(); ++j)
            if (body[j].mn == "pop" && body[j].op_str == what.front()) return std::nullopt;
    std::int64_t since = 0;   // (the words pushed after the call)
    bool given = false;       // (its result is among them)
    for (; k < body.size() && !reached.contains(body[k].address); ++k) {
        const decompile::describe::Insn& i = body[k];
        std::int64_t taken = 0;
        if (i.mn == "push") {
            since += pushed_width(i);
            given = given || i.op_str == "ax" || i.op_str == "dx" || i.op_str == "eax";
        } else if (i.mn == "pop") {
            taken = pushed_width(i);
        } else if (i.mn == "call" || i.mn == "lcall") {
            const std::optional<std::int64_t> n = removes(k);
            if (!n) return given ? std::nullopt : std::optional<std::size_t>(what.size());
            taken = *n;
        } else if (i.mn == "add" && i.op_str.starts_with("sp, ") && i.operands.size() > 1 && i.operands[1].kind == decompile::describe::OperandKind::Immediate) {
            taken = i.operands[1].imm / 2;
        } else if (i.in_group(decompile::describe::kGroupJump) || i.mn == "leave" || i.mn.starts_with("ret") || i.op_str.starts_with("sp, ")) {
            break;
        }
        if (taken > since) {
            const std::size_t before = static_cast<std::size_t>(taken - since);
            return before <= what.size() ? std::optional<std::size_t>(what.size() - before) : std::nullopt;
        }
        since -= taken;
    }
    return what.size();
}

}  // namespace

std::map<std::string, PushedArguments> pushed_for_imports(w16::Runner& runner, const stdfs::path& original, const IsolatedTables& tables,
                                                          const std::function<std::optional<std::uint32_t>(std::string_view)>& known) {
    namespace dsc = decompile::describe;
    const formats::ne::Module module = formats::ne::Module::open_file(original);
    const std::map<core16::SegOff, w16::Runner::FarCall> far = runner.far_calls(original);
    std::map<core16::SegOff, const IsolatedTables::Function*> at_place;
    for (const auto& [name, place] : tables.place) at_place[place] = tables.funcs.find(name);

    std::map<std::string, std::map<std::uint32_t, std::uint32_t>> seen;   // {name: {bytes: calls}}
    std::set<std::string> cleared;
    for (const formats::ne::Segment& s : module.segments()) {
        if (s.is_data() || s.file_offset == 0 || s.file_offset + s.length > module.data().size()) continue;
        const ByteView bytes = module.data().subspan(s.file_offset, s.length);
        const dsc::Code16 code(Bytes(bytes.begin(), bytes.end()));
        for (auto f = at_place.lower_bound({s.index, 0}); f != at_place.end() && f->first.seg == s.index; ++f) {
            const auto next = std::next(f);
            const std::vector<dsc::Insn> body = dsc::function_code(code, f->first.off, next != at_place.end() && next->first.seg == s.index ? next->first.off : code.size(), true);
            std::map<std::int64_t, std::size_t> reached;   // (a place jumped to, and the most words any jump there has pushed)
            std::vector<std::string> entry;                 // (the registers its start saves)
            // (by a pop, or `mov si, [bp-2]`; and a start that sets DS has saved its caller's)
            const auto put_back = [&](const std::string& r) {
                return std::ranges::any_of(body, [&](const dsc::Insn& i) {
                    return (i.mn == "pop" && i.op_str == r) || (i.mn == "mov" && i.op_str.starts_with(r + ", ") && (r == "ds" || i.op_str.find("[bp - ") != std::string::npos));
                });
            };
            for (const dsc::Insn& i : body)
                if (i.in_group(dsc::kGroupJump) && i.imm_first()) reached.emplace(i.first_imm() & 0xFFFF, 0);
            const auto import_at = [&](std::size_t k) -> const std::string* {
                const auto to = body[k].bytes[0] == 0x9A ? far.find({s.index, static_cast<std::uint32_t>(body[k].address)}) : far.end();
                return to != far.end() && !to->second.api.empty() ? &to->second.api : nullptr;
            };
            const auto removes = [&](std::size_t k) -> std::optional<std::int64_t> {   // (in words)
                const dsc::Insn& i = body[k];
                if (const std::string* api = import_at(k)) {
                    const auto size = known(*api);
                    return size ? std::optional<std::int64_t>(*size / 2) : std::nullopt;
                }
                core16::SegOff place{s.index, 0x10000};
                if (const auto to = far.find({s.index, static_cast<std::uint32_t>(i.address)}); i.bytes[0] == 0x9A && to != far.end()) place = to->second.to;
                else if (i.bytes[0] == 0xE8 && i.imm_first()) place.off = static_cast<std::uint32_t>(i.first_imm() & 0xFFFF);
                const auto own = at_place.find(place);
                if (own == at_place.end() || own->second == nullptr || own->second->removes < 0) return std::nullopt;
                const bool far_called_near = k > 0 && body[k - 1].mn == "push" && body[k - 1].op_str == "cs";
                return own->second->removes / 2 + (far_called_near ? 1 : 0);
            };
            PushedWords pushed;
            bool starting = true;   // (the registers it saves are no arguments)
            for (std::size_t k = 0; k < body.size(); ++k) {
                const dsc::Insn& i = body[k];
                // (paths meet here: what each has pushed is an argument of a call still to come, `f(a, b ? c : d)`)
                if (const auto met = reached.find(i.address); met != reached.end()) pushed.forget(pushed.what.empty() && met->second == 0);
                const std::int64_t wide = pushed_width(i);
                if (i.mn == "push" || i.mn == "pop")
                    if (i.op_str == "bp") continue;   // (the caller's frame, or a program's outermost: no argument)
                if (i.mn == "push") {
                    if (starting && (i.op_str == "si" || i.op_str == "di" || i.op_str == "ds") && put_back(i.op_str) && std::ranges::find(entry, i.op_str) == entry.end())
                        entry.push_back(i.op_str);   // (once: a second `push ds` is an argument)
                    else pushed.put(i.op_str, wide);
                    continue;
                }
                if (i.mn == "call" || i.mn == "lcall") {
                    starting = false;
                    if (const std::string* api = import_at(k)) {
                        if (k + 1 < body.size() && body[k + 1].mn == "add" && body[k + 1].op_str.starts_with("sp, ")) cleared.insert(*api);
                        else if (const auto words = pushed.sure ? argument_words(body, k, pushed, entry, reached, removes) : std::nullopt)
                            ++seen[*api][static_cast<std::uint32_t>(2 * *words)];
                    }
                    if (const auto words = removes(k)) pushed.take(*words);
                    else pushed.forget(false);
                    continue;
                }
                if (i.mn == "pop") pushed.take(wide);
                else if (i.mn == "leave" || i.mn.starts_with("ret") || i.mn == "jmp" || i.mn == "ljmp") {
                    if (i.mn == "jmp" && i.imm_first())
                        if (const auto to = reached.find(i.first_imm() & 0xFFFF); to != reached.end()) to->second = std::max(to->second, pushed.what.size());
                    if (i.mn != "leave") pushed.forget(true);
                } else if (i.in_group(dsc::kGroupJump) && i.imm_first()) {
                    if (const auto to = reached.find(i.first_imm() & 0xFFFF); to != reached.end()) to->second = std::max(to->second, pushed.what.size());
                } else if (i.op_str.starts_with("sp, ")) {
                    const auto n = i.operands.size() > 1 && i.operands[1].kind == dsc::OperandKind::Immediate ? std::optional<std::int64_t>(i.operands[1].imm) : std::nullopt;
                    if (i.mn == "add" && n && *n >= 0) pushed.take(*n / 2);
                    else pushed.forget(starting);
                } else if (i.mn.starts_with("pusha") || i.mn.starts_with("popa") || i.mn.starts_with("pushf") || i.mn.starts_with("popf")) {
                    pushed.forget(false);
                }
                if (!(i.mn == "mov" || i.mn == "enter" || i.mn == "nop" || i.mn == "inc" || i.op_str.starts_with("sp, "))) starting = false;
            }
        }
    }
    std::map<std::string, PushedArguments> out;
    for (const std::string& api : cleared) out[api].cleared = true;
    for (const auto& [api, counts] : seen) {
        PushedArguments& p = out[api];
        if (p.cleared) continue;
        for (const auto& [bytes, calls] : counts) {   // (the fewest first)
            p.calls += calls;
            if (calls > p.agreeing) p.bytes = bytes, p.agreeing = calls;
        }
    }
    return out;
}

// The bytes of arguments of the Windows functions `original` calls whose size nobody knows, as its own calls push them. (Answered as removing none, they
// left the stack off: PIFMGR's 2:487A, right, "changed" SI and DI by popping what SHELL.166 had not taken.)
std::shared_ptr<const std::map<std::string, std::uint32_t>> pushed_sizes(const Environments& environment, const stdfs::path& original, const IsolatedTables& tables) {
    emulate::native_trace::Governor governor;
    w16::Environment env = environment ? environment(governor, original) : w16::Environment{};
    env.governor = &governor;
    const auto known = env.argument_bytes;
    w16::Runner runner(std::move(env));
    auto out = std::make_shared<std::map<std::string, std::uint32_t>>();
    const auto size_of = [&](std::string_view api) -> std::optional<std::uint32_t> {
        if (const auto size = known ? known(api) : std::nullopt) return size;
        const auto it = out->find(std::string(api));
        return it != out->end() ? std::optional<std::uint32_t>(it->second) : std::nullopt;
    };
    for (int round = 0; round < 2; ++round) {   // (what the first finds tells the second what is left pushed after such a call)
        std::map<std::string, std::uint32_t> found;
        for (const auto& [api, p] : pushed_for_imports(runner, original, tables, size_of))
            if (!p.cleared && p.bytes != 0 && p.bytes <= 48 && 2 * p.agreeing > p.calls && !(known && known(api))) found.emplace(api, p.bytes);
        *out = std::move(found);
    }
    return out;
}

// ---- the check -----------------------------------------------------------------------------------------------------------------------------------

Isolated16::Isolated16(Isolated16Spec spec) : spec_(std::move(spec)) {}

namespace {

// Everything one share of a check shares: the original's side of each run, kept within the check.
struct IsoShare {
    const Isolated16Spec& spec;
    stdfs::path original, image;
    const IsolatedTables& tables;
    const std::map<std::string, core16::SegOff>& ours;
    const CodeDataPlaces& code_data;
    const std::optional<std::vector<Vector16>>& given;
    bool chain = false;
    std::shared_ptr<const std::map<std::string, std::uint32_t>> pushed;   // ProbeOptions::pushed
};

// The calls through a pointer of a run, as far as what each hands its callee is known.
std::vector<PointedCall> pointed_calls(const w16::Trace16& t, const PointerCalls& sites, const Places& places) {
    std::vector<PointedCall> out;
    bool sure = !t.unsure;   // (a callee took off nobody knows what: the stack is not where it should be)
    for (std::size_t k = 0; k < t.pointer_calls.size(); ++k) {
        const w16::PointerCall& c = t.pointer_calls[k];
        PointedCall& p = out.emplace_back(PointedCall{c.calls_before, std::nullopt, c.at});
        const std::optional<std::size_t> count = sure ? sites.words(c) : std::nullopt;
        if (count) {
            p.words.emplace();
            for (std::size_t i = 0; i < *count; ++i) {
                const bool later = i + 2 < *count && iso_place(c.words[i + 1], c.words[i + 2], places).has_value();
                p.words->push_back(iso_word(c.words[i], t.entry_regs, i + 1 < *count && !later ? std::optional<std::int64_t>(c.words[i + 1]) : std::nullopt, places));
            }
        }
        // (one that GetProcAddress gave is answered with the words above the stack as that left it, which are others when it was called long before)
        const std::int64_t end = k + 1 < t.pointer_calls.size() ? t.pointer_calls[k + 1].n : INT64_MAX;
        for (const emulate::ImportHit& h : t.imports_hit)
            if (h.n >= c.n && h.n < end && h.api == "GetProcAddress()") sure = sure && count && (h.cleaned || static_cast<std::size_t>(h.arg_bytes.value_or(0)) == 2 * *count);
    }
    return out;
}

// One side of the texts: its module, the judged function's place, and its instructions.
struct TextSide {
    const formats::ne::Module& module;
    std::uint32_t segment = 0, from = 0, end = 0;
    const std::vector<decompile::describe::Insn>& body;
    Places& places;
    std::map<core16::SegOff, std::string>& texts;   // Setup::texts
};

// The numbers a function's instructions and their fix-ups hold, which can be the offset of something.
std::set<std::uint32_t> numbers_in(const TextSide& side) {
    std::set<std::uint32_t> out;
    for (const decompile::describe::Insn& i : side.body) {
        if (i.in_group(decompile::describe::kGroupJump) || i.in_group(decompile::describe::kGroupCall)) continue;
        for (const decompile::describe::Operand& o : i.operands)
            if (o.kind == decompile::describe::OperandKind::Immediate) out.insert(static_cast<std::uint32_t>(o.imm & 0xFFFF));
    }
    const std::vector<formats::ne::Segment> segments = side.module.segments();
    if (side.segment >= 1 && side.segment <= segments.size())
        for (const formats::ne::InternalPlace& p : side.module.internal_places(segments[side.segment - 1]))
            if (p.site >= side.from && p.site < side.end) out.insert(p.offset);
    return out;
}

// How much further on a segment of the original lies, whole, in the build's: its bytes one for one, but where the loader writes. (A segment that holds no functions
// is put in the build as data, and what it has before that moves it.)
std::optional<std::uint32_t> moved_whole(const formats::ne::Module& original, const formats::ne::Segment& was, const formats::ne::Module& ours, const formats::ne::Segment& is) {
    const auto held = [](const formats::ne::Module& m, const formats::ne::Segment& s) {
        return s.file_offset == 0 || s.file_offset + s.length > m.data().size() ? ByteView() : m.data().subspan(s.file_offset, s.length);
    };
    const ByteView a = held(original, was), b = held(ours, is);
    if (std::ranges::all_of(a, [](std::uint8_t x) { return x == 0; })) return std::nullopt;
    std::vector<bool> written(a.size());
    for (const formats::ne::InternalPlace& p : original.internal_places(was))
        for (std::uint32_t i = p.site; i < p.site + (p.source == 5 ? 2u : 4u) && i < a.size(); ++i) written[i] = true;
    for (std::size_t from = 0; from + a.size() <= b.size(); ++from) {
        std::size_t i = 0;
        while (i < a.size() && (written[i] || a[i] == b[from + i])) ++i;
        if (i == a.size()) return static_cast<std::uint32_t>(from);
    }
    return std::nullopt;
}

// Names the texts in a code segment whose address the function can have: NETDI, CTL3DV2 and others keep texts beside their code or in a code segment of their own, and
// the C of some gives the address of one as a plain number, of others as a name. The number is right only while the build has the same text there, the name wherever
// that puts it. `with_code`: the segments that hold functions; in another, whatever ends in a zero is a text, however short.
void name_texts(const TextSide& original, const TextSide& ours, const std::set<std::uint32_t>& with_code) {
    const auto text_at = [&with_code](const formats::ne::Module& m, const std::vector<formats::ne::Segment>& segments, std::uint32_t segment, std::uint32_t at) -> std::optional<std::string> {
        constexpr std::uint32_t kLeast = 3, kMost = 1024;
        if (segment > segments.size()) return std::nullopt;
        const formats::ne::Segment& s = segments[segment - 1];
        if (s.file_offset == 0 || s.file_offset + s.length > m.data().size()) return std::nullopt;
        const bool beside_code = with_code.contains(segment);
        const ByteView bytes = m.data().subspan(s.file_offset, s.length);
        std::string out;
        for (std::uint32_t i = at; i < bytes.size() && i - at < kMost; ++i) {
            const std::uint8_t b = bytes[i];
            if (b == 0) return !beside_code || out.size() >= kLeast ? std::optional<std::string>("the text '" + out + "'") : std::nullopt;
            if (b != '\t' && b != '\r' && b != '\n' && (b < 0x20 || (beside_code && b > 0x7E))) break;
            out += static_cast<char>(b);
        }
        return std::nullopt;
    };
    const std::vector<formats::ne::Segment> was = original.module.segments(), is = ours.module.segments();
    const std::set<std::uint32_t> theirs = numbers_in(original), mine = numbers_in(ours);
    for (std::uint32_t segment = 1; segment <= was.size(); ++segment) {
        if (was[segment - 1].is_data()) continue;
        std::set<std::string> named;
        for (const std::uint32_t at : theirs) {
            if (original.places.contains({segment, at})) continue;
            const std::optional<std::string> text = text_at(original.module, was, segment, at);
            if (!text) continue;
            named.insert(*text);
            original.places[{segment, at}] = original.texts[{segment, at}] = *text;
            // (a number our instructions do not have comes out of the data, which is the original's)
            if (!mine.contains(at) && ours.places.try_emplace({segment, at}, *text).second) ours.texts[{segment, at}] = *text;
        }
        for (const std::uint32_t at : mine) {
            const std::optional<std::string> text = named.empty() ? std::nullopt : text_at(ours.module, is, segment, at);
            if (text && named.contains(*text) && ours.places.try_emplace({segment, at}, *text).second) ours.texts[{segment, at}] = *text;
        }
        // (and what is no text there, a table: by its place, where the build has the whole segment)
        if (with_code.contains(segment) || segment > is.size()) continue;
        const std::uint32_t further = moved_whole(original.module, was[segment - 1], ours.module, is[segment - 1]).value_or(0);
        if (further == 0) continue;
        for (const std::uint32_t at : theirs) {
            if (at >= was[segment - 1].length || original.places.contains({segment, at})) continue;
            const std::string place = std::format("the data at {:x} of segment {}", at, segment);
            original.places[{segment, at}] = original.texts[{segment, at}] = place;
            for (const std::uint32_t there : {at + further, at})
                if (mine.contains(there) == (there != at) && ours.places.try_emplace({segment, there}, place).second) ours.texts[{segment, there}] = place;
        }
    }
}

// The functions CB_DIVERGE names (build --diverge): each input they differ on is written out whole, both sides beside each other.
bool diverge_asked(const std::string& name) {
    const std::optional<std::string> asked = env::get("CB_DIVERGE");
    if (!asked) return false;
    for (std::string_view n : text::split(*asked, ','))
        if (n == name) return true;
    return false;
}

// Whether an instruction loads ES or DS.
bool loads_segment(std::string_view insn) {
    for (const std::string_view start : {"mov es, ", "mov ds, ", "les ", "lds ", "pop es", "pop ds"})
        if (insn.starts_with(start)) return true;
    return false;
}

// One side of a run as the divergence report shows it: how it ended (and where, for a fault), its result, its calls, what it left in the data
// segment, and the last places it ran, by segment and offset.
std::string diverge_side(std::string_view title, const emulate::Run& r, const GatePrint& p) {
    std::string out = std::format("--- {} ---\n", title);
    const auto trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&r.raw);
    const w16::Trace16* t = trace != nullptr ? trace->get() : nullptr;
    const auto place = [&](std::uint64_t at) {
        if (t != nullptr) {
            const std::vector<std::uint32_t>& bases = t->layout.segment_bases;
            for (std::size_t i = 0; i < bases.size(); ++i)
                if (at >= bases[i] && at < static_cast<std::uint64_t>(bases[i]) + 0x10000) return std::format("{}:{:04X}", i + 1, at - bases[i]);
        }
        return std::format("@{:X}", at);
    };
    out += std::format("ends     {}", p.exit);
    if (t != nullptr && t->fault) {
        out += std::format(" at {:04X}:{:04X}", t->fault->cs, t->fault->eip);
        if (t->fault->insn) out += " (" + *t->fault->insn + ")";
        out += " bytes " + t->fault->bytes;
    }
    if (t != nullptr && !t->fault_text.empty()) out += " -- " + t->fault_text;
    out += "\n";
    static constexpr std::array<const char*, 5> kKinds = {"absent", "number", "DS", "none", "byte"};
    out += std::format("result   {} {:#x}", kKinds[static_cast<std::size_t>(p.result_kind)], p.result);
    if (p.pop) out += std::format(", removes {}", *p.pop);
    if (p.kept) out += std::format(", keeps SI {} DI {} DS {}", (*p.kept)[0], (*p.kept)[1], (*p.kept)[2]);
    out += "\n";
    out += std::format("calls    {}\n", p.calls.empty() ? std::string("(none)") : text::join(p.calls, "\n         "));
    std::string data;
    for (const auto& [off, byte] : p.data) data += std::format(" {:04X}={:02X}", off, byte);
    out += std::format("data    {}\n", data.empty() ? std::string(" (unchanged)") : data);
    if (!p.far.empty()) out += std::format("far      {} bytes written outside the data segment and stack\n", p.far.size());
    std::string path;
    const std::size_t from = r.path.size() > 40 ? r.path.size() - 40 : 0;
    for (std::size_t i = from; i < r.path.size(); ++i) path += " " + place(r.path[i]);
    out += std::format("last ran{}{}\n", from > 0 ? " ..." : "", path);
    return out;
}

// Writes `name`'s divergence on one input beside the image, diverge/<name>.txt (one file a function: the first input it differs on).
void diverge_write(const stdfs::path& image, const std::string& name, const std::string& input, const std::string& difference, const emulate::Run& orig,
                   const GatePrint& po, const emulate::Run& ours, const GatePrint& pu) {
    const stdfs::path folder = image.parent_path() / "diverge";
    std::error_code ec;
    stdfs::create_directories(folder, ec);
    const stdfs::path file = folder / (name + ".txt");
    std::string text = std::format("{}: {}\n{}\n\n", name, input, difference);
    text += diverge_side("the original", orig, po) + "\n" + diverge_side("ours (its C)", ours, pu);
    fs::write_text(file, text);
    std::fputs(std::format("{}: how it differs is in {}\n", name, fs::to_text(file)).c_str(), stderr);
}

// The runs of a function that takes arguments in registers, with other values there: every run else enters it with the same three words, and GDI's 34:134A,
// which takes a count in AX, was only ever asked about 32,343 points -- its C, which refused every point, "agreed", and no page was printed.
std::vector<Vector16> register_runs(const w16::Callees& callees, const core16::SegOff& at, std::span<const Vector16> varied) {
    std::vector<Vector16> out;
    const auto own = callees.find(at);
    if (own == callees.end() || (own->second.ax | own->second.dx | own->second.bx) == 0) return out;
    const auto with = [&](Vector16 v, std::uint16_t ax, std::uint16_t dx, std::uint16_t bx) {
        const auto put = [](std::uint16_t mark, std::uint16_t value, std::uint16_t bits) { return static_cast<std::uint16_t>((mark & ~bits) | (value & bits)); };
        v.registers = {put(w16::kEntryAx, ax, own->second.ax), put(w16::kEntryDx, dx, own->second.dx), put(w16::kEntryBx, bx, own->second.bx)};
        out.push_back(std::move(v));
    };
    // (the first four are the explorer's too: a count of 2 or 3, a near pointer in BX, a far one in DX:AX, one with its words the other way round)
    constexpr std::uint16_t sel = w16::kSafeSelector;
    static constexpr std::array<std::array<std::uint16_t, 3>, 8> kSome = {{{2, 3, 0x0420}, {0x0440, sel, 3}, {3, 0x0480, 2}, {sel, 0x04A0, 0x0460},
                                                                          {0, 0, 0}, {0xFFFF, 0xFFFF, 0xFFFF}, {1, sel, 0x0500}, {0x8001, 0x7FFF, 0x0300}}};
    const std::vector<Vector16> fixed = lanes::win16_vectors();
    for (const std::size_t pointers : {6, 7})   // (its other arguments far pointers, in both orders)
        for (const auto& [ax, dx, bx] : kSome) with(fixed[pointers], ax, dx, bx);
    std::uint32_t h = 0x9E3779B1u;
    const auto word = [&h] {
        h = h * 1664525u + 1013904223u;
        const std::uint32_t kind = h >> 29, some = (h >> 8) & 0xFFFF;
        return static_cast<std::uint16_t>(kind < 2 ? sel : kind < 5 ? some & 0x0F : some & 0x7FFE);
    };
    for (std::size_t i = 0; i < varied.size() && i < 24; ++i) {
        const std::uint16_t ax = word(), dx = word(), bx = word();
        with(varied[i], ax, dx, bx);
    }
    return out;
}

std::vector<Isolated16Answer> iso_run_share(const IsoShare& s, const std::vector<std::string>& names) {
    std::vector<Isolated16Answer> answers;
    emulate::native_trace::Governor governor;
    w16::Environment env = s.spec.environment ? s.spec.environment(governor, s.original) : w16::Environment{};
    env.governor = &governor;
    w16::Runner runner(env);
    const formats::ne::Module nef = formats::ne::Module::open_file(s.original);
    const std::vector<formats::ne::Segment> segments = nef.segments();
    const unsigned auto_seg = nef.header().autodata_segment;
    const formats::ne::Segment* seg = auto_seg >= 1 && auto_seg <= segments.size() ? &segments[auto_seg - 1] : nullptr;   // (a driver may have none)
    const Bytes data = seg != nullptr && seg->file_offset != 0 ? runner.relocated_data(s.original) : Bytes();   // (fixed up, as loaded)
    // (and the scattered inputs once more over a data segment whose zeros are a pattern, the same on both sides: much of it is zeros at load, and a C function
    // reading the global beside the one it should read the zero beside a zero)
    Bytes noisy = data;
    for (std::size_t i = 0; i < noisy.size(); ++i)
        if (noisy[i] == 0) noisy[i] = static_cast<std::uint8_t>((((static_cast<std::uint64_t>(i) * 0x9E3779B1ULL) >> 13) & 0xFF) | 1);
    std::vector<Vector16> noisy_runs;
    if (!data.empty()) {
        const std::vector<Vector16> fixed = lanes::win16_vectors();
        for (std::size_t i = fixed.size() - 4; i < fixed.size(); ++i) {
            Vector16 v = fixed[i];
            v.noisy = true;
            noisy_runs.push_back(std::move(v));
        }
    }
    // (and runs in which the calls answer differently from one another, with something behind every far pointer. A callee's answer is else a number never 0
    // and an unmodelled Windows call's always 0, so what follows `if (sub_x() == 0)` ran in no function, and a loop over a list a far pointer leads to
    // -- SUWIN's 4:2406, whose C compared strings through the wrong segment -- in few)
    std::vector<Vector16> varied_runs;
    if (!env::flag("CB_NO_VARIED")) {
        // The arguments, pushed in order: far pointers (selector, offset) from the last word back, the same a word off, and a mixture. The last word pushed is
        // the first a function finds; a word that is no selector, loaded as one, ends the run.
        const std::size_t count = lanes::win16_vectors().front().args.size();
        for (std::uint32_t k = 0; k < 48; ++k) {
            const Bytes words = behind_pointers(k + 101);
            Vector16 v;
            for (std::size_t i = 0; i < count; ++i) {
                // (never 0: a null pointer read before it is tested -- SUWIN's 4:4504 -- faults on the machine, and here does not; the inputs of zeros have it)
                const std::int64_t some = std::max(1, words[2 * i] | words[2 * i + 1] << 8);
                const std::int64_t place = ((words[2 * i + 64] | words[2 * i + 65] << 8) * 37 + 0x100) & 0x7FFE;
                const bool selector_here = (count - i) % 2 == (k % 3 == 0 ? 0 : 1);
                v.args.push_back(k % 3 == 2 ? some : selector_here ? std::int64_t{k / 3 % 2 != 0 && (count - i) / 2 % 2 != 0 ? w16::kOtherSelector : w16::kSafeSelector} : place);
            }
            v.vary = k + 1;
            v.noisy = !data.empty() && k % 2 == 1;
            v.guided = true;
            v.mem.push_back({w16::kScratchBase, behind_pointers(k + 1)});
            v.mem.push_back({w16::kOtherBase, behind_pointers(k + 201)});
            varied_runs.push_back(std::move(v));
        }
    }
    // (where the original's data ends and its segment ends: past them both sides hold the same)
    std::optional<w16::DataEnd> data_end;
    if (seg != nullptr) {
        const std::uint32_t end = std::max(seg->length, seg->min_alloc);
        data_end = w16::DataEnd{seg->length, end != 0 ? end : 0x10000};
    }
    // (functions both sides know by name: a data symbol -- the build's codebreaker_data at DS:0 -- or a name only one side's map has would make "0, DS" a
    // pointer on one side alone)
    Places places_orig = s.code_data.original, places_ours = s.code_data.built;
    for (const auto& [n, fn] : s.tables.funcs) {
        const auto o = s.tables.place.find(n);
        const auto b = s.ours.find(n);
        if (o == s.tables.place.end() || b == s.ours.end()) continue;
        places_orig[{o->second.seg, o->second.off}] = n;
        places_ours[{b->second.seg, b->second.off}] = n;
    }
    for (const auto& [offset, api] : runner.import_places(s.original)) places_orig[{kImports, offset}] = "api " + api;
    for (const auto& [offset, api] : runner.import_places(s.image)) places_ours[{kImports, offset}] = "api " + api;
    // The build's code of the function at a place: up to the next one its map names.
    std::set<std::pair<std::uint32_t, std::uint32_t>> built_starts;
    for (const auto& [n, at] : s.ours) built_starts.emplace(at.seg, at.off);
    const auto ours_code = [built = formats::ne::Module::open_file(s.image), built_starts](std::uint32_t segment, std::uint32_t offset) {
        const auto& all = built.segments();
        if (segment < 1 || segment > all.size()) return Bytes();
        const formats::ne::Segment& sg = all[segment - 1];
        const auto next = built_starts.upper_bound({segment, offset});
        const std::uint64_t end = std::min<std::uint64_t>(next != built_starts.end() && next->first == segment ? next->second : sg.length, sg.length);
        const std::uint64_t from = std::uint64_t{sg.file_offset} + offset;
        if (sg.file_offset == 0 || offset >= end || from + (end - offset) > built.data().size()) return Bytes();
        const ByteView bytes = built.data().subspan(from, end - offset);
        return Bytes(bytes.begin(), bytes.end());
    };
    // Our C runs over the original's data, where a pointer to one of the module's functions holds the original's place for it: in ours that is the middle of
    // something else, or the padding between two functions (SETUPX's 22:756C calls the function its table names; 20 of its functions "faulted" so). So
    // each such pointer names, in ours, the function where the build put it; and the pattern over the zeros leaves the pointers whole, on both sides.
    std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> built_at;
    for (const auto& [at, n] : places_ours) built_at.emplace(n, at);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> moved;   // (where in the data, the offset it holds in ours)
    std::vector<std::pair<std::uint32_t, core16::SegOff>> moved_from;   // (... and the place it holds in the original)
    if (!data.empty())
        for (const formats::ne::InternalPlace& p : nef.internal_places(*seg)) {
            const std::uint32_t size = p.source == 5 ? 2 : 4;
            if (p.site + size > data.size()) continue;
            std::copy_n(data.begin() + p.site, size, noisy.begin() + p.site);
            const auto known = places_orig.find({p.segment, data[p.site] | static_cast<std::uint32_t>(data[p.site + 1]) << 8});
            if (known == places_orig.end()) continue;
            const auto built = built_at.find(known->second);
            if (built == built_at.end() || built->second.first != p.segment) continue;
            moved.emplace_back(p.site, built->second.second);
            moved_from.emplace_back(p.site, core16::SegOff{known->first.first, known->first.second});
        }
    // (and the words of a table of near code pointers, which no relocation marks)
    if (!data.empty()) {
        std::set<core16::SegOff> starts;
        for (const auto& [n, at] : s.tables.place) starts.insert(at);
        for (const auto& [site, place] : decompile::describe::near_code_tables(nef, starts).sites) {
            const auto known = places_orig.find({static_cast<std::uint32_t>(place.seg), static_cast<std::uint32_t>(place.off)});
            const auto built = known == places_orig.end() ? built_at.end() : built_at.find(known->second);
            if (built == built_at.end() || built->second.first != static_cast<std::uint32_t>(place.seg)) continue;
            moved.emplace_back(site, built->second.second);
            moved_from.emplace_back(site, place);
        }
    }
    // (the bytes of those pointers that are 0 on one side alone, where a text read on over them ends on that side; and the byte before each such pointer, where
    // it can end on both)
    std::set<std::uint32_t> ends_one_text, before_pointers;
    for (const auto& [site, off] : moved)
        for (std::uint32_t i = 0; i < 2; ++i)
            if ((data[site + i] == 0) != (((off >> (8 * i)) & 0xFF) == 0)) {
                ends_one_text.insert(site + i);
                if (site > 0) before_pointers.insert(site - 1);
            }
    if (!before_pointers.empty())
        for (const formats::ne::InternalPlace& p : nef.internal_places(*seg))
            for (std::uint32_t i = 0; i < (p.source == 5 ? 2u : 4u); ++i) before_pointers.erase(p.site + i);
    // (which of the module's functions a judged one can store or pass the address of: those whose address the data holds, its own instructions, or data in its
    // segment that C reads. DEFRAG's 4:99C8 passes 0 and, beside it, segment 3's selector on, which is no pointer to the function at 3:0000 -- in the rebuild
    // another one is there. PIFMGR's ENUMPROPERTYSHEETS takes its dialogs' functions from a table before it, and was refused for where the build has them)
    const std::map<core16::SegOff, std::vector<core16::SegOff>> code_places = runner.code_places(s.original);
    std::set<core16::SegOff> in_data;
    for (const auto& [site, off] : moved_from) in_data.insert(off);
    std::set<std::pair<std::uint32_t, core16::SegOff>> in_tables;   // (a code segment, and what the data in it that C reads names)
    for (std::uint32_t n = 1; n <= segments.size(); ++n)
        if (const auto held = s.code_data.original.lower_bound({n, 0}); held != s.code_data.original.end() && held->first.first == n)
            for (const formats::ne::InternalPlace& p : nef.internal_places(segments[n - 1]))
                if (s.code_data.original.contains({n, p.site})) in_tables.emplace(n, core16::SegOff{p.segment, p.offset});
    const auto handed_out_in = [&](std::uint32_t segment, const lanes::CodeSpan& span) {
        std::set<std::string> out;
        for (const auto& [n, at] : s.tables.place) {
            const auto found = code_places.find(at);
            const bool here = found != code_places.end() && std::ranges::any_of(found->second, [&](const core16::SegOff& p) {
                return p.seg >= 1 && p.seg <= segments.size() && (segments[p.seg - 1].is_data() || (p.seg == segment && p.off >= span.start && p.off < span.end));
            });
            if (here || in_data.contains(at) || in_tables.contains({segment, at})) out.insert(n);
        }
        return out;
    };
    Bytes data_ours = data, noisy_ours = noisy;
    for (const auto& [site, off] : moved)
        for (Bytes* const image : {&data_ours, &noisy_ours}) {
            (*image)[site] = static_cast<std::uint8_t>(off);
            (*image)[site + 1] = static_cast<std::uint8_t>(off >> 8);
        }
    w16::ProbeOptions base_orig, base_ours;
    base_orig.pushed = base_ours.pushed = s.pushed;
    std::map<std::string, decompile::describe::RegisterArguments> register_arguments;   // (what each function takes in registers)
    const auto callees_of = [&](const std::map<std::string, core16::SegOff>& where) {
        w16::Callees out;
        for (const auto& [n, fn] : s.tables.funcs) {
            const auto at = where.find(n);
            if (at == where.end()) continue;
            out[at->second] = w16::Callee{n, fn.removes >= 0 ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(fn.removes)) : std::nullopt, fn.far};
        }
        return out;
    };
    // (chained: the module's other functions run for real on both sides -- what one function leaves for another, through the stack, registers or memory, is
    // then seen)
    if (!s.chain) {
        base_orig.callees = callees_of(s.tables.place);
        base_ours.callees = callees_of(s.ours);
        // (Windows 1.x's frame helper runs for real, on both sides: a function framed by it begins `call helper / db locals, arguments`, and
        // the helper calls the function's body -- answered as a call, the body never ran: USER's 35 functions framed by TEXT_NEARFRAME, 1:885C,
        // "differed" from C that made its own frame.
        // Microsoft C's stack probe is answered with the room it makes: as any other call it made none, and the function's pushes went over its locals)
        const auto run_helpers = [](w16::Callees& callees, const formats::ne::Module& m) {
            const std::vector<formats::ne::Segment> segs = m.segments();
            for (auto it = callees.begin(); it != callees.end();) {
                const formats::ne::Segment* cs = it->first.seg >= 1 && it->first.seg <= segs.size() ? &segs[it->first.seg - 1] : nullptr;
                const bool code = cs != nullptr && !cs->is_data() && cs->file_offset != 0 && cs->file_offset + cs->length <= m.data().size();
                const ByteView bytes = code ? m.data().subspan(cs->file_offset, cs->length) : ByteView{};
                it->second.makes_room = decompile::describe::is_stack_probe(bytes, it->first.off);
                const bool helper = decompile::describe::is_frame_helper(bytes, it->first.off);
                it = helper ? callees.erase(it) : std::next(it);
            }
        };
        run_helpers(base_orig.callees, nef);
        run_helpers(base_ours.callees, formats::ne::Module::open_file(s.image));
        // (what a function that leaves its arguments to its caller takes, from the original's own calls of it: both sides' calls are then told with them, and
        // the place in the caller's frame one hands it is filled. SUWIN's sub_2_410C was shown with none, whatever it was given)
        const std::map<core16::SegOff, std::uint32_t> cleaned = runner.cleaned_after(s.original);
        for (const auto& [n, fn] : s.tables.funcs) {
            const auto o = s.tables.place.find(n);
            if (fn.removes != 0 || o == s.tables.place.end()) continue;
            const auto bytes = cleaned.find(o->second);
            if (bytes == cleaned.end()) continue;
            for (w16::Callees* callees : {&base_orig.callees, &base_ours.callees})
                for (auto& [at, callee] : *callees)
                    if (callee.name == n) callee.takes = bytes->second;
        }
        // (and what one takes in registers, from its own start in the original: SUWIN's 7:0056 hands 7:0000 each character in AL. Its C passed none, the
        // two "agreed", no name had a dot, and Setup lost MSDOS.SYS)
        std::map<std::uint32_t, decompile::describe::Code16> code_of;
        std::map<std::string, std::uint32_t> in_bytes;   // (a char argument's upper half is what the caller's register held: no C gives it)
        for (const formats::ne::Segment& cs : segments)
            if (!cs.is_data() && cs.file_offset != 0 && cs.file_offset + cs.length <= nef.data().size()) {
                const ByteView bytes = nef.data().subspan(cs.file_offset, cs.length);
                code_of.emplace(cs.index, decompile::describe::Code16(Bytes(bytes.begin(), bytes.end())));
            }
        std::set<std::string> gives_service;             // (a driver's entry: SETUPX's 5:0000, NETDI's 10:0000)
        for (const auto& [n, place] : s.tables.place) {
            const auto code = code_of.find(place.seg);
            const auto asks = code == code_of.end() ? std::nullopt : decompile::describe::driver_service(code->second.bytes(), place.off);
            if (!asks) continue;
            for (const auto& [g, at] : s.tables.place)
                if (at.seg == place.seg && at.off == asks->getter) gives_service.insert(g);
        }
        std::map<std::string, std::uint32_t> byte_out;   // (a byte handed over to be set: SYSDETMG's 4:02BC has three side by side in its frame)
        for (const auto& [n, fn] : s.tables.funcs) {
            const auto o = s.tables.place.find(n);
            if (o == s.tables.place.end()) continue;
            const auto code = code_of.find(o->second.seg);
            if (code == code_of.end()) continue;
            if (const std::uint32_t words = decompile::describe::byte_written_words(code->second, o->second.off, fn.far)) byte_out.emplace(n, words);
            if (const std::uint32_t bytes = decompile::describe::byte_argument_words(code->second, o->second.off, fn.far)) in_bytes.emplace(n, bytes);
            if ((fn.far && decompile::describe::windows_far_prologue(code->second.bytes(), o->second.off))) continue;
            const auto taken = decompile::describe::register_argument_bits(code->second, o->second.off);
            if (taken.any()) register_arguments.emplace(n, taken);
        }
        for (w16::Callees* callees : {&base_orig.callees, &base_ours.callees})
            for (auto& [at, callee] : *callees) {
                if (const auto it = in_bytes.find(callee.name); it != in_bytes.end()) callee.bytes = it->second;
                if (const auto it = byte_out.find(callee.name); it != byte_out.end()) callee.writes_byte = it->second;
                callee.gives_service = gives_service.contains(callee.name);
                if (const auto it = register_arguments.find(callee.name); it != register_arguments.end()) {
                    callee.ax = it->second.ax;
                    callee.dx = it->second.dx;
                    callee.bx = it->second.bx;
                }
            }
    }
    base_orig.insn_cap = base_ours.insn_cap = s.chain ? 200000 : 20000;
    base_orig.data_end = base_ours.data_end = data_end;
    // An application's stack is in its data segment, and its code reads a local through DS as well as SS (SUWIN's 1:24BA copies a RECT with movsw, its 2:7DDE
    // walks a table with lodsw): with a stack apart, the original read what the data segment has at the local's offset. (A library's caller has the stack.)
    constexpr std::uint16_t kLibrary = 0x8000;
    const bool stack_in_data = auto_seg != 0 && (nef.header().flags & kLibrary) == 0 && nef.header().ss_sp >> 16 == auto_seg;
    const bool shared_stack = auto_seg != 0 && (nef.header().flags & kLibrary) == 0 && data_end && data_end->segment_end <= 0xE000;
    const std::uint32_t stack_from = shared_stack ? std::max(w16::kSharedStackLow, (data_end->segment_end + 15) & ~15u) : 0x8000;
    base_orig.data_place = base_ours.data_place = shared_stack ? w16::DataPlace::Stack : w16::DataPlace::Apart;
    base_orig.interrupts = base_ours.interrupts = true;
    base_orig.lengths_fit = base_ours.lengths_fit = true;
    for (const auto& [name, at] : s.ours)
        if (name.starts_with("codebreaker_int")) base_ours.interrupt_routines.emplace_back(at.seg, at.off);

    // A recorded call's context for one side: the module's own code its far pointers reach (a callback in the recorded memory) sent to that side's function of
    // the same name.
    std::map<std::pair<const w16::RecordedCall*, bool>, std::shared_ptr<const w16::RecordedCall>> sided;
    const auto side_context = [&](const std::shared_ptr<const w16::RecordedCall>& c, bool original_side) -> std::shared_ptr<const w16::RecordedCall> {
        if (!c || c->own.empty()) return c;
        auto& kept = sided[{c.get(), original_side}];
        if (!kept) {
            auto copy = std::make_shared<w16::RecordedCall>(*c);
            const auto& where = original_side ? s.tables.place : s.ours;
            for (const auto& [n, fn] : s.tables.funcs) {
                const auto o = s.tables.place.find(n);
                const auto b = s.ours.find(n);
                if (o == s.tables.place.end() || b == s.ours.end() || where.find(n) == where.end()) continue;
                copy->redirect[{o->second.seg, o->second.off}] = w16::Redirect{where.at(n).seg, where.at(n).off, n};
            }
            kept = copy;
        }
        return kept;
    };

    // What each side's calls take off, by the instruction; and its code segments, each read once.
    const formats::ne::Module built_module = formats::ne::Module::open_file(s.image);
    struct SideCode {
        const formats::ne::Module& module;
        const w16::Callees callees;
        const std::map<core16::SegOff, w16::Runner::FarCall> far;
        std::map<std::uint32_t, decompile::describe::Code16> code;
    };
    SideCode code_orig{nef, callees_of(s.tables.place), runner.far_calls(s.original), {}}, code_ours{built_module, callees_of(s.ours), runner.far_calls(s.image), {}};
    const auto side_code = [](SideCode& side, std::uint32_t segment) -> const decompile::describe::Code16& {
        const auto known = side.code.find(segment);
        if (known != side.code.end()) return known->second;
        const std::vector<formats::ne::Segment> all = side.module.segments();
        ByteView bytes;
        if (segment >= 1 && segment <= all.size() && all[segment - 1].file_offset != 0 && all[segment - 1].file_offset + all[segment - 1].length <= side.module.data().size())
            bytes = side.module.data().subspan(all[segment - 1].file_offset, all[segment - 1].length);
        return side.code.emplace(segment, decompile::describe::Code16(Bytes(bytes.begin(), bytes.end()))).first->second;
    };
    const auto pointer_sites = [&](SideCode& side, std::uint32_t segment, std::uint32_t from, std::uint32_t end) {
        const decompile::describe::Code16& code = side_code(side, segment);
        std::set<std::int64_t> cases;
        const std::vector<decompile::describe::Insn> body = decompile::describe::function_code(code, from, std::min<std::int64_t>(end, code.size()), true, &cases);
        return PointerCalls(body, [&](const decompile::describe::Insn& i) {
            CalledAt out;
            core16::SegOff to{segment, 0x10000};
            if (i.bytes[0] == 0x9A) {
                const auto at = side.far.find({segment, static_cast<std::uint32_t>(i.address)});
                if (at == side.far.end()) return out;
                if (!at->second.api.empty()) {
                    std::optional<std::uint32_t> bytes = env.argument_bytes ? env.argument_bytes(at->second.api) : std::nullopt;
                    if (const auto pushed = !bytes && s.pushed ? s.pushed->find(at->second.api) : std::map<std::string, std::uint32_t>::const_iterator{}; !bytes && s.pushed && pushed != s.pushed->end()) bytes = pushed->second;
                    if (bytes) out.removes = *bytes / 2;
                    return out;
                }
                to = at->second.to;
            } else if (i.imm_first()) {
                to.off = static_cast<std::uint32_t>(i.first_imm() & 0xFFFF);
            }
            if (const auto callee = side.callees.find(to); callee != side.callees.end() && callee->second.removes) out.removes = *callee->second.removes / 2;
            out.makes_room = decompile::describe::is_stack_probe(side_code(side, to.seg).bytes(), to.off);
            return out;
        }, cases);
    };

    std::set<std::uint32_t> with_code;
    for (const auto& [n, at] : s.tables.place) with_code.insert(at.seg);

    // The imports the original names in a function, and in those it calls: ours may have any of them written out in its place.
    const ImportSites imports_orig(nef), imports_ours(built_module);
    std::set<core16::SegOff> starts;
    for (const auto& [n, at] : s.tables.place) starts.insert(at);
    const auto imports_reached = [&](core16::SegOff first) {
        std::set<std::string> out;
        std::set<core16::SegOff> seen{first};
        for (std::vector<core16::SegOff> level{first}; !level.empty();) {
            std::vector<core16::SegOff> next;
            for (const core16::SegOff at : level) {
                const decompile::describe::Code16& code = side_code(code_orig, at.seg);
                const auto behind = starts.upper_bound(at);
                const std::int64_t end = behind != starts.end() && behind->seg == at.seg ? std::min<std::int64_t>(behind->off, code.size()) : code.size();
                const std::vector<decompile::describe::Insn> body = decompile::describe::function_code(code, at.off, end, true);
                // (the whole of it: a segment's last instruction may be cut off in the file, as MSACM's 6:002A is)
                out.merge(imports_orig.within(at.seg, at.off, static_cast<std::uint32_t>(end)));
                for (const decompile::describe::Insn& i : body)   // (and a constant in the data that it reads may be written out)
                    for (const decompile::describe::Operand& o : i.operands)
                        if (o.kind == decompile::describe::OperandKind::Memory && o.base == 0 && o.index == 0 && auto_seg != 0) {
                            const auto place = static_cast<std::uint32_t>(o.disp & 0xFFFF);
                            out.merge(imports_orig.within(auto_seg, place, place + 4));
                        }
                for (const decompile::describe::Insn& i : body) {
                    core16::SegOff to{at.seg, 0x10000};
                    if (i.bytes[0] == 0x9A) {
                        const auto call = code_orig.far.find({at.seg, static_cast<std::uint32_t>(i.address)});
                        if (call == code_orig.far.end() || !call->second.api.empty()) continue;
                        to = call->second.to;
                    } else if ((i.bytes[0] == 0xE8 || i.in_group(decompile::describe::kGroupJump)) && i.imm_first()) {
                        to.off = static_cast<std::uint32_t>(i.first_imm() & 0xFFFF);
                    }
                    // (a jump may land within another: MSACM's 6:002A ends in the one behind it)
                    const auto after = starts.upper_bound(to);
                    if (after == starts.begin() || std::prev(after)->seg != to.seg || to.off > 0xFFFF) continue;
                    if (seen.insert(*std::prev(after)).second) next.push_back(*std::prev(after));
                }
            }
            level = std::move(next);
        }
        return out;
    };

    const std::set<std::string> wide_set(s.tables.wide.begin(), s.tables.wide.end());
    for (const std::string& name : names) {
        const auto fn = s.tables.funcs.find(name);
        const auto place = s.tables.place.find(name);
        const auto built = s.ours.find(name);
        if (place == s.tables.place.end() || built == s.ours.end() || fn == nullptr) {
            answers.push_back({name, store::Verdict::Inconclusive, "not found on both sides"});
            continue;
        }
        const bool far = fn->far;
        const bool wide = wide_set.contains(name);
        const bool declared_wide = std::ranges::binary_search(s.tables.declared_wide, name);
        const auto print_of = [&, byte = fn->byte](const emulate::Run& r, const Places& places) {
            GatePrint print = gate_print(r, wide, data.size(), places, stack_in_data);
            if (byte && print.result_kind == GatePrint::ResultKind::Number) {
                print.result_kind = GatePrint::ResultKind::Byte;
                print.result &= 0xFF;
            }
            return print;
        };
        const std::uint32_t oseg = place->second.seg, ooff = place->second.off, bseg = built->second.seg, boff = built->second.off;
        std::string why;
        // (and inputs aimed at what its own code tests: the constants it compares with)
        std::uint32_t later = 0x10000;
        for (const auto& [other, at] : s.tables.place)
            if (at.seg == oseg && at.off > ooff) later = std::min(later, at.off);
        const lanes::CodeSpan span{ooff, later};
        // (with the module's other functions run for real, or a call replayed from the running system, an address may come from anywhere)
        const std::set<std::string> handed_out = handed_out_in(oseg, span);
        Places orig_here = places_orig, ours_here = places_ours;
        if (!s.chain)
            for (Places* const places : {&orig_here, &ours_here})
                std::erase_if(*places, [&](const auto& p) { return s.tables.place.contains(p.second) && !handed_out.contains(p.second); });
        for (w16::Callees* const callees : {&base_orig.callees, &base_ours.callees})
            for (auto& [at, callee] : *callees) callee.handed_out = handed_out.contains(callee.name);
        const std::vector<Vector16> aimed = lanes::win16_directed(nef, oseg, span, 12);
        std::vector<Vector16> seeds = lanes::win16_vectors();
        seeds.insert(seeds.end(), aimed.begin(), aimed.end());
        // (and one that takes arguments in registers is entered with them there, too: with what those hold else -- the same three numbers on every run -- a far
        // pointer in DX:AX ended each at its first use, and a switch on AX went one way. NETDI's 14:00CE ran 9 of its 149 instructions)
        const auto takes = register_arguments.find(name);
        std::vector<Vector16> in_registers, varied_in_registers;
        if (takes != register_arguments.end()) {
            for (const Vector16& v : seeds) in_registers.push_back(lanes::win16_in_registers(v, takes->second));
            for (const Vector16& v : varied_runs) varied_in_registers.push_back(lanes::win16_in_registers(v, takes->second));
        }
        const std::vector<Vector16> other_registers = register_runs(base_orig.callees, core16::SegOff{oseg, ooff}, varied_runs);
        Bytes code;
        if (oseg >= 1 && oseg <= segments.size() && segments[oseg - 1].file_offset < nef.data().size()) {
            const formats::ne::Segment& sg = segments[oseg - 1];
            const ByteView bytes = nef.data().subspan(sg.file_offset, std::min<std::uint64_t>(sg.length, nef.data().size() - sg.file_offset));
            code.assign(bytes.begin(), bytes.end());
        }
        const Bytes code_bytes = code;
        const auto span_of = [](ByteView bytes, std::size_t from, std::size_t to) { return bytes.subspan(std::min(from, bytes.size()), std::min(to, bytes.size()) - std::min(from, bytes.size())); };
        const FrameUse frame_orig = frame_use(span_of(code_bytes, span.start, span.end));
        const Bytes built_bytes = ours_code(bseg, boff);
        const FrameUse frame_ours = frame_use(built_bytes);
        const PointerCalls pointers_orig = pointer_sites(code_orig, oseg, span.start, span.end);
        const PointerCalls pointers_ours = pointer_sites(code_ours, bseg, boff, boff + static_cast<std::uint32_t>(built_bytes.size()));
        base_orig.watched = pointers_orig.places();
        base_ours.watched = pointers_ours.places();
        const std::uint32_t built_end = boff + static_cast<std::uint32_t>(built_bytes.size());
        const auto body_of = [&](SideCode& side, std::uint32_t segment, std::uint32_t from, std::uint32_t end) {
            const decompile::describe::Code16& all = side_code(side, segment);
            return decompile::describe::function_code(all, from, std::min<std::int64_t>(end, all.size()), true);
        };
        const std::vector<decompile::describe::Insn> body_orig = body_of(code_orig, oseg, span.start, span.end), body_ours = body_of(code_ours, bseg, boff, built_end);
        std::vector<decompile::describe::Insn> run_ours;
        for (const std::vector<bool> met = reached(body_ours, {}); const decompile::describe::Insn& i : body_ours)
            if (met[static_cast<std::size_t>(&i - body_ours.data())]) run_ours.push_back(i);
        // (an import ours alone names is a number taken for its address: both run alike here, TAPI's LINEOPEN passed with one for its D000h)
        if (const std::set<std::string> named = imports_ours.of(bseg, run_ours); foreign_import(named, imports_orig.within(oseg, ooff, static_cast<std::uint32_t>(span.end)), {})) {
            std::set<std::int64_t> numbers;
            for (const decompile::describe::Insn& i : body_orig)
                for (const decompile::describe::Operand& o : i.operands)
                    if (o.kind == decompile::describe::OperandKind::Immediate) numbers.insert(o.imm);
            if (const auto foreign = foreign_import(named, imports_reached({oseg, ooff}), numbers)) {
                answers.push_back({name, store::Verdict::Divergent, "names an import the original does not: " + *foreign});
                continue;
            }
        }
        base_orig.texts.clear();
        base_ours.texts.clear();
        name_texts({nef, oseg, static_cast<std::uint32_t>(span.start), static_cast<std::uint32_t>(span.end), body_orig, orig_here, base_orig.texts},
                   {built_module, bseg, boff, built_end, body_ours, ours_here, base_ours.texts}, with_code);
        base_orig.argument_places = base_ours.argument_places = takes_argument_place(ByteView(code).subspan(std::min<std::size_t>(span.start, code.size())), span.end - span.start);
        lanes::JumpTable jumps(std::move(code), oseg);
        lanes::Win16Target original_target{s.original, oseg, ooff, !far, wide, span};
        lanes::Win16Target ours_target{s.image, bseg, boff, !far, wide, std::nullopt};

        // The original's side of a run: what it did, and the path its own jumps took (the explorer's seeds).
        struct Original {
            GatePrint print;
            concolic::Trail trail;
            std::vector<std::uint64_t> way;   // the instructions that ran, in order (of an export declared with four bytes)
            bool overran = false;       // it wrote over its own return address
            bool past_tables = false;   // it read its code segment outside the data the C has a copy of
        };
        std::map<std::size_t, concolic::Trail> trails;
        std::set<concolic::Trail::value_type> ways;   // the original's jumps on the inputs judged, each with the way it went
        struct Brought {
            Vector16 input;
            concolic::Trail trail;
            std::vector<std::pair<std::string, std::uint32_t>> answered;
        };
        std::vector<Brought> brought;   // the inputs judged on which the original returned and jumped a way it had not before
        // (whether a call of the original's leaves four bytes in DX:AX: an import the SDK declares so, or one of the module's functions whose C returns them or that is
        // declared so)
        const auto gives_four = [&](const decompile::describe::Insn& i) {
            core16::SegOff to{oseg, 0x10000};
            if (i.bytes[0] == 0x9A) {
                const auto call = code_orig.far.find({oseg, static_cast<std::uint32_t>(i.address)});
                if (call == code_orig.far.end()) return false;
                if (!call->second.api.empty()) return std::ranges::binary_search(s.tables.wide_imports, call->second.api);
                to = call->second.to;
            } else if (i.imm_first()) {
                to.off = static_cast<std::uint32_t>(i.first_imm() & 0xFFFF);
            }
            return std::ranges::any_of(s.tables.place, [&](const auto& p) { return p.second == to && (wide_set.contains(p.first) || std::ranges::binary_search(s.tables.declared_wide, p.first)); });
        };
        // (the build may hold the function's own instructions, as assembly: those leave in DX what the original does)
        const bool copied = std::ranges::equal(body_orig, run_ours, [](const decompile::describe::Insn& a, const decompile::describe::Insn& b) { return a.size == b.size && a.mn == b.mn; });
        bool high_half_left = false;
        std::set<std::uint32_t> pointed_known;   // the original's calls through a pointer whose arguments were compared
        std::set<std::uint64_t> last_path, agreed;   // the original's instructions: its last run's, and those of every run on which the two did the same
        std::shared_ptr<concolic::Exploration<Vector16>> exploration;
        std::vector<std::pair<Vector16, emulate::Run>> explored_runs;
        const std::vector<lanes::JumpTable::Table> tables = jumps.tables(span);
        using Case = std::pair<std::size_t, std::size_t>;   // (a table and one of its cases)
        std::map<Case, Vector16> arrived;   // the first input the original went there on
        std::set<Case> cases_judged;        // those it went to on an input both did the same on
        std::map<std::uint64_t, Vector16> words_read;   // the places where the original reads a word outside its code and its stack, each with an input it returns from
        std::size_t plain_runs = 0;   // (of them, the first: those from inputs without arguments in registers)

        // (build --diverge: the two runs of the input judged last, kept to be written out when they differ)
        const bool diverging = diverge_asked(name);
        emulate::Run last_orig, last_ours;
        std::shared_ptr<const w16::Trace16> orig_trace, ours_trace;   // the record of each side's last run
        std::optional<std::tuple<std::string, GatePrint, GatePrint>> last_same;   // (the input it did the most on, of those judged the same)
        std::uint32_t fill_salt = 0;     // (Setup::fill_salt)
        std::set<std::uint32_t> byte_locals;   // (Setup::byte_locals of the original's runs)
        std::uint32_t longer = 1;        // how many times as many instructions the original's runs may take now
        std::uint32_t patience = 1;      // (and what that is at the start of each input)
        bool unmoved = false;            // (our C over the original's data to the byte: its function pointers too)
        std::string ours_fault;          // the instruction our C's last run faulted on, if it did
        std::uint32_t fill_locals = 0;   // (Setup::fill_locals of the runs made now)
        w16::ProbeOptions::Fill fill_with{};   // (Setup::fill_with)
        const auto filling = [&](const w16::ProbeOptions& base) {
            w16::ProbeOptions o = base;
            o.fill_locals = fill_locals;
            o.fill_salt = fill_salt;
            o.fill_with = fill_with;
            return o;
        };
        // (a local of one byte that a callee is handed the address of: what the callee is taken to leave there is a byte in the build too, whose next local is
        // another -- NETDI's 42:05C0 has the last byte of its frame filled, and its C has a pointer beside it. The original's run says which: ours is told)
        const lanes::JumpTable::Outputs outputs = jumps.outputs(span, {});
        for (const auto& [below, words] : outputs)
            if (words.size() == 1 && words[0] == w16::Setup::Output::Byte) byte_locals.insert(below);
        // (and an input that names what calls leave in locals names what they left in the run it was found by: over other data the original goes another way, and
        // what it meets there is made up by the same rule and told as well. NETDI's 36:29D2 read a local nobody had filled, and was refused for what lay there)
        const auto names_locals = [](const Vector16& v) {
            return std::any_of(v.answers.begin(), v.answers.end(), [](const auto& a) { return a.first.find('>') != std::string::npos; });
        };
        const auto with_told = [&](Vector16 v) {
            const bool all = names_locals(v);
            // (a byte is left twice in a run that names locals, by each rule once, under one name: the original read the last, and ours was told the first. SUWIN's
            // 4:7688 was refused so with the original's own instructions in its place)
            if ((all || !byte_locals.empty()) && orig_trace != nullptr) {
                std::map<std::string, std::uint32_t> left_last;
                for (const auto& [call, left] : orig_trace->answered)
                    if (all ? call.find('>') != std::string::npos : call.ends_with("+0b")) left_last.insert_or_assign(call, left);
                for (const auto& [call, left] : left_last) v.answers.try_emplace(call, left);
            }
            if (orig_trace != nullptr)   // (and how long each text was said to be: the room for it is the original's)
                for (const auto& [call, length] : orig_trace->answered)
                    if (w16::gives_length(std::string_view(call).substr(0, call.rfind('#')))) v.answers.insert_or_assign(call + "=", length);
            return v;
        };
        const auto original_run = [&](const Vector16& input, const Bytes& dimg, const emulate::Run* ran) -> Original {
            Vector16 v = input;
            v.context = side_context(input.context, true);
            lanes::Win16Side side;
            side.data_image = dimg;
            emulate::Run r;
            if (ran != nullptr) r = *ran;
            else {
                w16::ProbeOptions options = fill_locals != 0 ? filling(base_orig) : base_orig;
                options.insn_cap *= longer;
                options.byte_locals = byte_locals;
                if (names_locals(v)) {
                    options.outputs = outputs;
                    options.output_kind = w16::Setup::OutputKind::Numbers;
                }
                r = runner.recorded(s.original, lanes::win16_run_options(options, original_target, v, side));
            }
            if (diverging) last_orig = r;
            Original out;
            out.print = print_of(r, input.context ? places_orig : orig_here);
            out.trail = jumps.trail(span, r.path);
            // (its own instructions, as offsets in the segment; a record that stopped growing does not have the last ones)
            constexpr std::size_t kMostRecorded = 20000;
            if (declared_wide && r.path.size() < kMostRecorded)
                for (const std::uint64_t base = w16::segment_base(oseg); const std::uint64_t a : r.path)
                    if (a >= base + span.start && a < base + span.end) out.way.push_back(a - base);
            last_path = std::set<std::uint64_t>(r.path.begin(), r.path.end());
            const auto* trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&r.raw);
            if (trace == nullptr || !*trace) return out;
            const w16::Trace16& t = **trace;
            orig_trace = *trace;
            out.overran = t.overran;
            const std::uint32_t segment = t.segment;
            const auto held = s.code_data.original.lower_bound({segment, 0});
            if (segment == 0 || segment > t.layout.segment_bases.size() || held == s.code_data.original.end() || held->first.first != segment) return out;
            const std::uint64_t base = t.layout.segment_bases[segment - 1];
            for (const auto& read : t.observed.mem_reads) {
                if (read.addr < base || read.addr >= base + 0x10000 || s.code_data.original.contains({segment, static_cast<std::uint32_t>(read.addr - base)})) continue;
                // (a jump through its own table reads that beside the code too)
                const auto at = read.pc;   // (an offset in the segment)
                const bool jumps_through = at + 2 < code_bytes.size() && code_bytes[at] == 0x2E && code_bytes[at + 1] == 0xFF && ((code_bytes[at + 2] >> 3) & 7) >= 4;
                if (!jumps_through) out.past_tables = true;
            }
            return out;
        };
        std::optional<GatePrint> by_original_names;   // the last run over the original's data, with the original's names for what it holds
        const auto ours_run = [&](const Vector16& input, const Bytes& dimg) -> GatePrint {
            Vector16 v = with_told(input);
            // (an input that names what the data holds, found over the original's, has the original's address where a pointer to a function is: in ours it is the
            // function's place there. DEFRAG calls 3:4542 through DS:080E, and the rebuild ran on in the middle of another function)
            for (w16::MemoryInit& m : v.mem) {
                const auto* at = std::get_if<w16::DataOffset>(&m.where);
                if (at == nullptr || unmoved) continue;
                for (const auto& [site, off] : moved) {
                    if (site < at->offset || site + 2 > at->offset + m.data.size()) continue;
                    std::uint8_t* const word = m.data.data() + (site - at->offset);
                    if (word[0] != data[site] || word[1] != data[site + 1]) continue;
                    word[0] = static_cast<std::uint8_t>(off);
                    word[1] = static_cast<std::uint8_t>(off >> 8);
                }
            }
            v.context = side_context(input.context, false);
            lanes::Win16Side side;
            side.data_image = unmoved ? (!dimg.empty() ? noisy : data) : !dimg.empty() ? noisy_ours : data_ours;   // (dimg: `noisy`, or nothing)
            w16::ProbeOptions options = fill_locals != 0 ? filling(base_ours) : base_ours;
            options.insn_cap *= longer;
            const emulate::Run r = runner.recorded(s.image, lanes::win16_run_options(options, ours_target, v, side));
            if (diverging) last_ours = r;
            const auto trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&r.raw);
            ours_trace = trace != nullptr ? *trace : nullptr;
            ours_fault = trace != nullptr && *trace && (*trace)->fault && (*trace)->fault->insn ? *(*trace)->fault->insn : std::string();
            by_original_names.reset();
            if (unmoved) by_original_names = print_of(r, input.context ? places_orig : orig_here);
            return print_of(r, input.context ? places_ours : ours_here);
        };

        // The same input with other bytes in the stack below its arguments and return. (Any two bits beside each other are, over the four salts, each of the four
        // things they can be: NETDI's 16:0F28 tests bits 5 and 6 of a byte, and over masks that never made them 1 and 0 it seemed not to mind.)
        const auto over_junk = [stack_from](const Vector16& v, std::uint32_t salt = 0) {
            Vector16 w = v;
            const std::uint32_t low = stack_from, high = 0xFFF0 - 2 * static_cast<std::uint32_t>(w.args.size()) - 4;
            constexpr std::uint8_t kMasks[] = {0x00, 0x6D, 0xB6, 0xDB};
            Bytes junk(high - low);
            for (std::uint32_t i = 0; i < junk.size(); ++i) junk[i] = static_cast<std::uint8_t>(0xA5 ^ ((low + i) * 7) ^ kMasks[salt % 4]);
            if (salt >= 4)   // (every two words a far pointer that can be read through)
                for (std::uint32_t i = 0; i < junk.size(); ++i) junk[i] = static_cast<std::uint8_t>(w16::kSafeSelector >> 8 * (i % 2));
            w.mem.push_back({static_cast<std::uint32_t>(w16::kStackBase + low), std::move(junk)});
            return w;
        };

        // Both sides once more over an input they differ on, with what a Windows function was handed in the frame filled -- when the original itself does
        // something else over other bytes in its frame: it reads what Windows would have put there (NETDI's 38:0B22 closes the key SURegOpenKey opened,
        // whose handle no stand-in writes: 0 in the original's untouched frame, the AX that made room for the local in ours). A word, then two: with the
        // first at which the original no longer minds its frame, whether the two agree there, over other bytes too; nullopt when it minds at each. Then a far pointer that
        // can be read through (the list NETDI's 39:0868 has from DIGetClassDevs and walks: at two made-up words the original faults), and a short text.
        const auto agree_filled = [&](const Vector16& v, const Bytes& dimg, const GatePrint& unfilled) -> std::optional<bool> {
            const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
            struct Restore {
                const std::function<void()> back;
                ~Restore() { back(); }
            } restore{[&] { fill_locals = fill_salt = 0, fill_with = {}, last_orig = kept_orig, last_ours = kept_ours; }};
            // (over a few fillings, each: a yes or no made of one bit is the same over the first by chance -- NETDI's 16:0F28 tests two bits of the flags
            // SUGetSetSetupFlags writes. A loop that goes on as long as the stand-in answers so is compared as far as both ran)
            constexpr std::uint32_t kSalts = 4;
            std::vector<Vector16> frames{v};
            for (std::uint32_t salt = 0; salt < kSalts; ++salt) frames.push_back(over_junk(v, salt));
            bool minds_unfilled = false;
            for (std::size_t k = 1; k < frames.size() && !minds_unfilled; ++k) minds_unfilled = gate_difference(unfilled, original_run(frames[k], dimg, nullptr).print).has_value();
            if (!minds_unfilled) return std::nullopt;
            using Fill = w16::ProbeOptions::Fill;
            for (const auto& [words, kind] : {std::pair{1u, Fill::Numbers}, {2u, Fill::Numbers}, {2u, Fill::FarPointer}, {2u, Fill::Text}}) {
                fill_locals = words;
                fill_with = kind;
                bool minds = false;
                for (fill_salt = 0; fill_salt < kSalts && !minds; ++fill_salt) {
                    const GatePrint first = original_run(v, dimg, nullptr).print;
                    // (one that faults later on faults with its frame filled too: SUWIN's 4:5C02, its last argument a pointer made of 1 and 2)
                    minds = first.exit != "ret" && first.exit != "truncated" && first.exit != unfilled.exit;
                    for (std::size_t k = 1; k < frames.size() && !minds; ++k) minds = gate_difference(first, original_run(frames[k], dimg, nullptr).print).has_value();
                }
                if (minds) continue;
                for (fill_salt = 0; fill_salt < kSalts; ++fill_salt) {
                    const GatePrint first = original_run(v, dimg, nullptr).print;
                    for (const std::size_t k : {std::size_t{0}, std::size_t{1} + fill_salt})
                        if (gate_difference(first, ours_run(frames[k], dimg))) return false;
                }
                return true;
            }
            return std::nullopt;
        };

        // Whether the results the two differ in are places in their frames, which each build lays out its own way: with the stack begun lower, each is lower by as
        // much. (NETDI's 36:38AE leaves the address of its buffer in AX when it finds nothing.)
        const auto both_give_a_local = [&](const Vector16& v, const Bytes& dimg, const GatePrint& a, const GatePrint& b) {
            const auto place = [](const GatePrint& p) { return p.exit == "ret" && p.result_kind == GatePrint::ResultKind::Number && 0xE000 <= (p.result & 0xFFFF) && (p.result & 0xFFFF) < 0xFFF0; };
            GatePrint same = b;
            same.result = a.result;
            if (!place(a) || !place(b) || gate_difference(a, same)) return false;
            for (const std::size_t more : {6u, 17u}) {
                Vector16 lower = v;
                lower.args.resize(lower.args.size() + more, 0);
                const std::int64_t by = 2 * static_cast<std::int64_t>(more);
                const GatePrint x = original_run(lower, dimg, nullptr).print, y = ours_run(lower, dimg);
                if (x.exit != "ret" || y.exit != "ret" || x.result != a.result - by || y.result != b.result - by) return false;
            }
            return true;
        };

        // The input with each answer that is the address of a local the call was handed -- picked because the original compares the two -- made the address of the
        // local ours hands it. (NETDI's 6:08E4 asks whether the text sub_16_0552 finds begins where its buffer does.) nullopt when there is none.
        const auto answers_with_our_locals = [&](const Vector16& v, const Bytes& dimg) -> std::optional<GatePrint> {
            const std::shared_ptr<const w16::Trace16> theirs = orig_trace;
            if (theirs == nullptr || ours_trace == nullptr) return std::nullopt;
            const auto handed = [](const w16::Trace16& t, std::string_view key) -> const w16::CalleeCall* {
                const std::size_t mark = key.rfind('#');
                std::size_t nth = mark == std::string_view::npos ? 0 : text::parse_int<std::size_t>(key.substr(mark + 1), 10).value_or(0);
                for (const w16::CalleeCall& c : t.calls_out)
                    if (c.name == key.substr(0, mark) && nth-- == 0) return &c;
                return nullptr;
            };
            Vector16 there = v;
            std::optional<GatePrint> out;
            for (const auto& [call, answer] : v.answers) {
                if (answer >> 16 != theirs->entry_regs.ss) continue;
                const w16::CalleeCall* x = handed(*theirs, call);
                const w16::CalleeCall* y = handed(*ours_trace, call);
                if (x == nullptr || y == nullptr) continue;
                for (std::size_t i = 0; i + 1 < std::min(x->args.size(), y->args.size()); ++i) {
                    if (x->args[i] != (answer & 0xFFFF) || x->args[i + 1] != theirs->entry_regs.ss || y->args[i + 1] != ours_trace->entry_regs.ss) continue;
                    there.answers[call] = static_cast<std::uint32_t>(y->args[i + 1]) << 16 | y->args[i];
                    out = ours_run(there, dimg);
                    break;
                }
            }
            return out;
        };

        bool original_returned = false;
        bool original_pops = false;    // the original has been seen to remove the bytes it is known to take
        // The inputs not judged, for the original writes over its own return address on them, or has a record over a segment's end, and the two differ: where it went, and the difference. What ours does
        // there may be a fault of its own, so the function passes only where a run on which both came to their ends went the same way.
        std::vector<std::pair<std::set<std::uint64_t>, std::string>> overruns;
        std::set<std::set<std::uint64_t>> ended;
        const auto in_function = [&](const std::set<std::uint64_t>& path) {
            std::set<std::uint64_t> out;
            if (orig_trace != nullptr)
                std::copy(path.lower_bound(orig_trace->code_base + std::uint64_t{ooff}), path.lower_bound(orig_trace->code_base + std::uint64_t{later}), std::inserter(out, out.end()));
            return out;
        };
        std::optional<std::string> faulting_difference;   // what the first run to fault on both sides left otherwise
        std::optional<std::string> cut_off;               // an input on which ours came to its frame through DS, and the original was cut off before it could be seen to or not
        bool original_keeps = false;   // the original has been seen to give SI, DI and DS back
        // Which case of a table a run of the original went to first, and when.
        const auto case_of = [&](const w16::Trace16& t, const lanes::JumpTable::Table& table) -> std::optional<std::pair<std::size_t, std::uint64_t>> {
            const std::uint64_t base = w16::segment_base(oseg);
            for (const auto& read : t.observed.mem_reads)
                if (read.pc == table.site && read.addr >= base + table.at && read.addr < base + table.at + 2 * table.cases.size())
                    return std::pair(static_cast<std::size_t>(read.addr - base - table.at) / 2, read.n);
            return std::nullopt;
        };
        const auto note_cases = [&](const Vector16& v, const w16::Trace16& t) {
            std::vector<Case> out;
            for (std::size_t i = 0; i < tables.size(); ++i)
                if (const auto went_to = case_of(t, tables[i])) {
                    out.emplace_back(i, went_to->first);
                    arrived.try_emplace(out.back(), v);
                }
            return out;
        };
        // (an address an input can set on both sides alike: in the data segment, or in one of the two behind made-up pointers)
        const auto settable = [&](const w16::Trace16& t, std::uint64_t address) -> std::optional<std::variant<std::uint32_t, w16::DataOffset>> {
            for (const std::uint32_t base : {w16::kScratchBase, w16::kOtherBase})
                if (address >= base && address < base + 0x10000ull) return static_cast<std::uint32_t>(address);
            if (!t.layout.data_base || address < *t.layout.data_base || address - *t.layout.data_base >= std::max<std::size_t>(data.size(), 1)) return std::nullopt;
            const std::uint32_t offset = static_cast<std::uint32_t>(address - *t.layout.data_base);
            for (const auto& [site, off] : moved)   // (a pointer to a function is another number in ours)
                if (offset + 1 >= site && offset < site + 4) return std::nullopt;
            return w16::DataOffset{offset};
        };
        const auto words_of = [&](const w16::Trace16& t) {
            std::set<std::uint64_t> out;   // (the instructions)
            const std::uint64_t base = w16::segment_base(oseg);
            for (const auto& read : t.observed.mem_reads) {
                const bool stack = read.addr >= w16::kStackBase && read.addr < w16::kStackBase + 0x10000ull, code = read.addr >= base && read.addr < base + 0x10000;
                if (read.size == 2 && read.value && read.pc >= span.start && read.pc < span.end && !stack && !code) out.insert(read.pc);
            }
            return out;
        };
        bool looked_up = false;   // the input judged last had the original ask GetProcAddress for a function
        // One input beside the other: nullopt to go on, else the verdict that ends it.
        const auto judge_one = [&](const Vector16& v, bool is_seed, std::size_t seed_index) -> std::optional<Isolated16Answer> {
            Original fa;
            GatePrint fb;
            std::set<std::uint64_t> went;
            std::set<std::uint64_t> words;
            std::vector<Case> cases;
            try {
                // (a call recorded in the running system keeps its data segment as it was then; a noisy input runs over the patterned data)
                static const Bytes kNone;
                const Bytes& dimg = v.noisy ? noisy : kNone;
                const emulate::Run* ran = nullptr;
                if (v.guided && v.vary == 0)
                    for (const auto& [made, record] : explored_runs)
                        if (iso_same_input(made, v)) {
                            ran = &record;
                            break;
                        }
                longer = patience;
                fa = original_run(v, dimg, ran);
                went = std::move(last_path);
                if (is_seed) trails[seed_index] = fa.trail;
                if (orig_trace != nullptr && !v.context) {
                    cases = note_cases(v, *orig_trace);
                    if (fa.print.exit == "ret") words = words_of(*orig_trace);
                }
                bool further = false;
                for (const auto& way : fa.trail) further |= ways.insert(way).second;
                if (further && fa.print.exit == "ret" && !v.context && orig_trace != nullptr) brought.push_back({v, fa.trail, orig_trace->answered});
                looked_up = std::any_of(fa.print.calls.begin(), fa.print.calls.end(), [](const std::string& c) { return c.find("KERNEL.@50(") != std::string::npos; });
                try {
                    fb = ours_run(v, dimg);
                } catch (const NotFoundError&) {
                    throw;
                } catch (const Error& e) {
                    // (the emulator falls over on ours alone, on an input the original returns from: its C went where the original does not -- it was
                    // no verdict, and the C was kept. SUWIN's sub_6_62D8 left nine words on the stack and returned to one of them)
                    if (fa.print.exit != "ret") throw;
                    const std::string fell = std::format("ends: original ret, ours could not be run on ({}: {})", e.kind(), e.what());
                    return Isolated16Answer{name, store::Verdict::Divergent, gate_input_text(v) + ": " + fell};
                }
            } catch (const NotFoundError&) {
                throw;
            } catch (const Error& e) {   // isolation boundary: the emulator itself fell over; the function goes on to its next input
                if (why.empty()) why = std::format("the emulator: {}: {}", e.kind(), e.what());
                return std::nullopt;
            }
            // An input on which the original writes over its own return address -- a text with no end copied into 128 bytes, NETDI's 16:068A -- is no behavior to
            // match: what lies in the way is the compiler's order of the locals. (Unless it returns on no input at all, and the two differ.)
            if (fa.overran && fa.print.exit != "ret") {
                if (const std::optional<std::string> d = gate_difference(fa.print, fb)) {
                    if (!faulting_difference) faulting_difference = gate_input_text(v) + ": " + *d;
                    overruns.emplace_back(in_function(went), "overruns its frame: " + gate_input_text(v) + ": " + *d);
                }
                return std::nullopt;
            }
            // (nor one that has a record over the end of a segment, FFFCh to 0007h: the original takes two words of it, one on each side, and goes on; the build
            // moves both at once, as Microsoft's compiler does too, and that faults. No caller has a record there. NETDI's 53:1ABC)
            if (fa.print.exit == "ret" && fb.exit == "fault" && !v.context && ours_trace != nullptr && ours_trace->observed.limit_fault && orig_trace != nullptr &&
                iso_goes_round(*orig_trace) && fb.calls.size() <= fa.print.calls.size() && std::equal(fb.calls.begin(), fb.calls.end(), fa.print.calls.begin())) {
                overruns.emplace_back(in_function(went), "a record over the end of a segment: " + gate_input_text(v) + ": ends: original ret, ours fault");
                return std::nullopt;
            }
            // (nor one on which it would, given the time: ours has written over its own already, and the original was cut off on the way there. NETDI's 5:12A8
            // adds a number to a text of 256 bytes for each of a range its callee answers; its rebuilt loop is shorter, or its frame)
            if (fa.print.exit == "truncated" && ours_trace != nullptr && ours_trace->overran && fb.exit != "ret" && !v.context) {
                if (const std::optional<std::string> d = gate_difference(fa.print, fb)) {
                    const emulate::Run kept = last_orig;
                    const std::shared_ptr<const w16::Trace16> kept_trace = orig_trace;
                    longer = 16;
                    bool overran = false;
                    try {
                        const Original on = original_run(v, v.noisy ? noisy : Bytes(), nullptr);
                        overran = on.overran && on.print.exit != "ret";
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    longer = 1;
                    last_orig = kept;
                    orig_trace = kept_trace;
                    if (overran) {
                        overruns.emplace_back(in_function(went), "overruns its frame: " + gate_input_text(v) + ": " + *d);
                        if (!faulting_difference) faulting_difference = gate_input_text(v) + ": " + *d;
                        return std::nullopt;
                    }
                }
            }
            // (nor one that takes it past the end of a table beside its code, into the code: SYSDETMG's 4:165A, asked for record 42h of its 20)
            if (fa.past_tables) {
                if (const std::optional<std::string> d = gate_difference(fa.print, fb); d || fa.print.exit != fb.exit) {
                    if (!faulting_difference) faulting_difference = gate_input_text(v) + ": " + d.value_or("it ends " + fb.exit);
                    return std::nullopt;
                }
            }
            if (fa.print.exit == "fault" && (fb.exit != "fault" || fb.calls.size() > fa.print.calls.size())) {
                // An input the original faults on (a selector it loads at once, `lds si, p`, that no caller would pass) is no behavior to match: its C, loading
                // a selector only to use it, went on (to its end, or to a later load of the same: SYSDETMG's 5:D98E loads its argument's pointer once for
                // nothing). What the original did before it faulted must still be done.
                const std::vector<std::string>& x = fa.print.calls;
                const std::vector<std::string>& y = fb.calls;
                // (ours ran out of steps on the way there: a `rep stosw` over thousands of words is one instruction and its loop in C is many. SYSDETMG's 4:5484)
                if (fb.exit == "truncated" && y.size() <= x.size() && std::equal(y.begin(), y.end(), x.begin())) {
                    // (or it never ends, whatever lies in its frame, and the original always gets to its fault: SETUPX's 25:0838, a loop our compiler closed on
                    // itself, on every input that reached it)
                    if (v.context) return std::nullopt;
                    const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
                    longer = 16;
                    try {
                        for (std::uint32_t salt = 0; salt < 5; ++salt) {
                            const Vector16 w = over_junk(v, salt);
                            if (original_run(w, v.noisy ? noisy : Bytes(), nullptr).print.exit != "fault" || ours_run(w, v.noisy ? noisy : Bytes()).exit != "truncated") return std::nullopt;
                        }
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it)
                        return std::nullopt;
                    }
                    last_orig = kept_orig;
                    last_ours = kept_ours;
                    const std::string endless = gate_input_text(v) + ": ends: original fault, ours never";
                    if (diverging) diverge_write(s.image, name, gate_input_text(v), endless, last_orig, fa.print, last_ours, fb);
                    return Isolated16Answer{name, store::Verdict::Divergent, endless};
                }
                if (!std::equal(x.begin(), x.end(), y.begin(), y.begin() + static_cast<std::ptrdiff_t>(std::min(x.size(), y.size()))) || y.size() < x.size()) {
                    // (one on which the original calls something else when its stack only begins elsewhere reads its own frames through a made-up pointer, and the
                    // frames of the build lie otherwise: USER's 9:2712, which calls itself over and over until it walks a list in its own stack)
                    if (!v.context) {
                        const emulate::Run kept = last_orig;
                        bool minds = false;
                        try {
                            for (const std::size_t more : {6u, 17u}) {
                                Vector16 lower = v;
                                lower.args.resize(lower.args.size() + more, 0);
                                minds = minds || original_run(lower, v.noisy ? noisy : Bytes(), nullptr).print.calls != x;
                            }
                        } catch (const NotFoundError&) {
                            throw;
                        } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                            minds = false;
                        }
                        last_orig = kept;
                        if (minds) return std::nullopt;
                    }
                    std::vector<std::string> x2(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(2, x.size())));
                    std::vector<std::string> y2(y.begin(), y.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(2, y.size())));
                    const std::string calls_differ = std::format("{}: calls: original {}, ours {}", gate_input_text(v), iso_list(x2, 0), iso_list(y2, 0));
                    if (diverging) diverge_write(s.image, name, gate_input_text(v), calls_differ, last_orig, fa.print, last_ours, fb);
                    return Isolated16Answer{name, store::Verdict::Divergent, calls_differ};
                }
                return std::nullopt;
            }
            // (nor one on which our C alone loads a selector no caller would pass: small numbers with no segment among them. NETDI's 36:34B0 loads its string's
            // segment ahead of the loop it is used in, where the original's loop is not entered. The inputs that hold real segments judge what it does)
            if (fa.print.exit == "ret" && fb.exit == "fault" && !v.context && !v.guided && v.vary == 0 && loads_segment(ours_fault) &&
                std::all_of(v.args.begin(), v.args.end(), [](std::int64_t a) { return a > 0 && a < 0x400 && a != w16::kSafeSelector; }) &&
                fb.calls.size() <= fa.print.calls.size() && std::equal(fb.calls.begin(), fb.calls.end(), fa.print.calls.begin()))
                return std::nullopt;
            const bool whole = fa.print.kept && *fa.print.kept == std::array<bool, 3>{true, true, true};
            // (nor one the original "returns" from with another number of bytes removed than it takes: it went off through a made-up pointer and came back by
            // chance -- VER's 4:091E, handed a callback of 6A06:4001)
            if (fa.print.exit == "ret" && fa.print.pop) {
                if (whole && fn->removes >= 0 && *fa.print.pop == fn->removes + (far ? 4 : 2)) original_pops = true;   // (seen to: what is known of it holds)
                else if (original_pops && *fa.print.pop != fn->removes + (far ? 4 : 2)) return std::nullopt;
            }
            if (fa.print.exit == "ret" && whole) original_keeps = true;
            if (fa.print.exit == "ret") original_returned = true;
            // The original returned and ours was cut off: a longer loop, or one with no end, which passed (SETUPX's 25:0838 and SUWIN's 3:261A, where Setup of
            // Windows 95 hung). Ours is given 16 times as long, on this input's other runs too: where it ends, all it did is compared; where it does not, it is not the same.
            if (fa.print.exit == "ret" && fb.exit == "truncated" && !v.context) {
                longer = 16;
                try {
                    fb = ours_run(v, v.noisy ? noisy : Bytes());
                } catch (const NotFoundError&) {
                    throw;
                } catch (const Error&) {   // (the emulator fell over on it: what the shorter run did is compared)
                }
                if (fb.exit == "truncated") {
                    // (whatever lies in its frame, which what Windows would have filled in is part of: the original always returns, and ours never. Otherwise the
                    // input says nothing)
                    const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
                    try {
                        for (std::uint32_t salt = 0; salt < 5; ++salt) {
                            const Vector16 w = over_junk(v, salt);
                            if (original_run(w, v.noisy ? noisy : Bytes(), nullptr).print.exit != "ret" || ours_run(w, v.noisy ? noisy : Bytes()).exit != "truncated") return std::nullopt;
                        }
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it)
                        return std::nullopt;
                    }
                    last_orig = kept_orig;
                    last_ours = kept_ours;
                    const std::string endless = gate_input_text(v) + ": ends: original ret, ours never";
                    if (diverging) diverge_write(s.image, name, gate_input_text(v), endless, last_orig, fa.print, last_ours, fb);
                    return Isolated16Answer{name, store::Verdict::Divergent, endless};
                }
            }
            if (const std::optional<std::string> d = gate_difference(fa.print, fb)) {
                // (a text with no end in the patterned data is read on over the pointers in it: they are other numbers in the build, and one with a byte that is 0
                // ends it on that side alone. SYSDETMG's 5:60DA adds to a text, and its copy ended at the address of a function that lay at 6:2100 in the build.
                // With the text ended before such a pointer, on both sides, the two do the same, or they differ)
                if (v.noisy && !v.context && !before_pointers.empty() && iso_reads_as_text(orig_trace.get(), ends_one_text) && iso_reads_as_text(ours_trace.get(), ends_one_text)) {
                    const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
                    const Bytes whole_noisy = noisy, whole_ours = noisy_ours;
                    for (const std::uint32_t at : before_pointers) noisy[at] = noisy_ours[at] = 0;
                    bool same = false;
                    try {
                        const GatePrint theirs = original_run(v, noisy, nullptr).print;
                        same = !gate_difference(theirs, ours_run(v, noisy));
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    noisy = whole_noisy;
                    noisy_ours = whole_ours;
                    if (same) return std::nullopt;
                    last_orig = kept_orig;
                    last_ours = kept_ours;
                }
                // (both were cut off, and ours alone had come to its frame through DS: a loop over the made-up memory behind a pointer comes to that place in the
                // original too, a few passes later, where its body is an instruction longer. MSACM's 4:0832. Given 16 times as long, the original comes to the same
                // place, having done the same until then, or it is a difference; cut off again before it does, nothing is known)
                if (!v.context && fa.print.exit == "truncated" && fb.exit == "truncated" && d == frame_difference(fa.print, fb)) {
                    const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
                    const std::shared_ptr<const w16::Trace16> kept_orig_trace = orig_trace, kept_ours_trace = ours_trace;
                    bool same = false, unknown = false;
                    longer = 16;
                    try {
                        const Bytes& dimg = v.noisy ? noisy : Bytes();
                        const GatePrint theirs = original_run(v, dimg, nullptr).print, with_time = ours_run(v, dimg);
                        if (with_time.frame_through_ds) {
                            const std::optional<IsoUntil> until = iso_until(orig_trace.get(), *with_time.frame_through_ds);
                            same = theirs.frame_through_ds && until && until == iso_until(ours_trace.get(), *with_time.frame_through_ds) && !gate_difference(theirs, with_time);
                            unknown = !until && theirs.exit == "truncated" && gate_difference(theirs, with_time) == frame_difference(theirs, with_time);
                        }
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    longer = 1;
                    last_orig = kept_orig;
                    last_ours = kept_ours;
                    orig_trace = kept_orig_trace;
                    ours_trace = kept_ours_trace;
                    if (unknown && !cut_off) cut_off = "cut off: " + gate_input_text(v) + ": " + *d;
                    if (same || unknown) return std::nullopt;
                }
                if (!v.context && (d->starts_with("returns: ") || !v.answers.empty())) {
                    const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
                    try {
                        const Bytes& dimg = v.noisy ? noisy : Bytes();
                        if (const std::optional<GatePrint> with = answers_with_our_locals(v, dimg); with && !gate_difference(fa.print, *with)) return std::nullopt;
                        if (d->starts_with("returns: ") && both_give_a_local(v, dimg, fa.print, fb)) return std::nullopt;
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    last_orig = kept_orig;
                    last_ours = kept_ours;
                }
                // (the original gives SI, DI and DS back, but not here: it wrote past its own locals, over where it keeps them, and what is there in the build is
                // something else -- SETUPX's 18:0472, a '\\' stored at the end of a path whose length was answered as 13Eh, in 104h bytes)
                if (!whole && original_keeps && fa.print.exit == "ret" && d->starts_with("keeps SI")) return std::nullopt;
                // (a made-up argument or answer can pick a pointer to one of the module's functions out of the data and work on it as a number, and the build has
                // that function elsewhere: SETUPX's 2:94D0 reads a table far past its end, its 10:0034 clears bits of memory "allocated" at such a pointer. Over
                // the original's data to the byte the two do the same, or they differ. However the run ended: SETUPX's IPCLOSE hands on what lies behind its list, word by
                // word and for ever, and DEFRAG's 1:1B14 a number that begins in the middle of such an address)
                if (!moved.empty() && !v.context) {
                    const emulate::Run kept = last_ours;
                    unmoved = true;
                    try {
                        const GatePrint same_data = ours_run(v, v.noisy ? noisy : Bytes());
                        unmoved = false;
                        if (!gate_difference(fa.print, same_data)) return std::nullopt;
                        // (a number out of that data is the original's, and means what it means there: SETUPX's 6:591A copies one that is KERNEL.19 by
                        // the original's list of imports and GDI.91 by the build's)
                        if (by_original_names && !gate_difference(fa.print, *by_original_names)) return std::nullopt;
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                        unmoved = false;
                    }
                    last_ours = kept;
                }
                // (an answer or an argument picked because the original compares it with the address of one of the module's own functions -- the window procedure
                // DDEML's 2:6F80 asks a window for -- is that function: elsewhere in the build)
                if (v.guided) {
                    std::vector<Vector16> with;
                    for (const auto& [function, at] : s.tables.place) {
                        const auto mine = s.ours.find(function);
                        if (mine == s.ours.end() || mine->second.off == at.off || at.off < 0x100 || with.size() >= 4) continue;
                        Vector16 there = v;
                        bool any = false;
                        for (auto& [call, answer] : there.answers)
                            if ((answer & 0xFFFF) == at.off) answer = (answer & 0xFFFF0000u) | static_cast<std::uint32_t>(mine->second.off), any = true;
                        for (std::int64_t& word : there.args)
                            if ((word & 0xFFFF) == static_cast<std::int64_t>(at.off)) word = static_cast<std::int64_t>(mine->second.off), any = true;
                        if (any) with.push_back(std::move(there));
                    }
                    const emulate::Run kept = last_ours;
                    for (const Vector16& there : with) {
                        try {
                            if (!gate_difference(fa.print, ours_run(there, v.noisy ? noisy : Bytes()))) {
                                return std::nullopt;
                            }
                        } catch (const NotFoundError&) {
                            throw;
                        } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                        }
                    }
                    last_ours = kept;
                }
                // (nor when a number made of an answer happens to look like a place: USER's 13:0AA4 halves one until it is 0000:D040, "the first function of
                // segment 8", and its 15:1D24 passes one that lies where the stack is. With each answer a little off the same calls are made, and the two do
                // the same; a place the C has wrong is wrong whatever was answered)
                if (v.guided && !v.answers.empty() && d->starts_with("calls: ") && names_alone_differ(fa.print.calls, fb.calls)) {
                    const emulate::Run kept_orig = last_orig, kept = last_ours;
                    bool chance = true;
                    try {
                        for (const std::uint32_t off : {0x0002u, 0x0016u, 0x010Au}) {
                            Vector16 near = v;
                            for (auto& [call, answer] : near.answers) {
                                const std::uint32_t low = answer & 0xFFFF, high = answer >> 16;
                                if (answer == w16::kSafeSelector || answer == w16::kOtherSelector) continue;   // (a segment's: a word a call hands back, or a register)
                                answer = (low >= 0x100 ? (low + off) & 0xFFFF : low) | (high >= 0x100 ? (high + off) & 0xFFFF : high) << 16;
                            }
                            const GatePrint there = original_run(near, v.noisy ? noisy : Bytes(), nullptr).print;
                            chance = chance && there.exit == fa.print.exit && there.calls.size() == fa.print.calls.size() && !gate_difference(there, ours_run(near, v.noisy ? noisy : Bytes()));
                        }
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                        chance = false;
                    }
                    if (chance) return std::nullopt;
                    last_orig = kept_orig;
                    last_ours = kept;
                }
                // (both fault, at the same place among the calls: which stores were made before it is the compiler's order -- SETUPX's 33:1C02 clears a variable
                // before the load of a segment that ends the run, and the original after. Nothing said, unless no input at all has the original return)
                if (fa.print.exit == "fault" && fb.exit == "fault" && fa.print.calls == fb.calls && d->starts_with("leaves ")) {
                    if (!faulting_difference) faulting_difference = gate_input_text(v) + ": " + *d;
                    return std::nullopt;
                }
                // (a varied run in which the original itself does something else over other bytes in its frame says nothing: it reads what a callee, answered
                // here and not run, would have put there -- SUWIN's 4:2DC6, a record sub_4_4504 fills. But for a call it makes the same whatever is there: that one
                // the C has wrong, though a later call minds the frame -- PROGMAN's 2:196A)
                if (v.vary != 0) {
                    const emulate::Run kept = last_orig;
                    const auto first_apart = [&](const std::vector<std::string>& calls) {
                        return std::ranges::mismatch(fa.print.calls, calls).in1 - fa.print.calls.begin();
                    };
                    const bool in_calls = d->starts_with("calls: ");
                    const std::ptrdiff_t here = first_apart(fb.calls);
                    try {
                        // (five fillings: a pointer in it that leads to nothing by the first can be read through in the last -- SYSDETMG's 2:48AA)
                        for (std::uint32_t salt = 0; salt < 5; ++salt) {
                            const GatePrint other = original_run(over_junk(v, salt), v.noisy ? noisy : Bytes(), nullptr).print;
                            if (gate_difference(fa.print, other) && (!in_calls || first_apart(other.calls) <= here)) return std::nullopt;
                        }
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    last_orig = kept;
                } else if (!v.context && (fa.print.exit == "ret" || fa.print.exit == "truncated" || (fa.print.exit == "fault" && fb.exit == "fault"))) {
                    try {
                        if (agree_filled(v, v.noisy ? noisy : Bytes(), fa.print).value_or(false)) return std::nullopt;
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                }
                if (diverging) diverge_write(s.image, name, gate_input_text(v), *d, last_orig, fa.print, last_ours, fb);
                return Isolated16Answer{name, store::Verdict::Divergent, gate_input_text(v) + ": " + *d};
            }
            // (and what the calls were handed the address of: SYSDETMG's 4:4B3C puts a number for each of seven kinds of port in a record, and with any of them
            // wrong it passed, the argument being "a place in the stack" on both sides)
            if (orig_trace != nullptr && ours_trace != nullptr && !v.context) {
                const std::vector<HandedRecord> theirs = handed_records(*orig_trace, frame_orig, data.size());
                const std::vector<HandedRecord> mine = handed_records(*ours_trace, frame_ours, data.size());
                const std::size_t calls = std::min(fa.print.calls.size(), fb.calls.size());
                std::set<HandedByte> unsaid;
                const auto names = [](const Places& places) -> lanes::PointerName { return [&places](std::int64_t offset, std::int64_t selector) { return iso_place(offset, selector, places); }; };
                const lanes::PointerName name_orig = names(orig_here), name_ours = names(ours_here);
                auto d = handed_difference(theirs, name_orig, mine, name_ours, calls, unsaid);
                if (d) {
                    const emulate::Run kept_orig = last_orig, kept_ours = last_ours;
                    const std::shared_ptr<const w16::Trace16> kept_orig_trace = orig_trace, kept_ours_trace = ours_trace;
                    const Bytes& dimg = v.noisy ? noisy : Bytes();
                    try {
                        // (a byte that is another one over other bytes in the frame was copied from where nothing was set)
                        for (std::uint32_t salt = 0; salt < 5; ++salt) {
                            const GatePrint other = original_run(over_junk(v, salt), dimg, nullptr).print;
                            const std::vector<HandedRecord> again = handed_records(*orig_trace, frame_orig, data.size());
                            add_unsaid(unsaid, theirs, again, [&](std::size_t call) { return call < other.calls.size() && other.calls[call] == fa.print.calls[call]; });
                        }
                        d = handed_difference(theirs, name_orig, mine, name_ours, calls, unsaid);
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    last_orig = kept_orig;
                    orig_trace = kept_orig_trace;
                }
                if (d) {
                    if (diverging) diverge_write(s.image, name, gate_input_text(v), d->second, last_orig, fa.print, last_ours, fb);
                    return Isolated16Answer{name, store::Verdict::Divergent, gate_input_text(v) + ": " + d->second};
                }
            }
            // (and the calls through a pointer: where that leads nowhere the run ends, and where it leads to a function of the module's, that takes what it takes.
            // DSKMAINT's 4:BC80 handed one two words for fourteen, and passed)
            if (orig_trace != nullptr && ours_trace != nullptr && !v.context && !pointers_orig.places().empty()) {
                const std::vector<PointedCall> theirs = pointed_calls(*orig_trace, pointers_orig, orig_here), mine = pointed_calls(*ours_trace, pointers_ours, ours_here);
                std::set<PointedWord> unsaid;
                auto d = pointed_difference(theirs, mine, unsaid);
                if (d) {
                    const emulate::Run kept_orig = last_orig;
                    const std::shared_ptr<const w16::Trace16> kept_trace = orig_trace;
                    try {
                        for (std::uint32_t salt = 0; salt < 5; ++salt) {
                            original_run(over_junk(v, salt), v.noisy ? noisy : Bytes(), nullptr);
                            add_unsaid(unsaid, theirs, pointed_calls(*orig_trace, pointers_orig, orig_here));
                        }
                        d = pointed_difference(theirs, mine, unsaid);
                    } catch (const NotFoundError&) {
                        throw;
                    } catch (const Error&) {   // (the emulator fell over on it: the difference stands)
                    }
                    last_orig = kept_orig;
                    orig_trace = kept_trace;
                }
                if (d) {
                    if (diverging) diverge_write(s.image, name, gate_input_text(v), *d, last_orig, fa.print, last_ours, fb);
                    return Isolated16Answer{name, store::Verdict::Divergent, gate_input_text(v) + ": " + *d};
                }
                pointed_known.merge(pointed_compared(theirs, mine));
            }
            // (its C returns two bytes. What our compiler leaves in DX may be right by chance -- SETUPX's SUREGSAVEKEY returns the low word of what it called, and DX is
            // still that callee's --, but nothing says so to the next compiler, and a caller gets the SDK's four)
            if (declared_wide && fa.print.exit == "ret" && !v.context) {
                if (!gives_high_half(body_orig, fa.way, gives_four)) high_half_left = true;
                else if (!copied) return Isolated16Answer{name, store::Verdict::Divergent, gate_input_text(v) + ": returns four bytes, as the SDK declares it, and ours two"};
            }
            agreed.insert(went.begin(), went.end());
            cases_judged.insert(cases.begin(), cases.end());
            if (fb.exit == "ret")
                for (const std::uint64_t pc : words) words_read.try_emplace(pc, v);
            if (fa.print.exit == "ret" && fb.exit == "ret") ended.insert(in_function(went));
            if (diverging && (!last_same || fa.print.calls.size() > std::get<1>(*last_same).calls.size())) last_same.emplace(gate_input_text(v), fa.print, fb);
            // A local it reads and never set: both sides find the same bytes below their frames, so a store the C lost (SUWIN's 2:7DDE: the first word
            // of a table its loop reads, cut as dead) reads the same nothing on both. Run once more with other bytes there: a function whose original
            // does the same over them and whose C does not reads what it should have written. (Not for a recorded call, whose stack is the system's;
            // nor a guided input, whose seed was run so. CB_NO_UNSET=1 leaves it out)
            if (!v.context && !v.guided && !env::flag("CB_NO_UNSET")) {
                const Vector16 w = over_junk(v);
                try {
                    static const Bytes kNone;
                    const Bytes& dimg = v.noisy ? noisy : kNone;
                    const Original fa2 = original_run(w, dimg, nullptr);
                    if (!gate_difference(fa.print, fa2.print) && fa2.print.exit == fa.print.exit) {
                        const GatePrint fb2 = ours_run(w, dimg);
                        // (beside the original over the same bytes: AX as it came in is no result, and what ours leaves there is not either -- SYSDETMG's 4:BFCE,
                        // void, its C ends `return in_AX` --; nor is AH in one that returns AL, SUWIN's 6:1E12)
                        std::optional<std::string> d = gate_difference(fa2.print, fb2);
                        bool minds = d || fb2.exit != fb.exit;
                        // (a byte compared with one value is that value by chance in one filling of 256: NETDI's NWLINKNDIPROC asks whether the text SETUPX.210 did
                        // not write begins with '1', in its original too. What was lost is seen over the other fillings, or the original minds one of them)
                        if (minds) {
                            int more = 0;
                            for (std::uint32_t salt = 1; salt < 4 && minds; ++salt) {
                                const Vector16 other = over_junk(v, salt);
                                const GatePrint theirs = original_run(other, dimg, nullptr).print;
                                if (gate_difference(fa.print, theirs) || theirs.exit != fa.print.exit) minds = false;
                                const GatePrint again = ours_run(other, dimg);
                                if (gate_difference(theirs, again) || again.exit != fb.exit) ++more;
                            }
                            minds = minds && more > 0;
                        }
                        if (minds) {
                            const std::string text = std::format("{}: reads a local it never set (other bytes below its frame change what it does, "
                                                                 "not the original's): {}", gate_input_text(v), d ? *d : "it ends " + fb2.exit);
                            if (diverging) diverge_write(s.image, name, gate_input_text(v), text, last_orig, fa2.print, last_ours, fb2);
                            return Isolated16Answer{name, store::Verdict::Divergent, text};
                        }
                    }
                } catch (const NotFoundError&) {
                    throw;
                } catch (const Error&) {   // (the emulator fell over: no more said than without the second run)
                }
            }
            return std::nullopt;
        };

        // (and an input that has GetProcAddress asked once more with the function found: answered with 0, what is done with it was run by neither side)
        const auto judge_input = [&](const Vector16& v, bool is_seed, std::size_t seed_index) -> std::optional<Isolated16Answer> {
            looked_up = false;
            if (std::optional<Isolated16Answer> verdict = judge_one(v, is_seed, seed_index)) return verdict;
            if (!looked_up || v.vary != 0 || v.stub_ret.value_or(0) != 0) return std::nullopt;
            Vector16 found = v;
            found.guided = true;
            found.stub_ret = 1;
            return judge_one(found, false, 0);
        };

        // A window procedure's life: a run of messages through the same function, the data segment each side leaves carried to its next call (a message
        // sets what a later one reads -- a window's own structure, a flag, a count). One call at a time, from a data segment as the loader left it, says
        // nothing of that. CB_SEQ=1 turns it on (off by default until the all-15 and install proofs). Only for a function taking five words (a window
        // procedure's pwnd, message, wParam, lParam), those being the last five words pushed.
        const auto judge_sequences = [&]() -> std::optional<Isolated16Answer> {
            // (CB_SEQ=chain: the module's other functions run for real on both sides, so what a message leaves through a callee -- a window word set by
            // one function and read by the next message's -- is carried too; else the callees are answered alike, as in the one-call gate)
            const std::string seq_mode = env::get("CB_SEQ").value_or("");
            w16::ProbeOptions seq_orig = base_orig, seq_ours = base_ours;
            const bool real_callees = seq_mode.find("chain") != std::string::npos;
            if (real_callees) {
                seq_orig.callees.clear();
                seq_ours.callees.clear();
                seq_orig.insn_cap = seq_ours.insn_cap = 200000;
            }
            const std::uint32_t pwnd = data_end ? std::min<std::uint32_t>(data_end->image_end + 0x100, 0xF000) : 0x4000;
            std::vector<std::uint16_t> messages = {0x81, 0x01, 0x83, 0x05, 0x03, 0x18, 0x06, 0x07, 0x14, 0x0F};
            std::set<std::uint16_t> rest;
            for (const Vector16& a : aimed)
                if (!a.args.empty() && std::all_of(a.args.begin(), a.args.end(), [&](std::int64_t w) { return w == a.args[0]; }))
                    rest.insert(static_cast<std::uint16_t>(a.args[0]));
            for (const std::uint16_t m : rest)
                if (std::find(messages.begin(), messages.end(), m) == messages.end() && m != 2 && m != 0x82) messages.push_back(m);
            messages.push_back(0x02);
            messages.push_back(0x82);
            struct Script {
                std::uint16_t wparam, lparam_hi, lparam_lo;
                std::int64_t stub;
                bool noisy_data;
            };
            const std::vector<Script> scripts = {{0, 0, 0, 0, false}, {1, 4, 3, 0, true}, {0, 0, 0, 1, false}};
            for (std::size_t k = 0; k < scripts.size(); ++k) {
                const Script& sc = scripts[k];
                const Bytes& dimg = sc.noisy_data ? noisy : data;
                std::map<std::int64_t, std::uint8_t> carry_o, carry_u;
                std::vector<std::string> sent;
                for (int round = 0; round < 2; ++round) {
                    for (const std::uint16_t msg : messages) {
                        Vector16 step;
                        step.args = {0, 0, 0, static_cast<std::int64_t>(pwnd), msg, sc.wparam, sc.lparam_hi, sc.lparam_lo};
                        step.stub_ret = sc.stub;
                        if (sent.empty()) step.mem.push_back({w16::DataOffset{pwnd}, Bytes(0x60, 0)});   // (a fresh window's structure)
                        const auto one = [&](bool original_side, std::map<std::int64_t, std::uint8_t>& carry, GatePrint& print) {
                            Vector16 v = step;
                            for (auto it = carry.begin(); it != carry.end();) {
                                std::int64_t next = it->first;
                                const std::int64_t first = next;
                                Bytes run;
                                while (it != carry.end() && it->first == next) {
                                    run.push_back(it->second);
                                    ++next;
                                    ++it;
                                }
                                v.mem.push_back({w16::DataOffset{static_cast<std::uint32_t>(first)}, std::move(run)});
                            }
                            lanes::Win16Side side;
                            side.data_image = original_side ? dimg : sc.noisy_data ? noisy_ours : data_ours;
                            const emulate::Run r = runner.recorded(original_side ? s.original : s.image,
                                                                   lanes::win16_run_options(original_side ? seq_orig : seq_ours,original_side ? original_target : ours_target, v, side));
                            print = print_of(r, original_side ? places_orig : places_ours);
                            // (through real callees the result may be what a callee left in AX and defines no result -- USER's sub_35_187A returns whatever
                            // sub_35_085C leaves, the near pointer sub_2_0B27 gave it, in the original and 0 in the build: no behaviour to match. The calls and
                            // the data segment are still compared)
                            if (real_callees) print.result_kind = GatePrint::ResultKind::NoResult;
                            const auto trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&r.raw);
                            if (trace == nullptr || !*trace || !(*trace)->layout.data_base) return;
                            const std::uint64_t ds = *(*trace)->layout.data_base;
                            for (const emulate::MemoryWrite& w : r.writes) {
                                if (w.address < ds || w.address >= ds + 0x10000) continue;
                                for (std::uint32_t i = 0; i < std::min<std::uint32_t>(w.size, kMostWritten); ++i)
                                    carry[static_cast<std::int64_t>(w.address - ds) + i] = static_cast<std::uint8_t>(w.value >> (8 * i));
                            }
                        };
                        GatePrint po, pu;
                        try {
                            one(true, carry_o, po);
                            one(false, carry_u, pu);
                        } catch (const NotFoundError&) {
                            throw;
                        } catch (const Error&) {
                            return std::nullopt;
                        }
                        std::vector<std::string> lately(sent.end() - static_cast<std::ptrdiff_t>(std::min<std::size_t>(3, sent.size())), sent.end());
                        const std::string where = std::format("sequence {} step {} (message {:x} after {})", k + 1, sent.size() + 1, msg, lately.empty() ? std::string("none") : text::join(lately, " "));
                        if (seq_mode.find("trace") != std::string::npos &&(po.exit != "ret" || pu.exit != "ret" || sent.size() == 5))
                            std::fprintf(stderr, "seq %s: %s original %s ours %s\n", name.c_str(), where.c_str(), po.exit.c_str(), pu.exit.c_str());
                        if (po.exit != "ret" || pu.exit != "ret") {
                            if (po.exit != pu.exit && po.exit != "fault") return Isolated16Answer{name, store::Verdict::Divergent, where + std::format(": ends: original {}, ours {}", po.exit, pu.exit)};
                            return std::nullopt;   // (a step that did not return leaves no state to go on from)
                        }
                        if (const std::optional<std::string> d = gate_difference(po, pu)) return Isolated16Answer{name, store::Verdict::Divergent, where + ": " + *d};
                        // (what each left in the data segment, in all: a byte written the value it held shows nothing in a step, and one that differs shows here)
                        std::vector<std::string> differ;
                        for (std::int64_t o = 0; o < static_cast<std::int64_t>(data.size()) && differ.size() < 4; ++o) {
                            const auto a = carry_o.find(o);
                            const auto b = carry_u.find(o);
                            const std::optional<std::uint8_t> x = a != carry_o.end() ? std::optional<std::uint8_t>(a->second) : std::nullopt;
                            const std::optional<std::uint8_t> y = b != carry_u.end() ? std::optional<std::uint8_t>(b->second) : std::nullopt;
                            if (x != y) differ.push_back(std::format("{:04x}={} vs {}", o, x ? std::to_string(*x) : "unwritten", y ? std::to_string(*y) : "unwritten"));
                        }
                        if (!differ.empty()) return Isolated16Answer{name, store::Verdict::Divergent, where + ": data segment (original vs ours): " + text::join(differ, ", ")};
                        sent.push_back(std::format("{:x}", msg));
                    }
                }
            }
            return std::nullopt;
        };

        // A byte from 80h on is below 0 as a char and is not as a BYTE, and C that takes one for the other goes another way for such bytes only: SYSDETMG's 6:1752
        // asks whether INT 2Fh left DDh in AH, and its C compared an unsigned AH with -35. Nothing above gives such a byte but by chance. So, for a function that
        // compares one with such a byte, or with another: every such byte as what calls and interrupts answer, behind the pointers and in the arguments, where the
        // original returns and a jump of it goes a way it has not gone yet.
        const auto judge_bytes = [&]() -> std::optional<Isolated16Answer> {
            const lanes::ByteTests16 tests = lanes::win16_byte_tests(nef, oseg, span);
            if (tests.high.empty() && !tests.pairs) return std::nullopt;
            constexpr std::size_t kMostBytes = 16, kMostAgain = 32;
            std::vector<std::uint8_t> bytes(tests.high.begin(), tests.high.begin() + static_cast<std::ptrdiff_t>(std::min(kMostBytes, tests.high.size())));
            if (std::ranges::find(bytes, 0x80) == bytes.end()) bytes.push_back(0x80);
            const std::vector<Vector16> fixed = lanes::win16_vectors();
            for (const std::uint8_t byte : bytes) {
                std::vector<Vector16> made;
                for (const std::size_t pointers : {6, 7}) {   // (its arguments far pointers, in both orders)
                    made.push_back(fixed[pointers]);
                    made.back().answers["*"] = byte * 0x01010101u;
                    // (behind them such bytes only, or one where each points and small numbers after it: MNMSHCO's 11:14AA unpacks a picture whose first byte
                    // says how, F2h among others, and what follows it how long that goes on)
                    Bytes ones(behind_pointers(1).size());
                    for (std::size_t i = 0; i < ones.size(); ++i) ones[i] = i % 0x20 == 0 ? byte : static_cast<std::uint8_t>(i % 2);
                    for (const Bytes& behind : {Bytes(ones.size(), byte), ones}) {
                        made.push_back(fixed[pointers]);
                        made.back().answers["*"] = 0;
                        for (const std::uint32_t at : {w16::kScratchBase, w16::kOtherBase}) made.back().mem.push_back({at, behind});
                    }
                }
                made.push_back(fixed.front());
                made.back().answers["*"] = 0;
                std::ranges::fill(made.back().args, byte * 0x0101);
                for (Vector16& v : made) {
                    v.guided = true;
                    // (a loop over what is behind a pointer takes its time where a selector is the length)
                    struct Restore {
                        std::uint32_t &now, &start;
                        ~Restore() { now = start = 1; }
                    } restore{longer, patience};
                    Original first = original_run(v, {}, nullptr);
                    if (first.print.exit == "truncated") {
                        longer = patience = 8;
                        first = original_run(v, {}, nullptr);
                    }
                    if (first.print.exit != "ret" || std::ranges::all_of(first.trail, [&](const auto& way) { return ways.contains(way); })) continue;
                    if (auto differs = judge_input(v, false, 0)) return differs;
                }
            }
            if (!tests.pairs) return std::nullopt;
            // (and, where two bytes are compared, the inputs that brought the original somewhere again with bit 7 of every answer turned, which leaves equal ones
            // equal: SUWIN's 6:78E2 compares the drive a dialog answers with the one AnsiUpper does)
            const std::vector<Brought> again(brought.begin(), brought.begin() + static_cast<std::ptrdiff_t>(std::min(kMostAgain, brought.size())));   // (judging adds to it)
            for (const Brought& b : again) {
                Vector16 turned = b.input;
                for (const auto& [call, answer] : b.answered)
                    if (call.find('>') == std::string::npos && !w16::gives_length(std::string_view(call).substr(0, call.rfind('#')))) turned.answers[call] = answer ^ 0x80;
                const Original first = original_run(turned, turned.noisy ? noisy : Bytes(), nullptr);
                if (first.print.exit == "ret" && first.trail == b.trail)
                    if (auto differs = judge_input(turned, false, 0)) return differs;
            }
            return std::nullopt;
        };

        // A jump through a table has as many ways as the table has words, and the explorers know of two at each jump: SYSDETMG's 5:C1B8 compares with 81h behind
        // one, and passed with that case never run. So, from an input that comes to a table: which number it was brought by (an argument, an answer, a word or a byte in memory) shows in where a
        // number beside it leads, and every other case is then asked for by its own.
        std::set<Case> tried_from;
        const auto judge_tables = [&]() -> std::optional<Isolated16Answer> {
            if (tables.empty()) return std::nullopt;
            for (const auto& [input, run] : explored_runs)   // (and those its explorers made, judged or not)
                if (const auto trace = std::any_cast<std::shared_ptr<const w16::Trace16>>(&run.raw); trace != nullptr && *trace) note_cases(input, **trace);
            for (std::size_t i = 0; i < tables.size(); ++i) {
                const lanes::JumpTable::Table& table = tables[i];
                const auto all_there = [&] {
                    for (std::size_t c = 0; c < table.cases.size(); ++c)
                        if (!cases_judged.contains({i, c})) return false;
                    return true;
                };
                constexpr std::size_t kMostFrom = 4, kMostReads = 24, kMostNumbers = 0x100;
                const std::map<Case, Vector16> starts(arrived.lower_bound({i, 0}), arrived.lower_bound({i + 1, 0}));
                std::size_t from = 0;
                for (const auto& [at, start] : starts) {
                    if (all_there() || from == kMostFrom) break;
                    if (!tried_from.insert(at).second) continue;
                    ++from;
                    Vector16 v = start;
                    v.guided = true;
                    original_run(v, v.noisy ? noisy : Bytes(), nullptr);
                    if (orig_trace == nullptr) continue;
                    const std::shared_ptr<const w16::Trace16> first = orig_trace;
                    const auto here = case_of(*first, table);
                    if (!here) continue;
                    // what may be the number, each as what an input with another in its place is
                    std::vector<std::function<Vector16(std::int64_t)>> brings;
                    for (std::size_t a = 0; a < v.args.size(); ++a)
                        brings.push_back([&v, a](std::int64_t by) { Vector16 w = v; w.args[a] = (w.args[a] + by) & 0xFFFF; return w; });
                    for (const auto& [call, answer] : first->answered)
                        if (!w16::gives_length(std::string_view(call).substr(0, call.rfind('#'))))
                            brings.push_back([&v, call = call, answer = answer](std::int64_t by) { Vector16 w = v; w.answers[call] = (answer & 0xFFFF0000u) | ((answer + static_cast<std::uint32_t>(by)) & 0xFFFF); return w; });
                    for (const auto& [call, answer] : v.answers)
                        if (call.starts_with("=")) brings.push_back([&v, call = call, answer = answer](std::int64_t by) { Vector16 w = v; w.answers[call] = (answer + static_cast<std::uint32_t>(by)) & 0xFFFF; return w; });
                    std::set<std::uint64_t> read_at;
                    for (auto read = first->observed.mem_reads.rbegin(); read != first->observed.mem_reads.rend() && read_at.size() < kMostReads; ++read) {
                        if (read->n >= here->second || !read->value || read->size > 2) continue;
                        const auto where = settable(*first, read->addr);
                        if (!where || !read_at.insert(read->addr).second) continue;
                        brings.push_back([&v, where = *where, size = read->size, value = *read->value](std::int64_t by) {
                            const std::uint64_t now = value + static_cast<std::uint64_t>(by);
                            Vector16 w = v;
                            w.mem.push_back({where, size == 1 ? Bytes{static_cast<std::uint8_t>(now)} : Bytes{static_cast<std::uint8_t>(now), static_cast<std::uint8_t>(now >> 8)}});
                            return w;
                        });
                    }
                    const auto leads_to = [&](const Vector16& w) -> std::optional<std::size_t> {
                        original_run(w, w.noisy ? noisy : Bytes(), nullptr);
                        const auto went_to = orig_trace == nullptr ? std::nullopt : case_of(*orig_trace, table);
                        return went_to ? std::optional<std::size_t>(went_to->first) : std::nullopt;
                    };
                    for (const auto& bring : brings) {
                        if (std::ranges::none_of(std::initializer_list<std::int64_t>{1, -1, 2, -2, 3, -3}, [&](std::int64_t by) {
                                const auto to = leads_to(bring(by));
                                return to && *to != here->first;
                            }))
                            continue;
                        const std::int64_t most = static_cast<std::int64_t>(std::min<std::size_t>(std::max<std::size_t>(table.numbers, table.cases.size()), kMostNumbers));
                        for (std::int64_t by = 1; by < most && !all_there(); ++by)
                            for (const std::int64_t step : {by, -by}) {
                                const Vector16 w = bring(step);
                                const auto to = leads_to(w);
                                if (to && !cases_judged.contains({i, *to}))
                                    if (auto differs = judge_input(w, false, 0)) return differs;
                            }
                        break;
                    }
                }
            }
            return std::nullopt;
        };

        // A word read as a byte is another number only where it has a high byte, and shows only where what it leads to differs: PROGMAN's 2:196A took a pointer's low byte,
        // and what lay at the two places was one of two selectors, or 0. So each place that reads a word gets one with a high byte, and what the original then reads for the
        // first time gets numbers of its own.
        const auto judge_words = [&]() -> std::optional<Isolated16Answer> {
            constexpr std::size_t kMostPlaces = 24, kMostNew = 8;
            std::size_t places = 0;
            const std::map<std::uint64_t, Vector16> asked = words_read;   // (judging adds to it)
            for (const auto& entry : asked) {
                const std::uint64_t pc = entry.first;
                if (++places > kMostPlaces) break;
                const auto runs = [&](const Vector16& w) -> std::shared_ptr<const w16::Trace16> {
                    orig_trace.reset();
                    return original_run(w, w.noisy ? noisy : Bytes(), nullptr).print.exit == "ret" ? orig_trace : nullptr;
                };
                const auto read_there = [&](const w16::Trace16& t) -> std::optional<std::pair<std::uint64_t, std::uint16_t>> {
                    for (const auto& read : t.observed.mem_reads)
                        if (read.pc == pc && read.size == 2 && read.value && settable(t, read.addr)) return std::pair(read.addr, static_cast<std::uint16_t>(*read.value));
                    return std::nullopt;
                };
                std::vector<Vector16> bases{entry.second};
                bases.front().guided = true;
                std::shared_ptr<const w16::Trace16> t = runs(bases.front());
                if (t == nullptr) continue;
                if (!read_there(*t))   // (it went through a pointer that names no segment: one that does, from each call)
                    for (const auto& [call, answer] : t->answered) {
                        if (call.find('>') != std::string::npos || w16::gives_length(std::string_view(call).substr(0, call.rfind('#')))) continue;
                        bases.push_back(bases.front());
                        bases.back().answers[call] = std::uint32_t{w16::kSafeSelector} << 16 | 0x400;
                    }
                for (Vector16& w : bases) {
                    t = runs(w);
                    const auto there = t == nullptr ? std::nullopt : read_there(*t);
                    if (!there) continue;
                    const std::uint16_t more = static_cast<std::uint16_t>((there->second & 0xFF) | 0x0300);
                    w.mem.push_back({*settable(*t, there->first), Bytes{static_cast<std::uint8_t>(more), static_cast<std::uint8_t>(more >> 8)}});
                    std::set<std::uint64_t> known;
                    for (const auto& read : t->observed.mem_reads) known.insert(read.addr);
                    std::uint8_t made = 0x21;
                    for (int deep = 0; deep < 3; ++deep) {
                        const std::shared_ptr<const w16::Trace16> now = runs(w);
                        if (now == nullptr) break;
                        std::size_t added = 0;
                        Vector16 further = w;
                        for (const auto& read : now->observed.mem_reads) {
                            if (added == kMostNew || read.size > 2 || known.contains(read.addr)) continue;
                            const auto where = settable(*now, read.addr);
                            if (!where) continue;
                            known.insert(read.addr);
                            further.mem.push_back({*where, Bytes(read.size, made++)});
                            ++added;
                        }
                        if (auto differs = judge_input(w, false, 0)) return differs;
                        if (added == 0) break;
                        w = std::move(further);
                    }
                    break;
                }
            }
            return std::nullopt;
        };

        std::optional<Isolated16Answer> verdict;
        // (the emulator fell over on one of a stage's inputs: the others have judged it)
        const auto also = [&](const auto& stage) {
            if (verdict || s.given || !lane_common::guided_on()) return;
            try {
                verdict = stage();
            } catch (const NotFoundError&) {
                throw;
            } catch (const Error&) {   // isolation boundary
            }
        };
        if (s.given) {
            for (const Vector16& v : *s.given)
                if ((verdict = judge_input(v, false, 0))) break;
        } else {
            for (std::size_t i = 0; i < seeds.size() && !verdict; ++i) verdict = judge_input(seeds[i], true, i);
            for (std::size_t i = 0; i < noisy_runs.size() && !verdict; ++i) verdict = judge_input(noisy_runs[i], false, 0);
            for (std::size_t i = 0; i < varied_runs.size() && !verdict; ++i) verdict = judge_input(varied_runs[i], false, 0);
            for (const std::vector<Vector16>* some : {&in_registers, &varied_in_registers})
                for (std::size_t i = 0; i < some->size() && !verdict; ++i) verdict = judge_input((*some)[i], false, 0);
            for (std::size_t i = 0; i < other_registers.size() && !verdict; ++i) verdict = judge_input(other_registers[i], false, 0);
            // (and the guided ones the judge runs: a branch no fixed or aimed input takes -- a global tested before anything is done, a Windows call's result --
            // hid the path behind it. Looked for only once the others all agree: a function found to differ needs no more)
            if (!verdict && lane_common::guided_on()) {
                try {
                    w16::ProbeOptions explored = base_orig;
                    explored.byte_locals = byte_locals;
                    // (from the inputs with arguments in registers as well, on their own: a jump only they take the other way may have nothing behind it that
                    // no other input ran, and is not looked for below)
                    for (const std::vector<Vector16>* some : {&seeds, &in_registers}) {
                        if (some->empty() || verdict) continue;
                        const bool plain = some == &seeds;
                        lanes::Win16Explored got = lanes::win16_explore(runner, s.spec.lifters, explored, original_target, *some, plain ? trails : std::map<std::size_t, concolic::Trail>{});
                        exploration = got.exploration;
                        explored_runs.insert(explored_runs.end(), std::make_move_iterator(got.made.begin()), std::make_move_iterator(got.made.end()));
                        if (plain) plain_runs = explored_runs.size();
                        for (Vector16& g : got.inputs) {
                            g.guided = true;
                            if (!verdict) verdict = judge_input(g, false, 0);
                        }
                    }
                } catch (const NotFoundError&) {
                    throw;
                } catch (const Error& e) {   // isolation boundary: the explorer fell over; what the fixed inputs said stands, with the reason
                    if (why.empty()) why = std::format("the emulator: {}: {}", e.kind(), e.what());
                }
            }
        }
        // (and from what its registers may hold: one jump's two ways may each need another count or pointer there)
        if (!verdict && !other_registers.empty() && lane_common::guided_on()) {
            try {
                w16::ProbeOptions explored = base_orig;
                explored.byte_locals = byte_locals;
                lanes::Win16Explored more = lanes::win16_explore(runner, s.spec.lifters, explored, original_target,
                                                                 std::span(other_registers).first(std::min<std::size_t>(other_registers.size(), 4)), {});
                for (auto& run : more.made) explored_runs.push_back(std::move(run));
                for (Vector16& g : more.inputs) {
                    g.guided = true;
                    if (!verdict) verdict = judge_input(g, false, 0);
                }
            } catch (const NotFoundError&) {
                throw;
            } catch (const Error&) {   // isolation boundary: the explorer fell over (GDI's 34:88E6, a register that is no selector): the other inputs have judged it
            }
        }
        // (and, where what agreed left parts of the original unrun, inputs aimed at them: USER's 7:6F80 passed with 26 of its 307 instructions run, and its C
        // used the low word of SendMessage's answer as a far pointer in the rest)
        // (the plain search first, and the wide one for what it leaves: with the wide one alone 15 functions of NETDI and SHELL were run less than before)
        also(judge_tables);
        for (const lanes::ReachKind kind : {lanes::ReachKind::Plain, lanes::ReachKind::Wide}) {
            if (const lanes::JumpTable::Reach now = jumps.reach(span, agreed); !verdict && !s.given && lane_common::guided_on() && now.ran < now.instructions) {
                std::vector<Vector16> from = seeds;
                for (const Vector16& v : varied_runs)
                    if (!v.noisy) from.push_back(v);
                if (kind == lanes::ReachKind::Wide)
                    for (const std::vector<Vector16>* some : std::initializer_list<const std::vector<Vector16>*>{&in_registers, &varied_in_registers, &other_registers})
                        for (const Vector16& v : *some)
                            if (!v.noisy) from.push_back(v);
                for (std::size_t i = 0; i < (kind == lanes::ReachKind::Wide ? explored_runs.size() : plain_runs); ++i) from.push_back(explored_runs[i].first);
                for (const auto& [at, v] : arrived)
                    if (!v.noisy && !v.context) from.push_back(v);
                try {
                    for (const Vector16& v : lanes::win16_reach(runner, [&] { w16::ProbeOptions o = base_orig; o.byte_locals = byte_locals; return o; }(), original_target, from, jumps.outputs(span, agreed), kind))
                        if ((verdict = judge_input(v, false, 0))) break;
                } catch (const NotFoundError&) {
                    throw;
                } catch (const Error& e) {   // isolation boundary: as the explorer's
                    if (why.empty()) why = std::format("the emulator: {}: {}", e.kind(), e.what());
                }
            }
            also(judge_tables);
        }
        also(judge_bytes);
        also(judge_words);
        if (!verdict && !s.given && fn->removes == 10 && !data.empty() && env::get("CB_SEQ").has_value()) verdict = judge_sequences();
        if (!verdict && faulting_difference && !original_returned) verdict = Isolated16Answer{name, store::Verdict::Divergent, *faulting_difference};
        if (verdict) {
            answers.push_back(*verdict);
            continue;
        }
        if (cut_off) {
            answers.push_back({name, store::Verdict::Inconclusive, "not judged: " + *cut_off});
            continue;
        }
        const auto unjudged = std::find_if(overruns.begin(), overruns.end(), [&](const auto& input) {
            return std::none_of(ended.begin(), ended.end(), [&](const auto& path) { return std::includes(path.begin(), path.end(), input.first.begin(), input.first.end()); });
        });
        if (unjudged != overruns.end()) {
            answers.push_back({name, store::Verdict::Inconclusive, "not judged: " + unjudged->second});
            continue;
        }
        // (a function asked for by name that passes shows what it was judged on: a pass can mean the calls that matter were never made)
        if (last_same) diverge_write(s.image, name, std::get<0>(*last_same), "the same on every input; this is the one it made the most calls on", {}, std::get<1>(*last_same), {}, std::get<2>(*last_same));
        // (and, when it passes, how much of the original that was: the paths of its own jumps the runs took -- all there are, when the explorer found no more)
        std::string seen;
        if (exploration && !s.given) seen = std::format("paths {}{}", exploration->paths, exploration->complete ? " (all)" : "");
        const lanes::JumpTable::Reach reach = jumps.reach(span, agreed);
        std::string ran = std::format("ran {} of {} instructions, {} of {} calls", reach.ran, reach.instructions, reach.calls - reach.calls_not_run.size(), reach.calls);
        if (!reach.calls_not_run.empty()) {
            ran += "; not run:";
            for (const std::uint32_t at : reach.calls_not_run) ran += std::format(" {:04X}", at);
        }
        std::string unknown;
        for (const std::uint32_t at : reach.pointer_calls_run)
            if (!pointed_known.contains(at)) unknown += std::format(" {:04X}", at);
        if (!unknown.empty()) ran += "; arguments not known:" + unknown;
        if (high_half_left) ran += "; declared with four bytes, DX is a leftover";
        answers.push_back({name, why.empty() ? store::Verdict::Equivalent : store::Verdict::Inconclusive, why.empty() ? seen : why, std::move(ran)});
    }
    return answers;
}

}  // namespace

std::vector<Isolated16Answer> Isolated16::check(const stdfs::path& original, const stdfs::path& folder, const std::vector<std::string>& names,
                                                const Isolated16Options& options) const {
    IsolatedTables tables;
    if (options.tables) {
        tables = *options.tables;
    } else {
        if (!spec_.tables) throw UsageError("the 16-bit gate is not given the tables of the module");
        tables = spec_.tables(original);
    }
    const std::map<std::string, core16::SegOff> ours = built_places(folder);
    stdfs::path image;
    if (options.image) {
        image = *options.image;
    } else {
        const std::string want = text::lower(fs::to_text(original.filename()));
        std::error_code ec;
        for (const auto& entry : stdfs::directory_iterator(folder, ec))
            if (text::lower(fs::to_text(entry.path().filename())) == want) image = entry.path();
        if (image.empty()) throw NotFoundError(folder / original.filename(), 0);
    }
    CodeDataPlaces code_data = code_data_places(folder, ours);
    if (!code_data.original.empty()) name_data_left(code_data, formats::ne::Module::open_file(original), formats::ne::Module::open_file(image));
    const IsoShare share{spec_, original, image, tables, ours, code_data, options.inputs, options.chain, pushed_sizes(spec_.environment, original, tables)};
    const int workers = std::max(1, options.workers > 0 ? options.workers : jobs::default_jobs());
    std::map<std::string, Isolated16Answer> by_name;
    if (workers > 1 && names.size() > static_cast<std::size_t>(2 * workers) && !options.inputs && !options.chain) {
        // (shares of a few functions each, `workers` running at once, the next started as one ends: one function can take a minute and another a second, and
        // equal shares made at the start had the others idle while the slowest went on -- USER, 646 functions)
        const std::size_t count = std::min<std::size_t>(names.size(), static_cast<std::size_t>(workers) * 4);
        std::vector<std::vector<std::string>> shares(count);
        for (std::size_t k = 0; k < names.size(); ++k) shares[k % count].push_back(names[k]);
        const auto done = jobs::threads(shares, [&](const std::vector<std::string>& part) { return iso_run_share(share, part); }, workers);
        for (const std::vector<Isolated16Answer>& part : done)
            for (const Isolated16Answer& a : part) by_name[a.name] = a;
    } else {
        for (const Isolated16Answer& a : iso_run_share(share, names)) by_name[a.name] = a;
    }
    std::vector<Isolated16Answer> out;
    for (const std::string& n : names) out.push_back(by_name.at(n));
    return out;
}

}  // namespace cb::verify::gate16
