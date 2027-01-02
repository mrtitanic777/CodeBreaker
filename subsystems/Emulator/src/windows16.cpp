// cb-unity: alone
// emulate/windows16.cpp -- see windows16.hpp.
//
// Layout of this file: the GDT and the descriptors; the module as loaded (segments, relocations, imports); the 16-bit branch
// log; one run (the machine, the recorded system's LDT, the events the recorder hands up, the end of the run); the Runner.
#include "emulate/windows16.hpp"

#include <map>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <new>
#include <set>
#include <thread>
#include <unordered_map>

#include "core/capstone_api.hpp"
#include "core/crypto.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "core/unicorn_api.hpp"
#include "emulate/unicorn_uc.hpp"
#include "formats/ne.hpp"
#include "knowledge/package.hpp"
#include "platforms/decoder.hpp"

// (windows.h, which Unicorn's header brings in, has them as macros)
#undef far
#undef near

namespace cb::emulate::windows16 {

using core16::Uc;
using unicorn_uc::UcFault;

namespace {

constexpr std::size_t kWindow = 0x10000;               // a segment's window, and the stack's
constexpr std::int64_t kBranchCap = 4096;              // conditional jumps kept per run (the 32-bit recorder's cap)
constexpr std::uint32_t kLimit = 0xFFFF;

// What a program never comes back from: FatalExit, KERNEL's first export in every Windows (it writes its message and ends the task).
// DOS's terminate (int 21h or DOS3Call, AH = 4Ch) is told by AH where it is called.
// What `answers` says of a call (Setup::answers): its own line, else "*".
std::optional<std::uint32_t> told_answer(const std::map<std::string, std::uint32_t>& answers, const std::string& call) {
    auto told = answers.find(call);
    if (told == answers.end()) told = answers.find("*");
    return told != answers.end() ? std::optional<std::uint32_t>(told->second) : std::nullopt;
}

bool never_returns(std::string_view api) { return api == "KERNEL.@1" || api == "KERNEL.FATALEXIT"; }

// ---- registers ------------------------------------------------------------------------------------------------------------------
struct RegIds {
    int cs, ds, ss, es, esp, eip, eax, ebx, ecx, edx, esi, edi, ebp, gdtr, ldtr, eflags;
};
const RegIds& regs() {
    static const RegIds ids = [] {
        auto id = [](std::string_view name) {
            const std::optional<int> r = unicorn_uc::x86_register(name);
            CB_ASSERT(r.has_value(), "an x86 register Unicorn does not name");
            return *r;
        };
        return RegIds{id("CS"), id("DS"), id("SS"), id("ES"), id("ESP"), id("EIP"), id("EAX"), id("EBX"),
                      id("ECX"), id("EDX"), id("ESI"), id("EDI"), id("EBP"), id("GDTR"), id("LDTR"), id("EFLAGS")};
    }();
    return ids;
}

std::uint16_t word_at(Uc& machine, std::uint64_t at) {
    const Bytes b = machine.mem_read(at, 2);
    return static_cast<std::uint16_t>(b[0] | (b[1] << 8));
}
void put_word(Uc& machine, std::uint64_t at, std::uint32_t value) {
    const std::array<std::uint8_t, 2> b = {static_cast<std::uint8_t>(value & 0xFF), static_cast<std::uint8_t>((value >> 8) & 0xFF)};
    machine.mem_write(at, ByteView(b));
}
std::uint16_t low16(std::uint64_t v) { return static_cast<std::uint16_t>(v & 0xFFFF); }

// Maps a window; one already mapped (the scratch's, a heap block over it) is not an error.
void map_if_free(Uc& machine, std::uint64_t base, std::uint64_t size) {
    try {
        machine.mem_map(base, size);
    } catch (const UcFault&) {   // mapped already
    }
}

std::uint32_t base_of(const std::array<std::uint8_t, 8>& d) {
    return static_cast<std::uint32_t>(d[2] | (d[3] << 8) | (d[4] << 16)) | (static_cast<std::uint32_t>(d[7]) << 24);
}
std::uint32_t base_of(ByteView d) {   // a descriptor at the start of `d` (8 bytes)
    return static_cast<std::uint32_t>(d[2] | (d[3] << 8) | (d[4] << 16)) | (static_cast<std::uint32_t>(d[7]) << 24);
}

void put_descriptor(Bytes& table, unsigned index, const std::array<std::uint8_t, 8>& d) {
    if ((index + 1) * 8 > table.size()) table.resize((index + 1) * 8, 0);
    std::copy(d.begin(), d.end(), table.begin() + static_cast<std::ptrdiff_t>(index * 8));
}

// A conforming code descriptor of the sentinel segment, or of a window of the module's own code: how a far call to code that is not
// run is let through from level 0 to an RPL 3 selector.
std::array<std::uint8_t, 8> conforming_code(std::uint32_t base) {
    std::array<std::uint8_t, 8> e = descriptor(base, kLimit, true);
    e[5] = 0x80 | 0x10 | 0x0E;
    return e;
}

// ---- the module as loaded --------------------------------------------------------------------------------------------------------
struct Loaded {
    formats::ne::Module module;
    std::string name;                                  // the file's name
    std::vector<formats::ne::Segment> segments;        // numbered 1..n
    std::vector<formats::ne::Entry> entries;
    std::vector<std::uint16_t> selectors;              // by segment - 1
    std::vector<std::uint32_t> bases;                  // by segment - 1
    std::uint16_t autodata = 0;                        // the data segment's number, 0: none
    std::vector<bool> data_segments;                   // each segment: whether it holds data
    std::vector<Bytes> images;                         // each segment as the loader leaves it, relocated (trailing zeros of the window dropped)
    std::unordered_map<std::uint32_t, ImportHit> imports;   // by place in the sentinel segment (slot * kImportStride)
    std::unordered_set<std::uint32_t> handed_out;      // those of them a fix-up puts somewhere else than in a call: an address the module can store or pass
    std::map<core16::SegOff, std::vector<core16::SegOff>> code_places;   // the same of its own segments, and where (Runner::code_places)
    Bytes gdt;                                         // the whole descriptor table
    unsigned slot = kModuleSlot;                       // segment 1's GDT index
    bool real_mode = false;                            // a module for real-mode Windows (1.x, 2.x: LINK 4): every selector value loads

    explicit Loaded(formats::ne::Module m) : module(std::move(m)) {}

    std::uint16_t selector_of(std::uint32_t segment) const {   // 0 for a segment the module does not have
        return segment >= 1 && segment <= selectors.size() ? selectors[segment - 1] : std::uint16_t{0};
    }
    std::uint32_t base_of_segment(std::uint32_t segment) const {
        if (segment < 1 || segment > bases.size()) throw UsageError(std::format("the module has no segment {}", segment));
        return bases[segment - 1];
    }
    std::optional<std::uint32_t> data_base() const {
        if (autodata < 1 || autodata > bases.size()) return std::nullopt;
        return bases[autodata - 1u];
    }
};

// The value of one of KERNEL's exports that is a plain number: the loader writes it in as a constant.
std::optional<std::uint16_t> kernel_constant(std::string_view api) {
    const std::string up = text::upper(api);
    const std::size_t dot = up.find('.');
    if (dot == std::string::npos || up.substr(0, dot) != "KERNEL") return std::nullopt;
    const std::string fn = up.substr(dot + 1);
    if (fn == "@113" || fn == "__AHSHIFT") return std::uint16_t{3};
    if (fn == "@114" || fn == "__AHINCR") return std::uint16_t{8};
    return std::nullopt;
}

// The selectors KERNEL exports for the fixed places (__F000H: the BIOS) and __WINFLAGS, numbers too: each selector a present one onto the scratch memory.
// Taken for functions they were sentinel offsets, numbered in the order a file's fix-ups come in: others in a rebuild, and a read through one faulted there.
std::optional<std::uint16_t> kernel_place(std::string_view api) {
    static const std::map<std::string_view, int> places = {
        {"KERNEL.@173", 0x370}, {"KERNEL.@174", 0x378}, {"KERNEL.@178", 0x425}, {"KERNEL.@179", 0x380},   // __ROMBIOS __A000H __WINFLAGS __D000H
        {"KERNEL.@181", 0x388}, {"KERNEL.@182", 0x390}, {"KERNEL.@183", 0x398}, {"KERNEL.@190", 0x3A0},   // __B000H __B800H __0000H __E000H
        {"KERNEL.@193", 0x40},  {"KERNEL.@194", 0x3A8}, {"KERNEL.@195", 0x3B0}};                          // __0040H __F000H __C000H
    const auto it = places.find(api);
    return it != places.end() ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(it->second)) : std::nullopt;
}

// The name of an import as the module's reference table gives it. The Win16 ordinal-to-name table the SDK libraries make is not asked:
// an ordinal is always "MODULE.@ordinal" (the knowledge base's own tables name them where a stand-in is wanted).
class ImportNamer {
public:
    explicit ImportNamer(const formats::ne::Module& m) : module_(m) {
        try {
            refs_ = m.module_refs();
        } catch (const FormatError&) {   // a damaged reference table: every module is "?"
        }
    }
    std::string module_name(std::uint16_t index) const {
        return index >= 1 && index <= refs_.size() ? refs_[index - 1u] : std::string("?");
    }
    std::string api(const formats::ne::Relocation& r) const {
        if (const auto* ord = std::get_if<formats::ne::ImportOrdinalRef>(&r.target))
            return std::format("{}.@{}", module_name(ord->module), ord->ordinal);
        if (const auto* name = std::get_if<formats::ne::ImportNameRef>(&r.target)) {
            // imported_name gives "?" for an offset outside the file
            return std::format("{}.{}", module_name(name->module), module_.imported_name(name->name_offset));
        }
        return "?.OSFIXUP";
    }

private:
    const formats::ne::Module& module_;
    std::vector<std::string> refs_;
};

// One segment's window while its fix-ups are applied.
struct Window {
    Bytes bytes = Bytes(kWindow, 0);
    std::size_t used = 0;   // the end of what the segment holds or a fix-up wrote

    std::uint16_t read16(std::uint32_t at) const {
        check(at, 2);
        return static_cast<std::uint16_t>(bytes[at] | (bytes[at + 1] << 8));
    }
    void write16(std::uint32_t at, std::uint32_t v) {
        check(at, 2);
        bytes[at] = static_cast<std::uint8_t>(v & 0xFF);
        bytes[at + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
        used = std::max<std::size_t>(used, at + 2u);
    }
    void write8(std::uint32_t at, std::uint32_t v) {
        check(at, 1);
        bytes[at] = static_cast<std::uint8_t>(v & 0xFF);
        used = std::max<std::size_t>(used, at + 1u);
    }

private:
    static void check(std::uint32_t at, std::uint32_t width) {
        if (at + width > kWindow) throw FormatError("NE relocation", at, "a fix-up lies outside its segment's 64K window");
    }
};

// Applies one relocation record to its place. The source types seen in practice: 2 SEGMENT (a selector), 5 OFFSET (16 bits), 3 POINTER
// (far, offset then selector), 0 LOBYTE; any other is written as an offset. A non-additive record starts a chain: each place holds the
// next place's offset, up to 0xFFFF.
// Returns the places patched.
std::vector<std::uint32_t> patch_chain(Window& w, const formats::ne::Relocation& r, std::uint32_t target_selector, std::uint32_t target_offset) {
    const unsigned source = r.source;
    std::vector<std::uint32_t> places;
    auto put = [&](std::uint32_t at) {
        places.push_back(at);
        if (source == 2) w.write16(at, target_selector);
        else if (source == 3) {
            w.write16(at, target_offset);
            w.write16(at + 2, target_selector);
        } else if (source == 0) w.write8(at, target_offset);
        else w.write16(at, target_offset);   // 5 OFFSET, and best effort for the rest
    };
    if (r.additive()) {
        const std::uint32_t at = r.offset;
        if (source == 2) w.write16(at, w.read16(at) + target_selector);
        else if (source == 3) {
            w.write16(at, w.read16(at) + target_offset);
            w.write16(at + 2, w.read16(at + 2) + target_selector);
        } else if (source == 0) w.write8(at, w.read16(at) + target_offset);   // (the byte alone: no carry into the next)
        else w.write16(at, w.read16(at) + target_offset);
        places.push_back(r.offset);
        return places;
    }
    std::uint32_t off = r.offset;
    for (int seen = 0; off != 0xFFFF && seen < 4096; ++seen) {   // walk the chain (its length is bounded: a loop is damage)
        const std::uint32_t next = w.read16(off);                // the next link is the low 16 bits
        put(off);
        off = next;
    }
    return places;
}

// Whether a fix-up at `at` puts an address there to be stored or passed: an offset or a far pointer that is no call's or jump's operand (9Ah, EAh).
bool hands_out(const Window& w, const formats::ne::Relocation& r, std::uint32_t at, bool data) {
    if (r.source == 5) return true;
    const unsigned before = at > 0 ? w.read16(at - 1) & 0xFFu : 0u;
    return r.source == 3 && (data || (before != 0x9A && before != 0xEA));
}

// The numbers the instructions right around `at` load, push or store, each an offset in `segment` it may be: where an address is made of a selector, which has a
// fix-up or is CS, and an offset, which the linker wrote and nothing marks. `in`: the segment `at` is in.
void offsets_beside(const Window& w, std::uint32_t in, std::uint32_t at, std::uint32_t segment, std::map<core16::SegOff, std::vector<core16::SegOff>>& out) {
    constexpr std::uint32_t kAround = 14;
    for (std::uint32_t p = at - std::min(at, kAround); p <= at + kAround && p + 8 < kWindow; ++p) {
        const unsigned op = w.bytes[p], modrm = w.bytes[p + 1];
        std::uint32_t number = 0;
        if (op == 0x68 || (op & 0xF8) == 0xB8) number = p + 1;   // push n; mov reg, n
        else if (op == 0xC7 && (modrm >> 3 & 7) == 0) number = p + 2 + (modrm >> 6 == 1 ? 1 : modrm >> 6 == 2 || (modrm & 0xC7) == 6 ? 2 : 0);   // mov word [...], n
        else continue;
        out[{segment, w.read16(number)}].push_back({in, p});
    }
}

std::shared_ptr<const Loaded> load_module(const std::filesystem::path& path, unsigned module_slot, DataPlace data_place) {
    auto loaded = std::make_shared<Loaded>(formats::ne::Module::open(fs::read_file(path)));
    Loaded& m = *loaded;
    m.name = path.filename().generic_string();
    m.slot = module_slot;
    m.segments = m.module.segments();
    m.entries = m.module.entries();
    m.autodata = m.module.header().autodata_segment;
    const std::size_t n = m.segments.size();
    // The module's segments sit high in the GDT, past every selector a plain number given as an input names (20h, 60h, 100h ...): at
    // index n those numbers were selectors of the module's own code, and a function handed one as a far pointer read its own
    // instructions -- which differ between the original and a rebuild.
    if (n > kModuleSegments)
        throw UnsupportedError("NE segments", 0, std::format("{} segments: more than the GDT holds", n));
    // The GDT: a dense table. Real segments occupy their places; every other index up to kGdtSlots is a present descriptor onto the
    // scratch segment, for Win16 code routinely `pop ds` / `pop es` / `retf`s to selectors nobody assigned (a caller's saved DS, a
    // movable segment's selector, a null argument); with a sparse table those loads raise #GP and abort the trace.
    // A module for real-mode Windows (Windows 1.x and 2.x, linked by LINK 4) has every selector value present, in the GDT and the LDT
    // (lay_out): there `mov es, ax` loaded whatever AX held. One for protected mode has the dense table of kHeapTop indices, past which
    // a load faults as it does under Windows 3.x and 95, but for the module's own.
    // (and one rebuilt for it by today's linker: no LINK 4 in its header, and an expected Windows version below 3.0 -- 0 in the rebuilt
    // PAINT and USER of Windows 1.01; a protected-mode DLL's says 3.0 or later)
    const auto& h = m.module.header();
    m.real_mode = h.linker_version < 5 || h.expected_windows_version.value_or(0) < 0x0300;
    m.gdt.assign(static_cast<std::size_t>(m.real_mode ? kGdtSlots : std::max<std::size_t>(kHeapTop, module_slot + n)) * 8, 0);
    // (DPL 3: a selector of any RPL loads; marked accessed already, or loading one writes the descriptor -- the GDT's or LDT's bytes
    // changed as data, on one side only when only one side loads it)
    std::array<std::uint8_t, 8> scratch = m.real_mode ? descriptor(kScratchBase, kLimit, false, 3) : descriptor(kScratchBase, kLimit, false);
    if (m.real_mode) scratch[5] |= 1;
    for (unsigned i = 1; i < (m.real_mode ? kGdtSlots : kHeapTop); ++i) put_descriptor(m.gdt, i, scratch);
    if (!m.real_mode) put_descriptor(m.gdt, kOtherSelector >> 3, descriptor(kOtherBase, kLimit, false));
    // The stack and the import-sentinel segments are at the same selectors whatever the module's segment count: a build with another
    // number of segments had another stack selector, and a word equal to one side's SS (a loop counter at 170h) was "SS" there and a
    // number on the other.
    put_descriptor(m.gdt, kStackSlot, descriptor(kStackBase, kLimit, false));
    put_descriptor(m.gdt, kStackSlot + 1, descriptor(kSentinelBase, kLimit, true));   // code: far calls and returns land here
    std::vector<Window> windows(n);
    for (std::size_t i = 0; i < n; ++i) {
        const formats::ne::Segment& s = m.segments[i];
        CB_ASSERT(s.index == i + 1, "NE segments are numbered 1..n");
        const bool placed = data_place != DataPlace::Window && s.index == m.module.header().autodata_segment;
        const std::uint32_t base = !placed ? segment_base(s.index) : data_place == DataPlace::Stack ? kStackBase : kApartBase;
        m.bases.push_back(base);
        m.selectors.push_back(selector(module_slot + s.index - 1));
        put_descriptor(m.gdt, module_slot + s.index - 1, descriptor(base, kLimit, !s.is_data()));
        // The segment's bytes as the file holds them (a segment cut off by the end of the file has what is there).
        const ByteView file = m.module.data();
        const std::uint64_t from = std::min<std::uint64_t>(s.file_offset, file.size());
        const std::uint64_t to = std::min<std::uint64_t>(s.file_offset + s.length, file.size());
        const std::size_t body = static_cast<std::size_t>(std::min<std::uint64_t>(to - from, kWindow));
        std::copy_n(file.begin() + static_cast<std::ptrdiff_t>(from), body, windows[i].bytes.begin());
        windows[i].used = body;
    }
    // The fix-ups. INTERNAL references resolve to (selector:offset) in this GDT; external ones get a unique sentinel far address
    // (sentinel selector : slot) recorded in `imports` for the stand-ins.
    const ImportNamer namer(m.module);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> selectors;   // (of each segment, where a fix-up puts another's selector alone, and whose)
    for (std::size_t i = 0; i < n; ++i) {
        const bool holds_data = m.segments[i].is_data();
        m.data_segments.push_back(holds_data);
        selectors.clear();
        for (const formats::ne::Relocation& r : m.module.relocations(m.segments[i])) {
            // (a floating-point instruction, marked for a loader that has no coprocessor and makes an interrupt of it. Here is one: the instruction stays. It
            // was written over with the number of an import that is none, another in each build, and DEFRAG's 2:2520 ran on something else on each side)
            if (std::holds_alternative<formats::ne::OsFixupRef>(r.target)) continue;
            std::uint32_t own_segment = 0;
            std::uint32_t target_selector = 0, target_offset = 0, import_at = 0;
            if (const auto* internal = std::get_if<formats::ne::InternalRef>(&r.target)) {
                if (internal->segment == 0xFF) {   // moveable: an entry-table ordinal
                    if (internal->entry < 1 || internal->entry > m.entries.size()) continue;
                    const formats::ne::Entry& e = m.entries[internal->entry - 1u];
                    if (e.kind == formats::ne::Entry::Kind::Unused) continue;
                    own_segment = e.segment;
                    target_selector = m.selector_of(e.segment);
                    target_offset = e.offset;
                } else {
                    own_segment = internal->segment;
                    target_selector = m.selector_of(internal->segment);
                    target_offset = internal->entry;
                }
            } else if ((r.source == 5 || r.source == 0) && kernel_constant(namer.api(r)).has_value()) {
                // KERNEL's plain numbers (__AHSHIFT 3, __AHINCR 8): written in as the loader does, a word or a byte (`mov cl, __AHSHIFT`)
                target_selector = 0;
                target_offset = *kernel_constant(namer.api(r));
            } else {   // IMPORTORD / IMPORTNAME
                const std::uint32_t slot = static_cast<std::uint32_t>(m.imports.size()) + 1;
                target_offset = slot * kImportStride;
                target_selector = selector(kStackSlot + 1);
                ImportHit hit;
                hit.api = namer.api(r);
                hit.slot = target_offset;
                if (const auto* ord = std::get_if<formats::ne::ImportOrdinalRef>(&r.target)) {
                    hit.kind = "IMPORTORD";
                    hit.module = namer.module_name(ord->module);
                    hit.ordinal = ord->ordinal;
                } else if (const auto* name = std::get_if<formats::ne::ImportNameRef>(&r.target)) {
                    hit.kind = "IMPORTNAME";
                    hit.module = namer.module_name(name->module);
                    hit.name_off = name->name_offset;
                }
                const std::optional<std::uint16_t> place = r.source == 5 ? kernel_place(hit.api) : std::nullopt;
                m.imports[target_offset] = std::move(hit);
                import_at = target_offset;
                if (place) target_offset = *place;
            }
            for (const std::uint32_t at : patch_chain(windows[i], r, target_selector, target_offset)) {
                const unsigned op = at >= 3 ? windows[i].bytes[at - 3] : 0u;   // (the selector in a far call: its offset is in it)
                if (own_segment != 0 && r.source == 2 && op != 0x9A && op != 0xEA) selectors.emplace_back(at, own_segment);
                if (!hands_out(windows[i], r, at, holds_data)) continue;
                if (import_at != 0) m.handed_out.insert(import_at);
                else if (own_segment != 0) m.code_places[{own_segment, target_offset}].push_back({static_cast<std::uint32_t>(i + 1), at});
            }
        }
        for (const auto& [at, segment] : selectors) offsets_beside(windows[i], static_cast<std::uint32_t>(i + 1), at, segment, m.code_places);
        if (holds_data) continue;
        for (std::uint32_t at = 0; at + 1 < windows[i].used; ++at) {   // push cs, but before a near call; mov ..., cs
            const unsigned op = windows[i].bytes[at], next = windows[i].bytes[at + 1];
            if ((op == 0x0E && next != 0xE8) || (op == 0x8C && (next >> 3 & 7) == 1)) offsets_beside(windows[i], static_cast<std::uint32_t>(i + 1), at, static_cast<std::uint32_t>(i + 1), m.code_places);
        }
    }
    for (Window& w : windows) {
        w.bytes.resize(w.used);
        m.images.push_back(std::move(w.bytes));
    }
    return loaded;
}

// An LDT as full as the GDT: Windows 1.01 runs in real mode, where `mov es, ax` loads whatever AX holds -- a C that loads a far pointer's
// selector before a guard the original tested first (CONTROL's sub_8_0FEE given FFFCh) faulted here and ran there. A recorded call's LDT replaces it.
Bytes real_mode_ldt() {
    Bytes ldt(static_cast<std::size_t>(kGdtSlots) * 8, 0);
    std::array<std::uint8_t, 8> scratch = descriptor(kScratchBase, kLimit, false, 3);
    scratch[5] |= 1;   // (accessed: loading one writes nothing)
    for (unsigned i = 0; i < kGdtSlots; ++i) put_descriptor(ldt, i, scratch);
    return ldt;
}

// Points a machine at its descriptor tables, once they are in its memory.
void set_tables(Uc& machine, const Loaded& m) {
    machine.reg_write_descriptor(regs().gdtr, {0, kGdtAddress, static_cast<std::uint32_t>(m.gdt.size() - 1), 0});
    if (m.real_mode) machine.reg_write_descriptor(regs().ldtr, {0, kScratchLdtAddress, static_cast<std::uint32_t>(kGdtSlots) * 8 - 1, 0x82});
}

// Maps a machine's memory the way a run begins: the segments (relocated), the stack, the sentinel and scratch windows, the GDT.
void lay_out(Uc& machine, const Loaded& m) {
    for (std::size_t i = 0; i < m.bases.size(); ++i) {
        machine.mem_map(m.bases[i], kWindow);
        if (!m.images[i].empty()) machine.mem_write(m.bases[i], m.images[i]);
    }
    map_if_free(machine, kStackBase, kWindow);   // (DataPlace::Stack: the data segment's)
    machine.mem_map(kSentinelBase, kWindow);
    map_if_free(machine, kScratchBase, kWindow);
    map_if_free(machine, kOtherBase, kWindow);
    machine.mem_map(kGdtAddress, (m.gdt.size() + emulator::kPage - 1) / emulator::kPage * emulator::kPage);
    machine.mem_write(kGdtAddress, m.gdt);
    if (m.real_mode) {
        const Bytes ldt = real_mode_ldt();
        machine.mem_map(kScratchLdtAddress, ldt.size());
        machine.mem_write(kScratchLdtAddress, ldt);
    }
    set_tables(machine, m);
}

// A machine with a module laid out on it, kept from one run to the next: opening one, mapping its windows and closing it cost several times what most
// runs do, and all of it under Unicorn's one lock, where the threads of a check stood waiting for more than half of their time. Its windows are memory
// of ours, so what a run changed is found and put back without asking Unicorn. Before each run the machine is what lay_out makes of a new one: the same
// bytes, registers and windows. The recorder's hooks stay on it, and the code translated with them in it does while its bytes are the module's:
// translating was half of a check's work. (Unicorn sees a program write over its code; what is written from here it has to be told: forget.)
class KeptMachine {
public:
    KeptMachine(std::unique_ptr<Uc> machine, std::shared_ptr<const Loaded> module) : module_(std::move(module)), uc_(std::move(machine)) {
        const Loaded& m = *module_;
        const auto pages = [](std::size_t n) { return (n + emulator::kPage - 1) / emulator::kPage * emulator::kPage; };
        for (std::size_t i = 0; i < m.bases.size(); ++i)
            windows_.push_back({m.bases[i], kWindow, m.images[i], nullptr, !m.segments[i].is_data() && i + 1 != m.autodata});
        for (const std::uint32_t base : {kStackBase, kSentinelBase, kScratchBase, kOtherBase})
            if (!has(base)) windows_.push_back({base, kWindow, {}, nullptr, base == kSentinelBase});   // (DataPlace::Stack: the data segment's)
        windows_.push_back({kGdtAddress, pages(m.gdt.size()), m.gdt, nullptr});
        if (m.real_mode) {
            real_mode_table_ = real_mode_ldt();
            windows_.push_back({kScratchLdtAddress, real_mode_table_.size(), real_mode_table_, nullptr});
        }
        std::size_t total = 0;
        for (const Window& w : windows_) total += w.size;
        memory_.reset(static_cast<std::uint8_t*>(::operator new(total, std::align_val_t{emulator::kPage})));
        std::memset(memory_.get(), 0, total);
        std::uint8_t* at = memory_.get();
        for (Window& w : windows_) {
            w.host = at;
            at += w.size;
            if (!w.holds.empty()) std::memcpy(w.host, w.holds.data(), w.holds.size());
            emu::unicorn::check(emu::unicorn::api().uc_mem_map_ptr(engine(), w.base, w.size, UC_PROT_ALL, w.host), "uc_mem_map_ptr");
        }
        set_tables(*uc_, m);
        start_ = uc_->context_save();
        seat_.emplace(engine());
    }

    Uc& uc() { return *uc_; }
    const Loaded* module() const { return module_.get(); }
    native_win16::Seat& seat() { return *seat_; }
    bool has(std::uint64_t base) const {
        return std::any_of(windows_.begin(), windows_.end(), [&](const Window& w) { return w.base == base; });
    }
    // Bytes were written from here: code translated from them goes.
    void forget(std::uint64_t at, std::uint64_t size) { native_trace::forget_code(engine(), at, at + size); }

    // After a run: the windows it added unmapped, memory and registers as they were. False when that cannot be done: the machine is not kept.
    bool put_back() {
        const emu::unicorn::Api& api = emu::unicorn::api();
        uc_mem_region* regions = nullptr;
        std::uint32_t count = 0;
        if (api.uc_mem_regions(engine(), &regions, &count) != UC_ERR_OK) return false;
        const std::vector<uc_mem_region> mapped(regions, regions + count);
        api.uc_free(regions);
        std::size_t own = 0;
        for (const uc_mem_region& r : mapped) {
            const std::uint64_t size = r.end - r.begin + 1;
            const auto it = std::find_if(windows_.begin(), windows_.end(), [&](const Window& w) { return w.base == r.begin; });
            if (it != windows_.end()) {
                if (it->size != size || r.perms != UC_PROT_ALL) return false;
                ++own;
            } else if (api.uc_mem_unmap(engine(), r.begin, size) != UC_ERR_OK) {
                return false;
            }
        }
        if (own != windows_.size()) return false;
        static constexpr std::array<std::uint8_t, emulator::kPage> kZeros{};
        for (const Window& w : windows_) {
            if (!w.code) forget(w.base, w.size);   // (what the next run is given is written there before it starts)
            for (std::size_t page = 0; page < w.size; page += emulator::kPage) {
                const std::size_t held = page < w.holds.size() ? std::min<std::size_t>(w.holds.size() - page, emulator::kPage) : 0;
                if ((held == 0 || std::memcmp(w.host + page, w.holds.data() + page, held) == 0) &&
                    std::memcmp(w.host + page + held, kZeros.data(), emulator::kPage - held) == 0)
                    continue;
                if (held) std::memcpy(w.host + page, w.holds.data() + page, held);
                std::memset(w.host + page + held, 0, emulator::kPage - held);
                if (w.code) forget(w.base + page, emulator::kPage);
            }
        }
        uc_->context_restore(*start_);
        constexpr unsigned kRunsBetweenFlushes = 512;   // (the code of every function run so far takes memory)
        if (++runs_ % kRunsBetweenFlushes == 0) uc_->ctl_flush_tb();
        return true;
    }

private:
    struct Window {
        std::uint64_t base;
        std::size_t size;
        ByteView holds;   // what it holds before a run, zeros after it (the module's, or real_mode_table_)
        std::uint8_t* host;
        bool code = false;   // a code segment of the module's, or where its calls of Windows land (hundreds of zeros translated at each place)
    };
    struct Release {
        void operator()(std::uint8_t* p) const { ::operator delete(p, std::align_val_t{emulator::kPage}); }
    };
    uc_engine* engine() const { return static_cast<uc_engine*>(uc_->handle()); }

    std::shared_ptr<const Loaded> module_;
    Bytes real_mode_table_;
    std::vector<Window> windows_;
    std::unique_ptr<std::uint8_t, Release> memory_;   // (the engine is closed before it goes)
    std::unique_ptr<Uc> uc_;
    std::unique_ptr<Uc::Context> start_;
    std::optional<native_win16::Seat> seat_;
    unsigned runs_ = 0;
};

// ---- the 16-bit branch log ----------------------------------------------------------------------------------------------------------
// For each conditional jump of the function itself, which way it went and what the comparison before it compared (for the input
// generator, verify/guided). What differs from 32-bit code: an instruction is decoded at its offset in its segment (a jump's target is
// an offset), and a memory operand is an offset in a segment -- DS, SS for one based on BP, or the one it names -- whose base is read
// from the GDT.
constexpr std::array<std::string_view, 9> kCompares = {"cmp", "test", "sub", "and", "or", "dec", "inc", "add", "xor"};
constexpr std::array<std::string_view, 13> kFlagless = {"mov", "movzx", "movsx", "lea", "push", "pop", "nop", "xchg", "not", "cdq", "cwde", "cbw", "bswap"};

// The 32-bit register a general-purpose Capstone register name is part of; nothing for any other register.
std::optional<std::string> general_parent(std::string_view name) {
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 24> table = {{
        {"al", "eax"}, {"ah", "eax"}, {"ax", "eax"}, {"eax", "eax"}, {"bl", "ebx"}, {"bh", "ebx"}, {"bx", "ebx"}, {"ebx", "ebx"},
        {"cl", "ecx"}, {"ch", "ecx"}, {"cx", "ecx"}, {"ecx", "ecx"}, {"dl", "edx"}, {"dh", "edx"}, {"dx", "edx"}, {"edx", "edx"},
        {"si", "esi"}, {"esi", "esi"}, {"di", "edi"}, {"edi", "edi"}, {"bp", "ebp"}, {"ebp", "ebp"}, {"sp", "esp"}, {"esp", "esp"}}};
    for (const auto& [from, to] : table)
        if (from == name) return std::string(to);
    return std::nullopt;
}
// ... or the name itself.
std::string parent_register(std::string_view name) { return general_parent(name).value_or(std::string(name)); }

std::optional<native_trace::CompareOp> compare_op(std::string_view mnemonic) {
    using native_trace::CompareOp;
    static constexpr std::array<CompareOp, 9> ops = {CompareOp::Cmp, CompareOp::Test, CompareOp::Sub, CompareOp::And, CompareOp::Or,
                                                     CompareOp::Dec, CompareOp::Inc, CompareOp::Add, CompareOp::Xor};
    for (std::size_t i = 0; i < kCompares.size(); ++i)
        if (kCompares[i] == mnemonic) return ops[i];
    return std::nullopt;
}

struct Operand16 {
    enum class Kind : std::uint8_t { Reg, Imm, Mem } kind = Kind::Imm;
    int reg = -1;                  // Reg: Unicorn's id
    std::string parent;            // Reg: the 32-bit register it is part of
    std::int64_t imm = 0;          // Imm
    int base = -1, index = -1, segment = -1;   // Mem: Unicorn's ids (-1: none)
    std::int64_t disp = 0;
    unsigned size = 0;
};

struct Decoded16 {
    enum class Kind : std::uint8_t { Other, Keep, Jcc, Cmp } kind = Kind::Other;
    std::uint32_t target = 0, next = 0;     // Jcc: the offset it jumps to, and the next instruction's
    native_trace::CompareOp op = native_trace::CompareOp::Cmp;
    std::array<Operand16, 2> operands;      // Cmp
    unsigned size = 0;                      // Cmp: the first operand's
    std::vector<std::string> written;       // the 32-bit registers it writes (not for Jcc)
    std::optional<std::string> load_into;   // a load from memory into a general register: its 32-bit register ...
    Operand16 load_from;                    // ... where from ...
    unsigned load_size = 0;                 // ... how much
};

int unicorn_register(std::string_view capstone_name) {
    const std::optional<int> id = unicorn_uc::x86_register(text::upper(capstone_name));
    return id ? *id : -1;
}

std::optional<Operand16> decode_operand(const platforms::Decoder& d, const cs_x86_op& op) {
    Operand16 o;
    o.size = op.size;
    auto name = [&](unsigned reg) { const char* n = d.register_name(reg); return n ? std::string(n) : std::string(); };
    if (op.type == X86_OP_REG) {
        const std::string n = name(op.reg);
        o.kind = Operand16::Kind::Reg;
        o.reg = unicorn_register(n);
        o.parent = parent_register(n);
        return o;
    }
    if (op.type == X86_OP_IMM) {
        o.kind = Operand16::Kind::Imm;
        o.imm = op.imm;
        return o;
    }
    if (op.type == X86_OP_MEM) {
        const x86_op_mem& m = op.mem;
        const std::string base = m.base ? name(m.base) : std::string();
        const std::string segment = m.segment ? name(m.segment) : (base == "bp" || base == "sp" ? "ss" : "ds");
        o.kind = Operand16::Kind::Mem;
        if (m.base) o.base = unicorn_register(base);
        if (m.index) o.index = unicorn_register(name(m.index));
        o.disp = m.disp;
        o.segment = unicorn_register(segment);
        return o;
    }
    return std::nullopt;
}

// What the branch log needs of the instruction at the start of `code` (offset `off` in its segment); Other for anything it cannot make
// sense of.
std::shared_ptr<const Decoded16> decode_branchy(ByteView code, std::uint32_t off) {
    thread_local platforms::DecoderSet decoders;   // a Capstone engine is not shared between threads
    const platforms::Decoder& d = decoders.get(platforms::Arch::X86, 16, true);
    auto out = std::make_shared<Decoded16>();
    d.each(code, off, 1, [&](const cs_insn& ins) {
        const std::string_view mn = ins.mnemonic;
        if (!ins.detail) return false;
        const cs_x86& x = ins.detail->x86;
        const std::size_t count = x.op_count;
        Decoded16 r;
        if (const std::optional<platforms::RegisterAccess> access = d.register_access(ins)) {
            std::set<std::string> written;
            for (const std::uint16_t reg : access->written) {
                const char* n = d.register_name(reg);
                written.insert(parent_register(n ? n : ""));
            }
            r.written.assign(written.begin(), written.end());
        }
        if ((mn == "mov" || mn == "movzx" || mn == "movsx") && count == 2 && x.operands[0].type == X86_OP_REG &&
            x.operands[1].type == X86_OP_MEM) {
            if (const std::optional<Operand16> from = decode_operand(d, x.operands[1])) {
                const char* into = d.register_name(x.operands[0].reg);
                const std::string into_name = into ? into : "";
                r.load_into = general_parent(into_name);
                r.load_from = *from;
                r.load_size = x.operands[1].size;
            }
        }
        const bool flagless = std::find(kFlagless.begin(), kFlagless.end(), mn) != kFlagless.end() || mn.starts_with("cmov") || mn.starts_with("set");
        if (flagless) {
            r.kind = Decoded16::Kind::Keep;
        } else if (mn.starts_with('j') && mn != "jmp" && count > 0 && x.operands[0].type == X86_OP_IMM) {
            r.kind = Decoded16::Kind::Jcc;
            r.target = static_cast<std::uint32_t>(x.operands[0].imm & 0xFFFF);
            r.next = off + ins.size;
            r.written.clear();
            r.load_into.reset();
        } else {
            r.load_into.reset();
            if (const std::optional<native_trace::CompareOp> op = compare_op(mn); op && (count == 1 || count == 2)) {
                std::vector<Operand16> ops;
                bool all_known = true;
                for (std::size_t i = 0; i < count; ++i) {
                    std::optional<Operand16> o = decode_operand(d, x.operands[i]);
                    if (!o || (o->kind == Operand16::Kind::Reg && o->reg < 0)) all_known = false;
                    else ops.push_back(*o);
                }
                if (all_known) {
                    if (ops.size() == 1) {   // dec / inc: compared with what it becomes
                        Operand16 imm;
                        imm.kind = Operand16::Kind::Imm;
                        imm.imm = mn == "dec" ? 1 : -1;
                        imm.size = ops[0].size;
                        ops.push_back(imm);
                    }
                    r.kind = Decoded16::Kind::Cmp;
                    r.op = *op;
                    r.operands = {ops[0], ops[1]};
                    r.size = ops[0].size;
                }
            }
        }
        *out = std::move(r);
        return false;
    });
    return out;
}

// A code hook for the offsets [lo, hi) of the segment at `cs_base`: appends (jump, taken, compare) to `log`, every address a linear one.
class BranchLog {
public:
    BranchLog(std::vector<native_trace::BranchEntry>& log, std::uint32_t cs_base, OffsetRange range, bool late_compares)
        : log_(log), cs_base_(cs_base), range_(range), late_(late_compares) {}

    void step(Uc& machine, std::uint64_t addr) {
        if (pending_) {
            const Pending p = *pending_;
            pending_.reset();
            if (static_cast<std::int64_t>(log_.size()) < kBranchCap && (addr == p.target || addr == p.next))
                log_.push_back({p.site, addr == p.target, p.compare});
        }
        // (a place no run touched before is mapped by the instruction that reads it: what a compare there read is told one instruction later, and a compare
        // changes nothing. DEFRAG's sub_1_6642 looks at a record once, and its jump had "nothing compared")
        if (unread_) {
            compare(machine, *unread_);
            unread_.reset();
        }
        Bytes raw;
        try {
            raw = machine.mem_read(addr, 16);
        } catch (const UcFault&) {
            raw = machine.mem_read(addr, (addr | 0xFFF) + 1 - addr);   // the last bytes of a window
        }
        const std::shared_ptr<const Decoded16> d = decoded(raw, static_cast<std::uint32_t>(addr - cs_base_));
        if (d->kind == Decoded16::Kind::Cmp) {
            if (!compare(machine, *d) && late_ && (d->op == native_trace::CompareOp::Cmp || d->op == native_trace::CompareOp::Test)) unread_ = d;
        } else if (d->kind == Decoded16::Kind::Jcc) {
            if (range_.lo <= d->target && d->target < range_.hi && d->target != d->next)
                pending_ = Pending{addr, cs_base_ + d->target, cs_base_ + d->next, compare_};
        } else if (d->kind == Decoded16::Kind::Other) {
            compare_.reset();
        }
        for (const std::string& r : d->written) loaded_.erase(r);
        if (d->load_into) {
            try {
                loaded_[*d->load_into] = {address(machine, d->load_from), d->load_size};
            } catch (const Error&) {   // a load whose address cannot be formed is not followed
            }
        }
    }

private:
    struct Pending {
        std::uint64_t site, target, next;
        std::optional<native_trace::BranchCompare> compare;
    };

    // Takes down what `d` compares; false for an operand that cannot be read: no comparison to report.
    bool compare(Uc& machine, const Decoded16& d) {
        compare_.reset();
        try {
            const auto [a, at_a] = value(machine, d.operands[0]);
            const auto [b, at_b] = value(machine, d.operands[1]);
            compare_ = native_trace::BranchCompare{d.op, d.size, a, b, at_a, at_b};
        } catch (const Error&) {
        }
        return compare_.has_value();
    }
    std::shared_ptr<const Decoded16> decoded(const Bytes& raw, std::uint32_t off) {
        std::string key(reinterpret_cast<const char*>(&off), sizeof off);
        key.append(reinterpret_cast<const char*>(raw.data()), raw.size());
        auto it = cache_.find(key);
        if (it == cache_.end()) it = cache_.emplace(std::move(key), decode_branchy(raw, off)).first;
        return it->second;
    }
    std::uint64_t segment_base_of(Uc& machine, std::uint32_t selector_value) {
        auto it = bases_.find(selector_value);
        if (it == bases_.end()) it = bases_.emplace(selector_value, selector_base(machine, selector_value)).first;
        return it->second;
    }
    std::uint64_t address(Uc& machine, const Operand16& mem) {
        auto reg = [&](int id) -> std::int64_t { return id < 0 ? 0 : static_cast<std::int64_t>(machine.reg_read(id)); };
        if (mem.segment < 0) throw UsageError("a memory operand without a segment register");
        const std::uint64_t off = static_cast<std::uint64_t>(mem.disp + reg(mem.base) + reg(mem.index)) & 0xFFFF;
        return segment_base_of(machine, static_cast<std::uint32_t>(machine.reg_read(mem.segment))) + off;
    }
    // An operand's value, and where it was loaded from when it is that load's register or a memory place.
    std::pair<std::uint64_t, std::optional<std::uint64_t>> value(Uc& machine, const Operand16& op) {
        const std::uint64_t mask = op.size >= 8 ? ~0ULL : ((1ULL << (8 * op.size)) - 1);
        if (op.kind == Operand16::Kind::Imm) return {static_cast<std::uint64_t>(op.imm) & mask, std::nullopt};
        if (op.kind == Operand16::Kind::Reg) {
            std::optional<std::uint64_t> where;
            if (auto at = loaded_.find(op.parent); at != loaded_.end() && at->second.second == op.size) where = at->second.first;
            return {machine.reg_read(op.reg) & mask, where};
        }
        const std::uint64_t a = address(machine, op);
        const Bytes b = machine.mem_read(a, op.size);
        std::uint64_t v = 0;
        for (std::size_t i = 0; i < b.size() && i < 8; ++i) v |= static_cast<std::uint64_t>(b[i]) << (8 * i);
        return {v, a};
    }

    std::vector<native_trace::BranchEntry>& log_;
    std::uint32_t cs_base_;
    OffsetRange range_;
    std::optional<Pending> pending_;                 // a conditional jump just run, its two landing places
    std::optional<native_trace::BranchCompare> compare_;   // the comparison in force
    bool late_ = true;                               // Setup::late_compares
    std::shared_ptr<const Decoded16> unread_;        // ... one whose operand was not mapped yet
    std::map<std::string, std::pair<std::uint64_t, unsigned>> loaded_;   // register -> (address, size) it was loaded from; lookup only
    std::map<std::uint32_t, std::uint64_t> bases_;   // a selector's base, read once
    std::unordered_map<std::string, std::shared_ptr<const Decoded16>> cache_;   // (offset, bytes) -> decoded
};

// ---- a recorded call's LDT ---------------------------------------------------------------------------------------------------------
// Builds an LDT holding a recorded call's selectors (each index of it present: a selector not recorded names scratch), maps what they
// name, and loads LDTR. Returns the selectors the system had that name something here; `code_bases` the linear bases of the recorded
// system's code (by selector, RPL 3).
//
// With a snapshot (the whole of memory at the call, and where the LDT was in it) every selector the system had names its bytes there --
// a selector a callee hands back as much as one among the arguments.
std::set<std::uint16_t> load_recorded_ldt(Uc& machine, const RecordedCall& call, std::optional<std::uint32_t> data_base,
                                          std::map<std::uint16_t, std::uint64_t>& code_bases) {
    const bool snap = call.snapshot && !call.snapshot->memory.empty();
    const std::array<std::uint8_t, 8> scratch3 = descriptor(kScratchBase, kLimit, false, 3);
    const unsigned need = static_cast<unsigned>(std::max<std::uint32_t>(call.ss, call.data_selector.value_or(0)) >> 3);
    Bytes table;
    unsigned count = 0;
    auto fill_to = [&](unsigned entries) {
        for (; count < entries; ++count) put_descriptor(table, count, scratch3);
    };
    std::map<std::uint16_t, RecordedSegment> recorded = call.ldt;
    if (snap) {
        const Bytes& mem = call.snapshot->memory;
        machine.mem_map(kSnapshotBase, (mem.size() + 0xFFFF) & ~std::size_t{0xFFFF});
        machine.mem_write(kSnapshotBase, mem);
        const std::uint32_t at = call.snapshot->ldt_at;
        const unsigned n = (call.snapshot->ldt_limit + 1) / 8;
        fill_to(n);
        for (unsigned i = 1; i < n; ++i) {
            if (static_cast<std::uint64_t>(at) + 8u * i + 8 > mem.size()) continue;
            const ByteView d(mem.data() + at + 8u * i, 8);
            if (!((d[5] & 0x80) && (d[5] & 0x10))) continue;   // not present, or not code or data
            const std::uint32_t base = base_of(d);
            const std::uint32_t limit = static_cast<std::uint32_t>(d[0] | (d[1] << 8));
            if (static_cast<std::uint64_t>(base) + limit >= mem.size()) continue;
            if (d[5] & 8) {
                // Code of the running system -- Windows', another module's, a callback: not run, but called as an import is, in the
                // sentinel segment, answered and returned from. Conforming, so a far call from the tracer's level 0 to an RPL 3
                // selector is allowed; run where it was, a level-3 segment, it faulted on both sides.
                put_descriptor(table, i, conforming_code(kSentinelBase));
                continue;
            }
            put_descriptor(table, i, descriptor(kSnapshotBase + base, limit, false, 3));
        }
        recorded.clear();
        for (unsigned i = 1; i < n; ++i) {
            if (static_cast<std::uint64_t>(at) + 8u * i + 8 > mem.size()) continue;
            if ((mem[at + 8u * i + 5] & 0x98) == 0x98)
                code_bases[static_cast<std::uint16_t>((i << 3) | 7)] = kSnapshotBase + base_of(ByteView(mem.data() + at + 8u * i, 8));
        }
    } else {
        unsigned top = 1;
        for (const auto& [sel, segment] : recorded) top = std::max<unsigned>(top, sel >> 3);
        top = std::max<unsigned>({top, static_cast<unsigned>(call.ss >> 3), static_cast<unsigned>(call.data_selector.value_or(0) >> 3)});
        fill_to(top + 1);
    }
    fill_to(need + 1);
    auto put = [&](std::uint32_t sel, std::uint32_t base, bool code) { put_descriptor(table, sel >> 3, descriptor(base, kLimit, code, 3)); };
    unsigned k = 0;
    for (const auto& [sel, segment] : recorded) {   // (sorted by selector: each recorded segment's copy has a window of its own)
        const unsigned index = k++;
        if (!(sel & 4)) continue;
        const std::uint32_t base = kForeignBase + index * kSegmentStride;
        machine.mem_map(base, kSegmentStride);
        const std::size_t keep = std::min<std::size_t>(segment.bytes.size(), kSegmentStride);
        if (keep) machine.mem_write(base, ByteView(segment.bytes.data(), keep));
        put(sel, base, segment.code);
    }
    put(call.ss, kStackBase, false);
    if (call.data_selector && *call.data_selector && data_base) put(*call.data_selector, *data_base, false);
    if (snap) {
        for (const auto& [sel, segment] : call.own) {   // the module's own code segments: a window each, where a far call is sent on by name
            const std::uint32_t base = kOwnBase + segment * kSegmentStride;
            map_if_free(machine, base, kSegmentStride);
            put_descriptor(table, sel >> 3, conforming_code(base));
        }
    }
    machine.mem_map(kLdtAddress, (table.size() + emulator::kPage - 1) / emulator::kPage * emulator::kPage);
    machine.mem_write(kLdtAddress, table);
    machine.reg_write_descriptor(regs().ldtr, {0, kLdtAddress, static_cast<std::uint32_t>(table.size() - 1), 0x82});
    std::set<std::uint16_t> known;
    if (snap) {
        for (unsigned i = 1; i < table.size() / 8; ++i) known.insert(static_cast<std::uint16_t>((i << 3) | 7));
    } else {
        for (const auto& [sel, segment] : recorded)
            if (sel & 4) known.insert(sel);
    }
    known.insert(call.ss);
    if (call.data_selector && *call.data_selector) known.insert(*call.data_selector);
    return known;
}

std::uint32_t hash32(std::string_view text) {   // the first four bytes of the SHA-1 as a number: the made-up result of a call
    const crypto::Sha1Digest d = crypto::sha1(as_bytes(text));
    return (static_cast<std::uint32_t>(d[0]) << 24) | (static_cast<std::uint32_t>(d[1]) << 16) | (static_cast<std::uint32_t>(d[2]) << 8) | d[3];
}

}  // namespace

// ---- module functions ---------------------------------------------------------------------------------------------------------------

std::array<std::uint8_t, 8> descriptor(std::uint32_t base, std::uint32_t limit, bool code, unsigned dpl, bool big) {
    std::array<std::uint8_t, 8> d{};
    d[0] = static_cast<std::uint8_t>(limit & 0xFF);
    d[1] = static_cast<std::uint8_t>((limit >> 8) & 0xFF);
    d[2] = static_cast<std::uint8_t>(base & 0xFF);
    d[3] = static_cast<std::uint8_t>((base >> 8) & 0xFF);
    d[4] = static_cast<std::uint8_t>((base >> 16) & 0xFF);
    d[5] = static_cast<std::uint8_t>(0x80 | ((dpl & 3) << 5) | 0x10 | (code ? 0xA : 0x2));   // present, DPL, code or data
    d[6] = static_cast<std::uint8_t>(((big ? 0x4 : 0x0) << 4) | ((limit >> 16) & 0xF));      // flags nibble | limit 19:16
    d[7] = static_cast<std::uint8_t>((base >> 24) & 0xFF);
    return d;
}

std::uint32_t selector_base(Uc& machine, std::uint32_t selector_value) {
    try {
        return base_of(machine.mem_read(kGdtAddress + static_cast<std::uint64_t>(selector_value >> 3) * 8, 8));
    } catch (const UcFault&) {
        return 0;
    }
}

std::uint16_t Heaps::alloc_heap(std::uint32_t size) {
    // Take a GDT index near the top (the table was padded with scratch there; overwrite with a real data descriptor onto a fresh window)
    // and map that window.
    const unsigned index = kHeapTop - 8 - made_;
    const std::uint32_t base = kHeapBase + made_ * kHeapStride;
    ++made_;
    map_if_free(machine_, base, (static_cast<std::uint64_t>(size) + 0xFFF) / 0x1000 * 0x1000);
    const std::array<std::uint8_t, 8> d = descriptor(base, kLimit, false);
    machine_.mem_write(kGdtAddress + static_cast<std::uint64_t>(index) * 8, ByteView(d));
    const std::uint16_t sel = selector(index);
    blocks_[sel] = {base, size};
    return sel;
}

std::string Trace16::exit_text() const {
    switch (ending) {
        case Ending::Returned: return "ret";
        case Ending::Truncated: return "truncated";
        case Ending::BadOrdinal: return "bad-ordinal";
        case Ending::Faulted: return "exception: " + fault_text;
        case Ending::Exited: return "exit";
    }
    return "ret";
}

ModelLookup models_of(knowledge::Knowledge& kb) {
    return [&kb](std::string_view api) -> std::optional<StubModel> {
        std::string up = text::upper(api);
        const std::size_t dot = up.find('.');
        std::string fn = dot == std::string::npos ? up : up.substr(dot + 1);
        // KERNEL's numbers for the functions modelled, for when the call is reported by number ("KERNEL.@15")
        if (fn.starts_with('@') && up.starts_with("KERNEL")) {
            if (const std::optional<std::int64_t> number = text::parse_int<std::int64_t>(std::string_view(fn).substr(1))) {
                const knowledge::Rows rows = kb.table("win16", "kernel_ordinal");
                if (const knowledge::Value* named = rows.find(std::to_string(*number)); named && named->text()) fn = *named->text();
            }
        }
        const std::optional<knowledge::Value> model = kb.api_model("win16", fn);
        if (!model) return std::nullopt;
        auto word = [&](std::string_view key) -> std::optional<ModelWord> {
            const knowledge::Value* v = model->get(key);
            if (!v) return std::nullopt;
            if (const std::optional<std::int64_t> number = v->integer()) return ModelWord{*number};
            if (const std::string* t = v->text()) {
                if (*t == "heap") return ModelWord{FromHeap{}};
                if (t->starts_with("arg")) {
                    if (const auto index = text::parse_int<std::size_t>(std::string_view(*t).substr(3))) return ModelWord{FromArgument{*index}};
                }
            }
            throw FormatError("win16 api_model", 0, std::format("{}: a stand-in value that is neither a number, \"heap\" nor \"argN\"", fn));
        };
        StubModel out{word("ax"), word("dx"), word("pop"), {}};
        if (const knowledge::Value* fill = model->get("fill"); fill != nullptr && fill->text() != nullptr) {
            for (std::string_view part : text::split(*fill->text(), ',')) {
                const std::size_t colon = part.find(':');
                if (colon == std::string_view::npos) throw FormatError("win16 api_model", 0, std::format("{}: fill \"{}\" is not arg:bytes", fn, part));
                const auto arg = text::parse_int<std::size_t>(text::trim(part.substr(0, colon)));
                const auto bytes = text::parse_int<std::uint32_t>(text::trim(part.substr(colon + 1)));
                if (!arg || !bytes) throw FormatError("win16 api_model", 0, std::format("{}: fill \"{}\" is not arg:bytes", fn, part));
                out.fills.push_back({*arg, *bytes});
            }
        }
        return out;
    };
}

Run record(const std::shared_ptr<const Trace16>& trace) {
    const Trace16& t = *trace;
    Run run;
    run.exit = t.exit_text();
    const bool ran = t.ending != Ending::BadOrdinal;
    run.results.insert_or_assign("AX", ran ? Register{static_cast<std::uint64_t>(t.ax)} : Register{});
    run.results.insert_or_assign("DX:AX", ran ? Register{static_cast<std::uint64_t>(t.dx_ax)} : Register{});
    for (const native_trace::MemWrite& w : t.observed.mem_writes)
        run.writes.push_back({w.addr, static_cast<std::uint32_t>(w.size), w.value, w.old, false});
    for (const ImportHit& h : t.imports_hit) run.calls.push_back({h.api, h.args_stack, CallDetail{h}});
    if (t.io) {
        for (const ports16::LogEntry& e : *t.io) {
            const char* kind = e.kind == ports16::Access::In ? "in" : e.kind == ports16::Access::Out ? "out" : "...";
            run.io.push_back({e.step, kind, e.port, e.value, std::nullopt});
        }
    }
    if (ran) {
        run.stack = t.sp_delta;
        Preserved kept;   // SI DI DS as they went in and came out
        kept.insert_or_assign("SI", SavedRegister{t.entry_regs.si, t.exit_regs.si});
        kept.insert_or_assign("DI", SavedRegister{t.entry_regs.di, t.exit_regs.di});
        kept.insert_or_assign("DS", SavedRegister{t.entry_regs.ds, t.exit_regs.ds});
        run.preserved = std::move(kept);
        run.steps = static_cast<std::uint64_t>(t.observed.insn_count);
    }
    run.path = t.observed.path;
    run.truncated = t.observed.truncated;
    run.endian = Endian::Little;
    run.raw = trace;
    return run;
}

// ---- one run --------------------------------------------------------------------------------------------------------------------------

struct Runner::Impl {
    Environment env;
    std::mutex lock;   // guards the three tables below, which every thread asking this Runner shares
    std::map<std::tuple<std::string, std::uint64_t, std::int64_t, DataPlace>, std::shared_ptr<const Loaded>> loaded;   // (path, size, mtime, where its data is) -> the module; lookup only
    std::map<std::pair<std::uint32_t, std::uint32_t>, Bytes> tails;                                         // (data base, segment end) -> the pattern to 64K
    std::map<std::pair<std::string, std::uint64_t>, std::uint32_t> retf;                                    // (recording, address) -> bytes its `retf n` removes

    std::unique_ptr<Uc> new_machine() const {
        std::unique_ptr<Uc> machine = env.open_engine ? env.open_engine() : unicorn_uc::open_x86(32);
        machine->speed_up();   // the same reads, for less
        return machine;
    }

    std::vector<std::unique_ptr<KeptMachine>> kept;   // machines no run is using, the last used at the end (guarded by `lock`)

    // A machine with the module laid out; none where such a machine cannot be kept (the run lays out one of its own).
    std::unique_ptr<KeptMachine> take(const std::shared_ptr<const Loaded>& of) {
        static const bool off = env::flag("CB_NO_KEPT_MACHINES");
        if (off || env.open_engine || emu::unicorn::is_own()) return nullptr;
        {
            const std::lock_guard<std::mutex> hold(lock);
            for (auto it = kept.rbegin(); it != kept.rend(); ++it) {
                if ((*it)->module() != of.get()) continue;
                std::unique_ptr<KeptMachine> found = std::move(*it);
                kept.erase(std::next(it).base());
                return found;
            }
        }
        return std::make_unique<KeptMachine>(new_machine(), of);
    }

    // Takes a machine back after a run that ended as it should.
    void give_back(std::unique_ptr<KeptMachine> machine) {
        try {
            if (!machine->put_back()) return;
        } catch (const Error& e) {   // not put back: the next run makes its own
            log::debug(std::format("windows16: a machine was not kept: {}", e.what()));
            return;
        }
        static const std::size_t most = 2 * std::max<std::size_t>(std::thread::hardware_concurrency(), 1);   // (each thread runs an original and its rebuild)
        std::unique_ptr<KeptMachine> oldest;   // (closed outside the lock)
        const std::lock_guard<std::mutex> hold(lock);
        if (kept.size() >= most) {
            oldest = std::move(kept.front());
            kept.erase(kept.begin());
        }
        kept.push_back(std::move(machine));
    }

    std::shared_ptr<const Loaded> module(const std::filesystem::path& path, DataPlace data_place = DataPlace::Window) {
        std::error_code ec;
        const std::uint64_t size = std::filesystem::file_size(path, ec);
        if (ec) throw NotFoundError(path, ec.value());
        const auto written = cb::fs::last_write_time(path, ec);   // (not the library's: GCC's gives whole seconds, and a program built again within one was the old one)
        if (ec) throw NotFoundError(path, ec.value());
        // (a file system's clock moves in steps, 4 ms on Linux: a file written just now may be written again without its time showing it)
        const auto age = std::filesystem::file_time_type::clock::now() - written;
        if (age > std::chrono::milliseconds(-50) && age < std::chrono::milliseconds(50)) return load_module(path, env.module_slot, data_place);
        const std::int64_t stamp = written.time_since_epoch().count();
        const auto key = std::make_tuple(path.lexically_normal().generic_string(), size, stamp, data_place);
        {
            const std::lock_guard<std::mutex> hold(lock);
            if (const auto it = loaded.find(key); it != loaded.end()) return it->second;
        }
        std::shared_ptr<const Loaded> made = load_module(path, env.module_slot, data_place);   // (two threads may both load it: the later keeps the earlier's)
        const std::lock_guard<std::mutex> hold(lock);
        return loaded.emplace(key, std::move(made)).first->second;
    }

    // The bytes of arguments the recorded system's code at selector:offset removes: its first `retf n` (0 for a plain retf, or none
    // found in the next 8K).
    std::uint32_t retf_bytes(const RecordedCall& call, std::uint64_t code_base, std::uint32_t offset) {
        if (!call.snapshot || call.snapshot->memory.empty()) return 0;
        const Bytes& mem = call.snapshot->memory;
        const std::uint64_t at = code_base - kSnapshotBase + offset;
        const auto key = std::make_pair(call.key, at);
        if (!call.key.empty()) {
            const std::lock_guard<std::mutex> hold(lock);
            if (const auto it = retf.find(key); it != retf.end()) return it->second;
        }
        std::uint32_t got = 0;
        if (at < mem.size()) {
            const ByteView chunk(mem.data() + at, std::min<std::size_t>(0x2000, mem.size() - static_cast<std::size_t>(at)));
            thread_local platforms::DecoderSet decoders;
            decoders.get(platforms::Arch::X86, 16, false).each(chunk, offset, 0, [&](const cs_insn& ins) {
                const std::string_view mn = ins.mnemonic;
                if (mn != "retf" && mn != "lret") return true;
                const std::string_view ops = ins.op_str;
                got = ops.empty() ? 0 : text::parse_int<std::uint32_t>(ops, 0).value_or(0);
                return false;
            });
        }
        if (!call.key.empty()) {
            const std::lock_guard<std::mutex> hold(lock);
            retf[key] = got;
        }
        return got;
    }

    // The pattern a data segment's tail is filled with: bytes [from, 64K) of a hash of the address.
    const Bytes& tail(std::uint32_t base, std::uint32_t from) {
        const std::lock_guard<std::mutex> hold(lock);
        auto it = tails.find({base, from});
        if (it == tails.end()) {
            Bytes t;
            for (std::uint32_t a = from; a < kWindow; ++a)
                t.push_back(static_cast<std::uint8_t>(((static_cast<std::uint64_t>(base) + a) * 0x9E3779B1ULL >> 13) & 0xFF));
            it = tails.emplace(std::make_pair(base, from), std::move(t)).first;
        }
        return it->second;
    }
};

namespace {

// Everything one run is: its machine, the module on it, the record being made, and the events the recorder hands up.
class Execution {
public:
    Execution(Runner::Impl& runner, std::shared_ptr<const Loaded> module, const Setup& setup, const ImportStub& stub)
        : runner_(runner), mod_(std::move(module)), setup_(setup), stub_(stub), kept_(runner.take(mod_)),
          machine_(kept_ ? nullptr : runner.new_machine()), uc_(kept_ ? kept_->uc() : *machine_) {}
    ~Execution() {
        if (kept_ && ended_) runner_.give_back(std::move(kept_));
    }
    Execution(const Execution&) = delete;
    Execution& operator=(const Execution&) = delete;

    // The function as the setup names it: its segment and offset; nullopt for an ordinal the entry table does not have.
    std::optional<CodePoint> locate(const Function& f) const {
        if (const auto* point = std::get_if<CodePoint>(&f)) {
            mod_->base_of_segment(point->segment);   // (UsageError for a segment the module does not have)
            return *point;
        }
        const std::uint32_t ordinal = std::get<Ordinal>(f).number;
        if (ordinal < 1 || ordinal > mod_->entries.size()) return std::nullopt;
        const formats::ne::Entry& e = mod_->entries[ordinal - 1];
        if (e.kind == formats::ne::Entry::Kind::Unused) return std::nullopt;
        mod_->base_of_segment(e.segment);
        return CodePoint{e.segment, e.offset};
    }

    Trace16 run(const CodePoint& where, const std::optional<std::uint32_t>& ordinal) {
        seg_ = where.segment;
        offset_ = where.offset;
        cs_base_ = mod_->base_of_segment(seg_);
        if (!kept_) lay_out(uc_, *mod_);
        ds_sel_ = mod_->autodata ? mod_->selector_of(mod_->autodata) : selector(kStackSlot);
        if (ds_sel_ == 0) ds_sel_ = selector(kStackSlot);   // DGROUP; the stack's where the module has none
        const std::optional<std::uint32_t> data_base = mod_->data_base();
        std::vector<std::uint16_t> args = setup_.args;
        if (args.empty()) args.assign(setup_.arity, 0);
        const RecordedCall* context = setup_.context;
        if (context) known_ = load_recorded_ldt(uc_, *context, data_base, code_bases_);

        write_data(data_base);
        enter(where, args);

        rec_.module = mod_->name;
        rec_.ordinal = ordinal;
        rec_.segment = seg_;
        rec_.offset = offset_;
        rec_.args = args;
        rec_.layout.segment_bases = mod_->bases;
        rec_.layout.data_base = data_base;
        rec_.layout.autodata_segment = mod_->autodata;
        for (std::uint32_t i = 1; i <= mod_->bases.size(); ++i) {
            if (i != mod_->autodata) code_at_[static_cast<std::uint16_t>(mod_->selector_of(i) & ~3)] = mod_->bases[i - 1];
        }
        for (const auto& [place, callee] : setup_.callees) {
            if (callee.handed_out) places_[place] = callee.name;
            if (place.seg >= 1 && place.seg <= mod_->bases.size() && !(place.seg == seg_ && place.off == offset_))
                intercept_[mod_->bases[place.seg - 1u] + place.off] = &callee;
        }

        native_win16::Options o;
        o.eip_id = regs().eip;
        o.near_entry = setup_.near_entry;
        o.fill = setup_.fill_pages;
        o.null_faults = setup_.null_faults && !mod_->real_mode;   // (there every number is a segment, and 0 the first)
        o.cap = setup_.insn_cap;
        o.cs_base = cs_base_;
        o.near_ret = static_cast<std::uint64_t>(cs_base_) + kNearReturn;
        o.far_ret = static_cast<std::uint64_t>(kSentinelBase) + kFarReturn;
        o.sent_lo = kSentinelBase;
        o.sent_hi = static_cast<std::uint64_t>(kSentinelBase) + 0x10000;
        o.snap_base = kSnapshotBase;
        o.governor = runner_.env.governor;
        for (const auto& [address, callee] : intercept_) o.intercept.push_back(address);
        if (setup_.shadow) o.shadow = static_cast<tracer::Shadow*>(setup_.shadow->handle());
        if (context) o.own = native_trace::AddressRange{kOwnBase, static_cast<std::uint64_t>(kOwnBase) + 0x1000000};
        for (const std::uint32_t at : setup_.watched) o.watched.push_back(static_cast<std::uint64_t>(cs_base_) + at);
        o.handlers.on_watched = [this](std::int64_t address, std::int64_t n) { pointer_call(address, n); };
        o.handlers.on_sentinel = [this](std::int64_t address, std::int64_t n) { sentinel(address, n); };
        o.handlers.on_intercept = [this](std::int64_t address, std::int64_t n) { answer(address, n); };
        o.handlers.on_interrupt = [this](std::int64_t number, std::int64_t n) { interrupt(number, n); };
        o.handlers.on_own = [this](std::int64_t address, std::int64_t n) { return own(address, n); };
        std::unique_ptr<BranchLog> branch_log;
        if (setup_.branches) {
            rec_.branches.emplace();
            branch_log = std::make_unique<BranchLog>(*rec_.branches, cs_base_, *setup_.branches, setup_.late_compares);
            BranchLog* log = branch_log.get();
            o.on_step = [this, log](std::uint64_t address) { log->step(uc_, address); };
            o.step_lo = static_cast<std::uint64_t>(cs_base_) + setup_.branches->lo;
            o.step_hi = static_cast<std::uint64_t>(cs_base_) + setup_.branches->hi - 1;
        }
        if (kept_) o.seat = &kept_->seat();
        native_win16::Run recorder(static_cast<uc_struct*>(uc_.handle()), std::move(o));
        const auto start = [&](std::uint64_t at) {
            try {
                uc_.emu_start(at, kSentinelBase, 0, static_cast<std::uint64_t>(setup_.insn_cap) + 1);
            } catch (const UcFault&) {
                if (std::exception_ptr e = recorder.step_raised()) std::rethrow_exception(e);
                throw;
            }
            if (std::exception_ptr e = recorder.step_raised()) std::rethrow_exception(e);
        };
        // (the ports' device model has hooks of its own, attached after the recorder's: asked when a port is used, not in the code translated)
        std::unique_ptr<ports16::Devices> devices;
        std::unique_ptr<ports16::PortHooks> port_hooks;
        if (setup_.ports) {
            devices = std::make_unique<ports16::Devices>([&recorder] { return static_cast<std::uint64_t>(recorder.count()); });
            port_hooks = std::make_unique<ports16::PortHooks>(static_cast<uc_struct*>(uc_.handle()), *devices);
        }

        // The prelude: setup calls first (sharing this machine's DGROUP and the import stand-ins), their trace then discarded so only the
        // main function's memory and imports are captured.
        for (const PreludeCall& call : setup_.prelude) {
            const std::optional<CodePoint> at = locate(call.function);
            if (!at) throw UsageError("a prelude call by an ordinal the entry table does not have");
            std::vector<std::uint16_t> pargs = call.args;
            enter(*at, pargs);
            try {
                start(at->offset);
            } catch (const UcFault&) {   // a prelude that faults has done what it did
            }
            if (std::exception_ptr e = recorder.raised()) std::rethrow_exception(e);   // what a callback raised in it
        }
        if (!setup_.prelude.empty()) {
            recorder.reset();
            rec_.imports_hit.clear();
            rec_.pointer_calls.clear();
            rec_.prelude_ran = setup_.prelude.size();
            if (devices) devices->clear_log();   // the devices keep their state
            enter(where, args);
        }

        // The register file the main function sees at entry (the implicit inputs behind the decompiler's in_ / unaff_ pseudo-variables).
        const RegIds& r = regs();
        rec_.entry_regs = {low16(uc_.reg_read(r.eax)), low16(uc_.reg_read(r.ebx)), low16(uc_.reg_read(r.ecx)), low16(uc_.reg_read(r.edx)),
                           low16(uc_.reg_read(r.esi)), low16(uc_.reg_read(r.edi)), low16(uc_.reg_read(r.ebp)), low16(uc_.reg_read(r.cs)),
                           low16(uc_.reg_read(r.ds)), low16(uc_.reg_read(r.es)), low16(uc_.reg_read(r.ss))};
        if (setup_.shadow) {
            std::vector<native_shadow::Place> places;
            if (!context) {
                for (const auto& [at, value] : arg_places_) places.push_back({std::uint64_t{at}, std::uint64_t{value}, std::nullopt});
            }
            setup_.shadow->enter(places);
        }

        std::optional<std::string> failed;
        try {
            start(offset_);
        } catch (const UcFault& e) {
            failed = e.what();
        }
        rec_.observed = recorder.collect();   // the record, then what a callback raised in the run
        if (std::exception_ptr e = recorder.raised()) std::rethrow_exception(e);
        if (!failed) {
            // Neither returned nor stopped by a hook: emu_start's own instruction count ran out -- just short of the cap, the skipped
            // calls counting too. That is a run cut off, as much as one the hook stops: "stopped" made a long loop in each build look
            // like an ending.
            rec_.ending = rec_.observed.returned ? Ending::Returned : exited_ ? Ending::Exited : Ending::Truncated;
            if (rec_.observed.limit_fault) {
                rec_.ending = Ending::Faulted;
                rec_.fault_text = "past the end of a segment";
            }
            if (rec_.observed.null_fault) {
                rec_.ending = Ending::Faulted;
                rec_.fault_text = "through a null selector";
            }
            // (nor is running on to the end of the segment a return: NETDI's 36:3148, its return address written over by a text with no end, went off into
            // the nothing after its segment's code, zeros that do no harm, and came to where a near return goes by the instruction before it)
            if (rec_.ending == Ending::Returned && setup_.near_entry && !rec_.observed.path.empty()) {
                const std::uint64_t last = rec_.observed.path.back(), back = static_cast<std::uint64_t>(cs_base_) + kNearReturn;
                std::uint16_t zeros = 1;
                if (last + 2 == back) zeros = word_at(uc_, static_cast<std::uint32_t>(last));
                if (zeros == 0) {
                    rec_.ending = Ending::Faulted;
                    rec_.fault_text = "ran on past the code of its segment";
                }
            }
            if (rec_.interrupt) failed = "Unhandled CPU exception (UC_ERR_EXCEPTION)";   // (the hook stopped it as Unicorn says it unhooked)
        }
        if (failed) {
            rec_.ending = Ending::Faulted;
            rec_.fault_text = *failed;
            describe_fault();
        }
        rec_.ax = low16(uc_.reg_read(r.eax));
        rec_.sp_delta = static_cast<std::uint16_t>(((uc_.reg_read(r.esp) & 0xFFFF) - entry_sp_) & 0xFFFF);   // the return address, plus any arguments removed
        rec_.overran = word_at(uc_, kStackBase + entry_sp_) != (setup_.near_entry ? kNearReturn : kFarReturn);
        rec_.code_base = cs_base_;
        rec_.exit_regs = {low16(uc_.reg_read(r.esi)), low16(uc_.reg_read(r.edi)), low16(uc_.reg_read(r.ds))};
        rec_.dx_ax = (static_cast<std::uint32_t>(low16(uc_.reg_read(r.edx))) << 16) | rec_.ax;
        rec_.n_imports = mod_->imports.size();
        if (devices) rec_.io = std::vector<ports16::LogEntry>(devices->log().begin(), devices->log().end());
        ended_ = true;
        return std::move(rec_);
    }

    Uc& machine() { return uc_; }
    Trace16& record() { return rec_; }

private:
    // The data segment as the setup wants it: the image over its start, the original's tail, the controlled inputs.
    void write_data(const std::optional<std::uint32_t>& data_base) {
        if (!setup_.data_image.empty() && data_base) {
            const std::size_t keep = std::min<std::size_t>(setup_.data_image.size(), kWindow);
            uc_.mem_write(*data_base, ByteView(setup_.data_image.data(), keep));
        }
        if (setup_.data_end && data_base) {
            const std::uint32_t base = *data_base;
            const std::uint32_t start = setup_.data_image.empty() ? setup_.data_end->image_end : static_cast<std::uint32_t>(setup_.data_image.size());
            if (!kept_ || !kept_->has(base))   // (a window of a kept machine is mapped whole)
                for (std::uint64_t page = (static_cast<std::uint64_t>(base) + start) & ~std::uint64_t{0xFFF}; page < static_cast<std::uint64_t>(base) + kWindow; page += 0x1000)
                    map_if_free(uc_, page, 0x1000);
            if (setup_.data_end->segment_end > start) uc_.mem_write(base + start, Bytes(setup_.data_end->segment_end - start, 0));
            if (setup_.data_end->segment_end < kWindow) {
                const Bytes& tail = runner_.tail(base, setup_.data_end->segment_end);
                // (an application's stack is above it, and holds nothing yet)
                const std::uint32_t until = setup_.data_place == DataPlace::Stack ? std::max(setup_.data_end->segment_end, kSharedStackLow) : kWindow;
                uc_.mem_write(base + setup_.data_end->segment_end, ByteView(tail.data(), until - setup_.data_end->segment_end));
            }
        }
        for (const MemoryInit& init : setup_.mem_init) {
            std::uint64_t at = 0;
            if (const auto* in_data = std::get_if<DataOffset>(&init.where)) {
                if (!data_base || in_data->offset + init.data.size() > kWindow) continue;   // no data segment, or past its end
                at = static_cast<std::uint64_t>(*data_base) + in_data->offset;
            } else {
                at = std::get<std::uint32_t>(init.where);
            }
            try {
                uc_.mem_write(at, init.data);
                if (kept_) kept_->forget(at, init.data.size());
            } catch (const UcFault&) {   // nothing mapped there: not an input
            }
        }
    }

    // Sets up the frame of one call and points CS:IP at it: Pascal arguments pushed left to right, then a far-return place in the
    // sentinel segment (a near return offset for a near function), DS and ES at DGROUP.
    void enter(const CodePoint& at, const std::vector<std::uint16_t>& args) {
        const RegIds& r = regs();
        if (setup_.context) return enter_recorded(at);
        std::uint32_t sp = setup_.stack_top;
        arg_places_.clear();
        for (const std::uint16_t a : args) {
            sp = (sp - 2) & 0xFFFF;
            put_word(uc_, kStackBase + sp, a);
            arg_places_.emplace_back(kStackBase + sp, a);
        }
        if (setup_.near_entry) {
            sp = (sp - 2) & 0xFFFF;
            put_word(uc_, kStackBase + sp, kNearReturn);
        } else {
            // a far return goes to a place of its own in the sentinel segment (it once went to offset 0 of the function's own segment,
            // which ran whatever was there)
            sp = (sp - 2) & 0xFFFF;
            put_word(uc_, kStackBase + sp, selector(kStackSlot + 1));
            sp = (sp - 2) & 0xFFFF;
            put_word(uc_, kStackBase + sp, kFarReturn);
        }
        entry_sp_ = sp;
        uc_.reg_write(r.ss, selector(kStackSlot));
        uc_.reg_write(r.esp, sp);
        uc_.reg_write(r.ds, ds_sel_);
        uc_.reg_write(r.es, ds_sel_);
        uc_.reg_write(r.eax, kEntryAx);   // a function that sets no result returns it
        if (setup_.interrupts) {   // (a function run beside its rebuild)
            uc_.reg_write(r.ebx, kEntryBx);
            uc_.reg_write(r.ecx, kEntryCx);
            uc_.reg_write(r.edx, kEntryDx);
        }
        if (setup_.registers) {
            uc_.reg_write(r.eax, (*setup_.registers)[0]);
            uc_.reg_write(r.edx, (*setup_.registers)[1]);
            uc_.reg_write(r.ebx, (*setup_.registers)[2]);
        }
        for (const auto& [name, reg] : {std::pair{"=AX", r.eax}, {"=DX", r.edx}, {"=BX", r.ebx}})
            if (const auto told = setup_.answers.find(name); told != setup_.answers.end()) {
                uc_.reg_write(reg, told->second & 0xFFFF);
                rec_.answered.emplace_back(name, told->second & 0xFFFF);
            }
        if (setup_.bp) uc_.reg_write(r.ebp, *setup_.bp);
        uc_.reg_write(r.cs, mod_->selector_of(at.segment));
        uc_.reg_write(r.eip, at.offset);
    }

    // The recorded call's own frame: its stack at its SP, its registers, its selectors.
    void enter_recorded(const CodePoint& at) {
        const RegIds& r = regs();
        const RecordedCall& c = *setup_.context;
        Bytes stack(c.stack.begin(), c.stack.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(c.stack.size(), kWindow)));
        stack.resize(kWindow, 0);
        uc_.mem_write(kStackBase, stack);
        const std::uint32_t sp = c.sp;
        if (setup_.near_entry) {
            put_word(uc_, kStackBase + sp, kNearReturn);
        } else {
            put_word(uc_, kStackBase + sp, kFarReturn);
            put_word(uc_, kStackBase + sp + 2, selector(kStackSlot + 1));
        }
        entry_sp_ = sp;
        // AX is the tracer's mark, not the recorded one: a function that sets no result hands back what AX held, and the recorded word
        // read as a result (sub_22_4008, a copy loop, "returned 1228h").
        uc_.reg_write(r.eax, kEntryAx);
        uc_.reg_write(r.ebx, c.regs.bx);
        uc_.reg_write(r.ecx, c.regs.cx);
        uc_.reg_write(r.edx, c.regs.dx);
        uc_.reg_write(r.esi, c.regs.si);
        uc_.reg_write(r.edi, c.regs.di);
        uc_.reg_write(r.ebp, c.regs.bp);
        // SS is the tracer's own: a stack selector must be of the running level, and the run's is 0; the recorded one, in the LDT, names the
        // same bytes for a pointer into the stack.
        uc_.reg_write(r.ss, selector(kStackSlot));
        uc_.reg_write(r.esp, sp);
        uc_.reg_write(r.ds, c.ds && known_.contains(*c.ds) ? *c.ds : ds_sel_);
        uc_.reg_write(r.es, c.es && known_.contains(*c.es) ? *c.es : ds_sel_);
        uc_.reg_write(r.cs, mod_->selector_of(at.segment));
        uc_.reg_write(r.eip, at.offset);
    }

    // The bytes a far pointer into one of the module's code segments points at, up to 32, to the first zero, in hexadecimal; "" when it is no such pointer.
    std::string text_in_code(std::uint16_t offset, std::uint16_t segment) {
        if ((segment & 7) != 0) return {};   // (a selector as the loader gives it: a number answered elsewhere, 9183h, is not one -- SETUPX's 24:0BA8)
        const auto base = code_at_.find(segment);
        if (base == code_at_.end()) return {};
        // (and only where the module has the address of something right before it that is no function: DEFRAG's 4:9A88 passes 1800h and, beside it, a selector on, and
        // the bytes that happen to be there are others in a rebuild. A place in a data segment is the same number in both)
        constexpr std::uint32_t kReach = 64;
        const std::uint32_t number = (static_cast<std::uint32_t>(segment) >> 3) - mod_->slot + 1;
        if (number == 0 || number > mod_->data_segments.size() || mod_->data_segments[number - 1]) return {};
        auto before = mod_->code_places.upper_bound({number, offset});
        do {
            if (before == mod_->code_places.begin()) return {};
            --before;
            if (before->first.seg != number || before->first.off + kReach <= offset) return {};
        } while (setup_.callees.contains(before->first));
        std::string out = "code:";
        try {
            for (const std::uint8_t b : uc_.mem_read(static_cast<std::uint64_t>(base->second) + offset, 32)) {
                if (b == 0) break;
                out += std::format("{:02x}", b);
            }
        } catch (const UcFault&) {   // the segment ends there
            return {};
        }
        return out;
    }

    // The words at the places in the running function's own arguments the `count` words at `first` in the stack point at: both builds are handed those at the
    // same places. (GDI's CreateRectRgn puts its four in the order of a RECT and passes its address: the C's compiler dropped three of the stores, and the
    // address alone was compared.)
    std::vector<std::pair<std::size_t, std::vector<std::uint16_t>>> own_arguments(std::uint32_t first, std::size_t count) {
        std::vector<std::pair<std::size_t, std::vector<std::uint16_t>>> out;
        if (!setup_.argument_places) return out;
        const std::uint32_t low = 0xFFF0 - 2 * static_cast<std::uint32_t>(arg_places_.size());
        for (std::size_t k = 0; k < count; ++k) {
            const std::uint32_t w = word_at(uc_, kStackBase + ((first + 2 * k) & 0xFFFF));
            if (w < low || w >= 0xFFF0 || w % 2 != 0) continue;
            std::vector<std::uint16_t>& there = out.emplace_back(k, std::vector<std::uint16_t>()).second;
            for (std::uint32_t at = w; at < 0xFFF0 && there.size() < 4; at += 2) there.push_back(word_at(uc_, kStackBase + at));
        }
        return out;
    }

    void pointer_call(std::int64_t address, std::int64_t n) {
        constexpr std::size_t kMostCalls = 256, kMostWords = 40;
        if (rec_.pointer_calls.size() >= kMostCalls) return;
        const RegIds& r = regs();
        PointerCall& c = rec_.pointer_calls.emplace_back();
        c.at = static_cast<std::uint32_t>(address - cs_base_);
        c.n = n;
        c.sp = low16(uc_.reg_read(r.esp));
        c.bp = low16(uc_.reg_read(r.ebp));
        c.below_entry = (entry_sp_ - c.sp) & 0xFFFFu;
        c.calls_before = rec_.calls_out.size() + rec_.imports_hit.size();
        for (std::uint32_t at = c.sp; at + 2 <= 0x10000 && c.words.size() < kMostWords; at += 2) c.words.push_back(word_at(uc_, kStackBase + at));
    }

    // A call into another of the module's functions, recorded and answered.
    void answer(std::int64_t address, std::int64_t n) {
        const RegIds& r = regs();
        const Callee& callee = *intercept_.at(static_cast<std::uint64_t>(address));
        std::uint32_t pop = 0;
        if (callee.removes) pop = *callee.removes;
        else rec_.unsure = true;   // how many it removes is not known: the stack after it is not either
        const std::uint32_t spn = static_cast<std::uint32_t>(uc_.reg_read(r.esp) & 0xFFFF);
        const std::uint16_t ip = word_at(uc_, kStackBase + spn);
        const std::uint32_t cs = callee.far ? word_at(uc_, kStackBase + spn + 2) : static_cast<std::uint32_t>(uc_.reg_read(r.cs));
        const std::uint32_t first = spn + (callee.far ? 4 : 2);
        if (callee.makes_room) {   // (AX as at entry: a byte function's AH, which the probe left a piece of the stack's address in, is no result of its)
            const auto room = static_cast<std::uint32_t>(uc_.reg_read(r.eax) + 1) & 0xFFFE;
            uc_.reg_write(r.eax, kEntryAx);
            uc_.reg_write(r.esp, (first - room) & 0xFFFF);
            uc_.reg_write(r.cs, cs);
            uc_.reg_write(r.eip, ip);
            return;
        }
        std::vector<std::uint16_t> words;
        const std::uint32_t taken = pop != 0 || !callee.removes ? pop : callee.takes;   // (its arguments, whoever removes them)
        for (std::uint32_t k = 0; k < taken / 2; ++k) words.push_back(word_at(uc_, kStackBase + ((first + 2 * k) & 0xFFFF)) & (k < 32 && (callee.bytes >> k & 1) ? 0xFF : 0xFFFF));
        const std::size_t pushed = words.size();
        for (const auto& [bits, reg] : {std::pair{callee.ax, r.eax}, std::pair{callee.dx, r.edx}, std::pair{callee.bx, r.ebx}})
            if (bits != 0) words.push_back(static_cast<std::uint16_t>(uc_.reg_read(reg) & bits));
        rec_.calls_out.push_back({callee.name, words, static_cast<std::uint16_t>(spn), n, ip, own_arguments(first, pushed)});
        // The made-up result is made from the words as they compare between builds: a place in the stack, or the stack's or data's
        // selector, legitimately differs (USER's eleven RegisterClass callers kept a result made from their frame's address, and
        // "differed"). The text it is hashed from -- the name and the list of those words -- is fixed, so a recorded run replays.
        const std::uint64_t ss_now = uc_.reg_read(r.ss), ds_now = uc_.reg_read(r.ds);
        // (a word that was one less in the call before is a count, no selector, though it come to be the stack's: NETDI's 21:1F7C asks for one part of a text
        // after another, and at the 328th a word was written over the text's address, the caller's own argument)
        const auto last = last_words_.find(callee.name);
        const auto counted = [&](std::size_t i) { return last != last_words_.end() && i < last->second.size() && last->second[i] + 1 == words[i]; };
        std::vector<bool> counts(words.size() + 1);
        for (std::size_t i = 0; i < words.size(); ++i) counts[i] = counted(i);
        last_words_.insert_or_assign(callee.name, words);
        std::string same = "[";
        for (std::size_t i = 0; i < words.size(); ++i) {
            const std::uint16_t w = words[i];
            const std::optional<std::uint16_t> next = i + 1 < words.size() && !counts[i + 1] ? std::optional<std::uint16_t>(words[i + 1]) : std::nullopt;
            std::string item;
            std::string function;   // a callback: the function, wherever it sits
            if (next) {
                const std::int64_t segment = static_cast<std::int64_t>(*next >> 3) - mod_->slot + 1;
                if (segment >= 0 && (*next & 7) == 0)
                    if (const auto it = places_.find({static_cast<std::uint32_t>(segment), w}); it != places_.end()) function = it->second;
                    else if (const auto text = setup_.texts.find({static_cast<std::uint32_t>(segment), w}); text != setup_.texts.end()) function = text->second;
            }
            // (a text kept in the code is what it says: a rebuild has it at another offset, and SETUPX's 6:3C50, which opens a section by one, got another
            // handle to pass on)
            if (function.empty() && next) function = text_in_code(w, *next);
            if (!function.empty()) item = "'&" + function + "'";
            else if (w == ss_now) item = "'SS'";
            else if (w == ds_now) item = "'DS'";
            else if ((next && *next == ss_now) || (0xE000 <= w && w < 0xFFF0)) item = "'stack'";
            else item = std::to_string(w);
            same += (i ? ", " : "") + item;
        }
        same += "]";
        const std::uint32_t h = hash32(callee.name + same);
        // A place in the caller's stack handed over (`&local, SS`), the callee fills: a word made up the same way. Left as it was, the
        // caller read what its frame held before -- another thing in each build (LookupMenuHandle's result, written by sub_10_009C).
        if (setup_.shadow) {
            native_shadow::CallResult shadow_call;
            shadow_call.args_at = kStackBase + first;
            shadow_call.args = static_cast<std::int64_t>(pushed);
            shadow_call.why = "callee";
            setup_.shadow->after_call(uc_, shadow_call);
        }
        for (std::size_t i = 0; i + 1 < pushed; ++i) {
            if (words[i + 1] == ss_now && !counts[i + 1]) {
                const std::uint32_t made = ((h >> 7) ^ (0x9E37u * static_cast<std::uint32_t>(i + 1))) & 0xFFFF;
                const std::string told = hands_out_ ? std::format("{}#{}>{}+0b", callee.name, asked_[callee.name], i) : std::string();
                const bool room = setup_.byte_locals.contains(below_bp(words[i]));
                // (a word at the segment's last byte has one byte there: GDI's 34:88E6, its frame at an odd place, ended the run it was judged by)
                const std::size_t size = (i < 32 && (callee.writes_byte >> i & 1)) || room || (hands_out_ && setup_.answers.contains(told)) || words[i] == 0xFFFF ? 1 : 2;
                if (room) rec_.answered.emplace_back(told, made & 0xFF);
                const std::array<std::uint8_t, 2> bytes{static_cast<std::uint8_t>(made), static_cast<std::uint8_t>(made >> 8)};
                uc_.mem_write(kStackBase + words[i], ByteView(bytes.data(), size));
                if (setup_.shadow) setup_.shadow->written(kStackBase + words[i], size);
                // (two words asked for: NETDI's 42:03D6 hands on both of the flags NDIGETFLAGS gives it, and the second was what its frame held)
                if (setup_.fill_locals >= 2 && size == 2 && words[i] + 4 <= 0xFFF0 && words[i] % 2 == 0)
                    put_word(uc_, kStackBase + words[i] + 2, (made ^ 0x5A3Bu * (setup_.fill_salt + 1)) & 0xFFFF);
            }
        }
        const std::uint32_t nth = asked_[callee.name]++;
        for (std::size_t i = 0; i + 1 < pushed; ++i)
            if (words[i + 1] == ss_now && !counts[i + 1]) hand_out(callee.name, nth, i, words[i],
                                                                                 (i < 32 && (callee.writes_byte >> i & 1)) || setup_.byte_locals.contains(below_bp(words[i])));
        std::uint32_t result = setup_.vary != 0 ? varied_answer(callee.name, nth, setup_.vary) : h;
        std::string asked = std::format("{}#{}", callee.name, nth);
        if (const auto told = told_answer(setup_.answers, asked)) result = *told;
        rec_.answered.emplace_back(std::move(asked), result);
        if (callee.gives_service && result != 0) result = static_cast<std::uint32_t>(kImportSelector) << 16 | kServiceSlot;
        uc_.reg_write(r.eax, result & 0xFFFF);
        uc_.reg_write(r.edx, (result >> 16) & 0xFFFF);
        uc_.reg_write(r.esp, (first + pop) & 0xFFFF);
        uc_.reg_write(r.cs, cs);
        uc_.reg_write(r.eip, ip);
    }

    // How far below BP a place in the stack is. (BP as it is at the call: a function that calls itself has a frame each time. NETDI's 36:29D2)
    std::uint32_t below_bp(std::int64_t place) { return (static_cast<std::uint32_t>(uc_.reg_read(regs().ebp)) - static_cast<std::uint32_t>(place)) & 0xFFFF; }

    // What the `nth` call of `name` leaves at `place` in the stack, which its argument `k` names (Setup::outputs).
    void hand_out(const std::string& name, std::uint32_t nth, std::size_t k, std::uint16_t place, bool a_byte) {
        if (!hands_out_) return;
        using Output = Setup::Output;
        using Kind = Setup::OutputKind;
        const auto local = setup_.outputs.find(below_bp(place));
        const std::size_t known = local == setup_.outputs.end() ? 0 : local->second.size();
        constexpr std::size_t kMostWords = 64;
        for (std::size_t w = 0; w < kMostWords && place + 2 * w + 2 <= 0xFFF0; ++w) {
            std::string which = std::format("{}#{}>{}+{}", name, nth, k, w);
            const Output as = w < known ? local->second[w] : Output::Number;
            const bool one = (a_byte && w == 0) || as == Output::Byte || (known == 0 && setup_.answers.contains(which + "b"));   // (a byte is told by its name)
            if (one) which += 'b';
            const auto told = setup_.answers.find(which);
            if (told == setup_.answers.end() && w >= known) break;
            const std::uint32_t made = hash32(which);
            std::uint32_t value = 0;
            if (told != setup_.answers.end()) value = told->second & 0xFFFF;
            else if (as == Output::Selector || (setup_.output_kind == Kind::Pointers && as == Output::Number && w % 2 == 1)) value = kSafeSelector;
            else if (as == Output::Offset || (setup_.output_kind == Kind::Pointers && as == Output::Number)) value = 0x1000 + made % 0x3000 * 2;
            else if (setup_.output_kind != Kind::Zeros) value = as == Output::Letters ? (w == 0 ? 0x6161 + made % 26 + (made >> 8) % 26 * 0x100 : 0) : 1 + made % 0x7FFF;
            const std::size_t size = one ? 1 : 2;
            const std::array<std::uint8_t, 2> bytes{static_cast<std::uint8_t>(value), static_cast<std::uint8_t>(value >> 8)};
            uc_.mem_write(kStackBase + place + 2 * w, ByteView(bytes.data(), size));
            if (setup_.shadow) setup_.shadow->written(kStackBase + place + 2 * w, size);
            rec_.answered.emplace_back(std::move(which), size == 1 ? value & 0xFF : value);
            if (size == 1) break;
        }
    }

    // An import sentinel landing: a far call or jump reached the sentinel segment; the call is named, answered, and returned from.
    void sentinel(std::int64_t address, std::int64_t n) {
        const RegIds& r = regs();
        const std::uint32_t slot = static_cast<std::uint32_t>(address - kSentinelBase);
        const std::uint32_t spn = static_cast<std::uint32_t>(uc_.reg_read(r.esp) & 0xFFFF);
        const std::uint16_t ip = word_at(uc_, kStackBase + spn);
        const std::uint16_t cs = word_at(uc_, kStackBase + spn + 2);
        // The Pascal arguments pushed above the far-return address (for caller reconstruction).
        std::vector<std::int64_t> args_stack;
        for (std::uint32_t k = 0; k < 12; ++k) args_stack.push_back(word_at(uc_, kStackBase + ((spn + 4 + 2 * k) & 0xFFFF)));
        ImportHit hit;
        if (const auto it = mod_->imports.find(slot); it != mod_->imports.end()) hit = it->second;
        else hit.slot = slot;
        if (hit.api.empty() && slot == kProcSlot) hit.api = "GetProcAddress()";   // (the function a GetProcAddress of ours answered with)
        if (hit.api.empty() && slot == kServiceSlot) {
            // (the driver reads the service's number in AX and the arguments from its caller's frame)
            hit.api = (uc_.reg_read(r.ebp) & 0xFFFF) == ((entry_sp_ - 2) & 0xFFFF) ? "DRIVER.SERVICE" : "DRIVER.SERVICE away from its caller's frame";
            interrupt_registers(hit);
            hit.registers_set = 1;
        }
        if (never_returns(hit.api) || (hit.api == "KERNEL.@102" && ((uc_.reg_read(r.eax) >> 8) & 0xFF) == 0x4C)) {   // (the program ends in it: what came after is no behaviour, and its arguments are no stack to unwind)
            hit.args_stack = std::vector<std::int64_t>();
            for (std::uint32_t k = 0; k < 12; ++k) hit.args_stack.push_back(word_at(uc_, kStackBase + ((spn + 4 + 2 * k) & 0xFFFF)));
            hit.n = n;
            hit.ret_ip = ip;
            hit.ret_cs = cs;
            rec_.imports_hit.push_back(std::move(hit));
            exited_ = true;
            uc_.emu_stop();
            return;
        }
        if (setup_.interrupts && hit.api == "KERNEL.@102") {   // (told by its registers, as its `int 21h` is: a rebuild's C may take either)
            hit.interrupt = 0x21;
            interrupt_registers(hit);
        }
        hit.args_stack = args_stack;
        hit.own_arguments = own_arguments(spn + 4, args_stack.size());
        hit.n = n;
        hit.ret_ip = ip;
        hit.ret_cs = cs;   // the caller's own code segment
        if (const auto code = code_at_.find(static_cast<std::uint16_t>(cs & ~3)); code != code_at_.end()) {
            try {
                const Bytes next = uc_.mem_read(static_cast<std::uint64_t>(code->second) + ip, 4);
                if (next[0] == 0x83 && next[1] == 0xC4 && next[2] < 0x80) hit.cleaned = next[2];
                else if (next[0] == 0x81 && next[1] == 0xC4) hit.cleaned = static_cast<std::uint32_t>(next[2] | next[3] << 8);
            } catch (const UcFault&) {   // the segment ends there
            }
        }
        // And what a far pointer into one of the module's code segments points at: up to 32 bytes, to the first zero -- a string kept in
        // the code, at its own offset in each build.
        for (std::size_t k = 0; k + 1 < args_stack.size(); ++k) {
            const auto base = code_at_.find(static_cast<std::uint16_t>(args_stack[k + 1] & ~std::int64_t{3}));
            if (base == code_at_.end()) continue;
            try {
                Bytes s = uc_.mem_read(static_cast<std::uint64_t>(base->second) + static_cast<std::uint64_t>(args_stack[k]), 32);
                if (const auto zero = std::find(s.begin(), s.end(), std::uint8_t{0}); zero != s.end()) s.erase(zero, s.end());
                hit.pointed.emplace_back(k, std::move(s));
            } catch (const UcFault&) {   // the pointer is not into mapped code
            }
        }
        std::uint32_t called = static_cast<std::uint32_t>(uc_.reg_read(r.cs));
        std::size_t index = 0;
        StubResult res;
        if (setup_.context && called != selector(kStackSlot + 1)) {
            called |= 3;   // loaded as conforming code: RPL 0
            // A far call into the recorded system's code: named by where it went, the same in any build, and its arguments removed as that
            // code's own `retf n` removes them -- left on the stack, the frame below them came apart (sub_22_33B8 "lost" DI).
            const auto code = code_bases_.find(static_cast<std::uint16_t>(called));
            const std::uint32_t size = code == code_bases_.end() ? 0 : runner_.retf_bytes(*setup_.context, code->second, slot);
            ImportHit foreign;
            foreign.api = std::format("far {:04x}:{:04x}", called, slot);
            foreign.slot = slot;
            foreign.foreign = true;
            foreign.args_stack = args_stack;
            foreign.n = n;
            foreign.ret_ip = ip;
            foreign.arg_bytes = size;
            rec_.imports_hit.push_back(std::move(foreign));
            index = rec_.imports_hit.size() - 1;
            const std::uint32_t h = hash32(rec_.imports_hit[index].api);
            res = StubResult{h & 0xFFFF, (h >> 16) & 0xFFFF, size};
        } else {
            rec_.imports_hit.push_back(std::move(hit));
            index = rec_.imports_hit.size() - 1;
            std::vector<std::pair<std::size_t, Bytes>> places;   // (the argument that is one, and what is there)
            std::vector<std::pair<std::size_t, Bytes>> handed;   // (the same, a word of each, where calls hand something back)
            if (hands_out_) {
                const std::uint16_t ss_now = static_cast<std::uint16_t>(uc_.reg_read(r.ss));
                for (std::size_t k = 0; k + 1 < args_stack.size(); ++k)
                    if (args_stack[k + 1] == ss_now && args_stack[k] + 2 <= 0xFFF0) handed.emplace_back(k, uc_.mem_read(kStackBase + static_cast<std::uint64_t>(args_stack[k]), 2));
            }
            if (setup_.fill_locals != 0) {
                const std::uint16_t ss_now = static_cast<std::uint16_t>(uc_.reg_read(r.ss));
                for (std::size_t k = 0; k + 1 < args_stack.size(); ++k)
                    if (args_stack[k + 1] == ss_now && args_stack[k] + 2 * setup_.fill_locals <= 0xFFF0)
                        places.emplace_back(k, uc_.mem_read(kStackBase + static_cast<std::uint64_t>(args_stack[k]), 2 * setup_.fill_locals));
            }
            if (stub_) {
                // (the stand-in may annotate the hit it is given: it stays in the record)
                if (const std::optional<StubResult> answered = stub_(rec_.imports_hit[index], uc_)) res = *answered;
            }
            const std::uint32_t taken = res.pop.value_or(0) != 0 ? *res.pop : rec_.imports_hit[index].cleaned;
            if (hands_out_) {
                const std::string api = rec_.imports_hit[index].api;
                const std::uint32_t nth = handed_[api]++;
                for (const auto& [k, before] : handed)   // (within its arguments, and not where the stand-in wrote)
                    if (2 * k + 4 <= taken && uc_.mem_read(kStackBase + static_cast<std::uint64_t>(args_stack[k]), 2) == before)
                        hand_out(api, nth, k, static_cast<std::uint16_t>(args_stack[k]), false);
            }
            for (const auto& [k, before] : places) {
                const std::uint64_t at = kStackBase + static_cast<std::uint64_t>(args_stack[k]);
                if (2 * k + 4 > taken || uc_.mem_read(at, before.size()) != before) continue;   // (past its arguments; or the stand-in wrote it)
                for (std::uint32_t w = 0; w < setup_.fill_locals; ++w) {
                    std::uint32_t made = (hash32(rec_.imports_hit[index].api) >> 7 ^ 0x9E37u * static_cast<std::uint32_t>(k + 1 + 16 * w) ^ 0x5A3Bu * setup_.fill_salt) & 0xFFFF;
                    if (setup_.fill_with == Setup::Fill::FarPointer) made = w == 0 ? made & 0x3FFE : w == 1 ? kSafeSelector : made;
                    else if (setup_.fill_with == Setup::Fill::Text) made = w == 0 ? (0x6161 + made % 26 + (made >> 8) % 26 * 0x100) : 0;
                    put_word(uc_, static_cast<std::uint32_t>(at) + 2 * w, made);
                }
            }
        }
        const std::uint32_t ax = res.ax.value_or(0) & 0xFFFF;
        const std::uint32_t dx = res.dx.value_or(0) & 0xFFFF;
        // (DOS3Call says in the carry how it went: clear, as its `int 21h` is answered. Left alone, code that reads it after the call -- `sbb dx, dx` in VER's
        // 4:0FCE, whether a file is there -- took what the arithmetic before the call had left, another thing in each build)
        if (rec_.imports_hit[index].api == "KERNEL.@102") flags(false, false);
        // (a function GetProcAddress gave takes off what was pushed for it, unless its caller does: the words above the stack as GetProcAddress's own
        // return left it. Left there, the code after it read them for its saved registers -- SUWIN's 6:03BA faulted at its `pop ds`)
        if (ImportHit& made = rec_.imports_hit[index]; made.api == "GetProcAddress()" && !res.pop && !made.cleaned && proc_sp_) {
            const std::uint32_t pushed = (*proc_sp_ - (spn + 4)) & 0xFFFF;
            if (pushed <= 48 && pushed % 2 == 0) {
                res.pop = pushed;
                made.arg_bytes = pushed;
            }
        }
        const std::uint32_t pop = res.pop.value_or(0);
        if (rec_.imports_hit[index].api == "KERNEL.@50") proc_sp_ = (spn + 4 + pop) & 0xFFFF;
        uc_.reg_write(r.esp, (spn + 4 + pop) & 0xFFFF);   // the far-return address and the callee's Pascal arguments
        uc_.reg_write(r.eax, (dx << 16) | ax);
        uc_.reg_write(r.edx, dx);
        uc_.reg_write(r.cs, cs);
        uc_.reg_write(r.eip, ip);
        if (setup_.shadow) {
            // An unmodelled call's result is an input, `ret`; a modelled one's is made from its arguments, which the shadow does not
            // follow into the model.
            const ImportHit& made = rec_.imports_hit[index];
            native_shadow::CallResult shadow_call;
            shadow_call.symbolic = made.unmodelled;
            shadow_call.value = (dx << 16) | ax;
            shadow_call.args_at = kStackBase + ((spn + 4) & 0xFFFF);
            shadow_call.args = pop / 2;
            if (!made.unmodelled) shadow_call.why = "call:" + made.api;
            setup_.shadow->after_call(uc_, shadow_call);
        }
    }

    // Is what stopped the processor an `int n` it ran (it stands after one), not an exception?
    bool taken(std::int64_t number) {
        const RegIds& r = regs();
        const std::uint32_t eip = static_cast<std::uint32_t>(uc_.reg_read(r.eip) & 0xFFFF);
        const std::uint32_t cs = static_cast<std::uint32_t>(uc_.reg_read(r.cs));
        for (std::uint32_t i = 1; i <= mod_->bases.size(); ++i) {
            if (mod_->selector_of(i) != cs || eip < 2) continue;
            const Bytes before = uc_.mem_read(static_cast<std::uint64_t>(mod_->bases[i - 1]) + eip - 2, 2);
            return before[0] == 0xCD && before[1] == number;
        }
        return false;
    }

    // The registers a rebuild's own routine takes the interrupt in that its C did not set hold what the function was entered with, as they do in an original
    // that leaves them alone: what the build's code before the call had in them is nothing the C says. (PIFMGR's 2:0724 asks INT 2Fh for Windows' version and
    // hands on BX, which nothing set: the C was right with a compiler that did not use BX before it)
    void leave_unset_registers() {
        const RegIds& r = regs();
        const std::optional<std::uint16_t> set = routine_sets();
        if (!set) return;
        const EntryRegisters& e = rec_.entry_regs;
        const std::array<std::pair<int, std::uint16_t>, 5> held{{{r.ebx, e.bx}, {r.ecx, e.cx}, {r.edx, e.dx}, {r.esi, e.si}, {r.edi, e.di}}};
        for (std::size_t k = 0; k < held.size(); ++k)   // (the mask's bits: AX BX CX DX SI DI)
            if (!(*set >> (k + 1) & 1)) uc_.reg_write(held[k].first, held[k].second);
    }

    // Which registers the C set for the interrupt that is taken now, where one of the rebuild's own routines takes it (Setup::interrupt_routines).
    std::optional<std::uint16_t> routine_sets() {
        const RegIds& r = regs();
        constexpr std::uint32_t kIntAt = 0x60;   // (the routine's INT comes before this many of its bytes: decompile/c_text interrupt_routines)
        const std::uint32_t eip = static_cast<std::uint32_t>(uc_.reg_read(r.eip) & 0xFFFF), cs = static_cast<std::uint32_t>(uc_.reg_read(r.cs));
        for (const auto& [segment, offset] : setup_.interrupt_routines) {
            if (segment == 0 || segment > mod_->bases.size() || mod_->selector_of(segment) != cs || eip < offset || eip - offset > kIntAt) continue;
            return static_cast<std::uint16_t>(word_at(uc_, kStackBase + ((uc_.reg_read(r.ebp) + 18) & 0xFFFF)));
        }
        return std::nullopt;
    }

    void interrupt_registers(ImportHit& hit) {
        const RegIds& r = regs();
        for (const int id : {r.eax, r.ebx, r.ecx, r.edx, r.esi, r.edi, r.ds, r.es}) hit.registers.push_back(static_cast<std::uint16_t>(uc_.reg_read(id)));
        hit.registers_set = routine_sets().value_or(0xFF);
    }

    void flags(bool carry, bool zero) {
        const std::uint64_t was = uc_.reg_read(regs().eflags);
        uc_.reg_write(regs().eflags, (was & ~std::uint64_t{0x41}) | (carry ? 1u : 0u) | (zero ? 0x40u : 0u));
    }

    // What an interrupt other than DOS's returns (Setup::interrupts). The registers INT 31h's functions return in are the DPMI specification's; any
    // other is taken to return in AX and DX.
    void answer_interrupt(std::int64_t number, std::int64_t n) {
        const RegIds& r = regs();
        ImportHit hit;
        hit.api = std::format("INT {:02X}h", number);
        hit.n = n;
        hit.interrupt = number;
        interrupt_registers(hit);
        const std::string name = hit.api;
        const std::uint16_t function = hit.registers[0];
        rec_.imports_hit.push_back(std::move(hit));
        std::vector<int> out{r.eax, r.edx};
        if (number == 0x31) {
            switch (function) {
            case 0x0000: case 0x0002: case 0x0003: case 0x000A: case 0x0900: case 0x0901: case 0x0902: out = {r.eax}; break;
            case 0x0006: case 0x0200: case 0x0204: case 0x0303: out = {r.edx, r.ecx}; break;
            case 0x0100: out = {r.eax, r.edx, r.ebx}; break;
            case 0x0202: case 0x0305: case 0x0306: case 0x0400: out = {r.eax, r.ebx, r.ecx, r.edx, r.esi, r.edi}; break;
            case 0x0501: case 0x0503: out = {r.ebx, r.ecx, r.esi, r.edi}; break;
            case 0x0604: case 0x0800: out = {r.ebx, r.ecx}; break;
            default: out.clear(); break;   // (they set or free something, or fill a buffer they are given: the carry says how it went)
            }
        }
        const std::uint32_t nth = asked_[name]++;
        std::uint32_t first = 0;
        for (std::size_t k = 0; k < out.size(); ++k) {
            const std::uint32_t whole = setup_.vary != 0 ? varied_answer(std::format("{}.{}", name, k / 2), nth, setup_.vary) : told_answer(setup_.answers, "*").value_or(0);
            const std::uint32_t word = (k & 1 ? whole >> 16 : whole) & 0xFFFF;
            if (k < 2) first |= word << (16 * k);
            uc_.reg_write(out[k], word);
        }
        const std::uint32_t h = setup_.vary != 0 ? hash32(std::format("{}#{}#{} flags", name, nth, setup_.vary)) : 0;
        flags(h & 1, h & 2);
        if (setup_.shadow) {
            native_shadow::CallResult shadow_call;
            shadow_call.value = first;
            shadow_call.why = "interrupt:" + name;
            setup_.shadow->after_call(uc_, shadow_call);
        }
    }

    // `int 21h` in a Windows module is DOS3Call by another door -- the same service, which Windows documents as the faster way in; a
    // module's own code picks one by a flag its start-up sets (LZEXPAND's sub_11_0042 tests CS:[71h]), and a rebuild in C calls DOS3Call.
    // So it is answered as that import is, recorded as that call. Any other interrupt, or a processor exception, ends the run.
    void interrupt(std::int64_t number, std::int64_t n) {
        const RegIds& r = regs();
        if (number == 0x21 && ((uc_.reg_read(r.eax) >> 8) & 0xFF) == 0x4C) {   // DOS's terminate: the program ends here
            ImportHit hit;
            hit.api = "KERNEL.@102";
            hit.n = n;
            hit.interrupt = 0x21;
            rec_.imports_hit.push_back(std::move(hit));
            exited_ = true;
            uc_.emu_stop();
            return;
        }
        if (setup_.interrupts && taken(number)) leave_unset_registers();
        if (setup_.interrupts && number != 0x21 && taken(number)) {
            answer_interrupt(number, n);
            return;
        }
        if (number == 0x21 && stub_) {
            ImportHit hit;
            hit.api = "KERNEL.@102";
            hit.n = n;
            hit.interrupt = 0x21;
            if (setup_.interrupts) {
                interrupt_registers(hit);
                flags(false, false);
            }
            rec_.imports_hit.push_back(std::move(hit));
            const std::size_t index = rec_.imports_hit.size() - 1;
            const StubResult res = stub_(rec_.imports_hit[index], uc_).value_or(StubResult{});
            const std::uint32_t ax = res.ax.value_or(0) & 0xFFFF, dx = res.dx.value_or(0) & 0xFFFF;
            uc_.reg_write(r.eax, (dx << 16) | ax);
            uc_.reg_write(r.edx, dx);
            if (setup_.shadow) {
                const ImportHit& made = rec_.imports_hit[index];
                native_shadow::CallResult shadow_call;
                shadow_call.symbolic = made.unmodelled;
                shadow_call.value = (dx << 16) | ax;
                if (!made.unmodelled) shadow_call.why = "call:KERNEL.@102";
                setup_.shadow->after_call(uc_, shadow_call);
            }
            return;
        }
        rec_.interrupt = static_cast<std::uint8_t>(number);
        uc_.emu_stop();
    }

    // The module's own code reached through a recorded far pointer (a context's run): that function of this side's build, by name.
    // True when redirected.
    bool own(std::int64_t address, std::int64_t n) {
        const RegIds& r = regs();
        const std::uint64_t at = static_cast<std::uint64_t>(address);
        const auto it = setup_.context->redirect.find({static_cast<std::uint32_t>((at - kOwnBase) >> 16), static_cast<std::uint32_t>(at & 0xFFFF)});
        if (it == setup_.context->redirect.end()) return false;
        ImportHit hit;
        hit.api = "callback " + it->second.name;
        hit.n = n;
        rec_.imports_hit.push_back(std::move(hit));
        mod_->base_of_segment(it->second.segment);
        uc_.reg_write(r.cs, mod_->selector_of(it->second.segment));
        uc_.reg_write(r.eip, it->second.offset);
        return true;
    }

    // The instruction at the faulting CS:EIP (helps triage which 16-bit construct the segmented emulator still cannot handle).
    void describe_fault() {
        const RegIds& r = regs();
        try {
            const std::uint32_t eip = static_cast<std::uint32_t>(uc_.reg_read(r.eip) & 0xFFFF);
            const std::uint32_t cs = static_cast<std::uint32_t>(uc_.reg_read(r.cs));
            for (std::uint32_t i = 1; i <= mod_->bases.size(); ++i) {
                if (mod_->selector_of(i) != cs) continue;
                const Bytes fb = uc_.mem_read(static_cast<std::uint64_t>(mod_->bases[i - 1]) + eip, 16);
                thread_local platforms::DecoderSet decoders;
                const std::vector<platforms::Insn> insns = decoders.get(platforms::Arch::X86, 16, false).disasm(fb, eip, 1);
                Fault f;
                f.cs = cs;
                f.eip = eip;
                if (!insns.empty()) f.insn = std::string(text::trim(insns[0].mnemonic + " " + insns[0].op_str));
                f.bytes = crypto::to_hex(ByteView(fb.data(), 8));
                rec_.fault = std::move(f);
                break;
            }
        } catch (const Error&) {   // the instruction cannot be read: the fault has no detail
        }
    }

    Runner::Impl& runner_;
    std::shared_ptr<const Loaded> mod_;
    const Setup& setup_;
    const ImportStub& stub_;
    std::unique_ptr<KeptMachine> kept_;
    std::unique_ptr<Uc> machine_;   // where none is kept
    Uc& uc_;
    bool ended_ = false;   // the run came to its end: nothing of it is left on the machine but what put_back finds
    Trace16 rec_;
    std::uint32_t seg_ = 0, offset_ = 0, cs_base_ = 0;
    std::uint16_t ds_sel_ = 0;
    std::uint32_t entry_sp_ = 0;
    bool exited_ = false;   // a call that never returns ended the run
    std::vector<std::pair<std::uint32_t, std::uint16_t>> arg_places_;   // where each argument word is pushed, its value
    std::set<std::uint16_t> known_;                                     // the recorded selectors that name something here
    std::map<std::uint16_t, std::uint64_t> code_bases_;                 // the recorded system's code: selector -> linear base
    std::map<std::uint16_t, std::uint32_t> code_at_;                    // the module's code segments: selector (no RPL) -> base
    std::map<core16::SegOff, std::string> places_;                      // callee place -> name
    std::map<std::uint64_t, const Callee*> intercept_;                  // callee linear address -> callee
    std::map<std::string, std::uint32_t> handed_;                       // how often each Windows function was called, where calls hand something back
    // (whether any does: a run of neither has nothing to look up)
    bool hands_out_ = !setup_.outputs.empty() || !setup_.byte_locals.empty() || std::any_of(setup_.answers.begin(), setup_.answers.end(), [](const auto& a) { return a.first.find('>') != std::string::npos; });
    std::map<std::string, std::uint32_t> asked_;                        // how often each was called (Setup::vary)
    std::map<std::string, std::vector<std::uint16_t>, std::less<>> last_words_;   // the arguments of the last call of each callee
    std::optional<std::uint32_t> proc_sp_;                              // the stack as the last GetProcAddress left it
};

}  // namespace

// ---- the runner -------------------------------------------------------------------------------------------------------------------------

Runner::Runner(Environment environment) : impl_(std::make_unique<Impl>()) {
    if (!environment.governor) throw UsageError("a 16-bit runner needs a governor");
    impl_->env = std::move(environment);
}
Runner::~Runner() = default;

Trace16 Runner::trace(const std::filesystem::path& path, const TraceOptions& options) {
    const std::shared_ptr<const Loaded> module = impl_->module(path, options.data_place);
    Execution run(*impl_, module, options, options.import_stub);
    std::optional<std::uint32_t> ordinal;
    if (const auto* o = std::get_if<Ordinal>(&options.function)) ordinal = o->number;
    const std::optional<CodePoint> where = run.locate(options.function);
    if (!where) {
        Trace16 bad;
        bad.module = module->name;
        bad.ordinal = ordinal;
        bad.ending = Ending::BadOrdinal;
        return bad;
    }
    return run.run(*where, ordinal);
}

std::uint32_t varied_answer(std::string_view name, std::uint32_t nth, std::uint32_t seed) {
    const std::uint32_t h = hash32(std::format("{}#{}#{}", name, nth, seed));
    switch (h & 7) {
    case 4: return 1;
    case 5: return 0xFFFFFFFF;
    case 6: return 2 + ((h >> 8) & 0x7F);
    case 7: return static_cast<std::uint32_t>(h >> 23 & 1 ? kOtherSelector : kSafeSelector) << 16 | ((h >> 8) & 0x3FFE);
    default: return 0;
    }
}

bool gives_length(std::string_view api) { return api == "KERNEL.@90" || api == "KERNEL.LSTRLEN"; }

// What lstrlen answers of the text its argument names, where `asked` is to be answered: that, if a text there can be so long, else how long the one there is.
// (SYSDETMG's 5:83FC has a path of 260 bytes in its frame measured, and writes four places before the end: with FFFFh for an answer it wrote into the registers
// it had saved, and what those were was each compiler's own.)
static std::uint32_t fitting_length(const ImportHit& hit, Uc& machine, std::uint32_t asked) {
    if (hit.args_stack.size() < 2) return 0;
    const std::uint32_t offset = static_cast<std::uint32_t>(hit.args_stack[0]) & 0xFFFF, selector_of = static_cast<std::uint32_t>(hit.args_stack[1]) & 0xFFFF;
    if ((selector_of & ~3u) == 0) return 0;   // (no text: 0, as Windows answers)
    const RegIds& r = regs();
    std::uint32_t end = 0x10000;
    if (selector_of == (machine.reg_read(r.ss) & 0xFFFF)) {   // (a local ends below the BP of its function, or below what the stack began with)
        const std::uint32_t bp = static_cast<std::uint32_t>(machine.reg_read(r.ebp) & 0xFFFF);
        end = offset < bp ? bp : 0xFFF0;
    }
    if (asked <= 0x7FFF && offset + asked < end) return asked;
    const std::uint64_t base = static_cast<std::uint64_t>(selector_base(machine, selector_of));
    std::uint32_t length = 0;
    try {
        while (offset + length + 1 < end && machine.mem_read(base + offset + length, 1)[0] != 0) ++length;
    } catch (const UcFault&) {   // (the text runs on to where nothing is mapped)
    }
    return length;
}

Trace16 Runner::probe(const std::filesystem::path& path, const ProbeOptions& options) {
    // The structures a Windows call fills through a far pointer (the model's `fill`), written the same way on every run: byte i is 0x40 + i * 5 mod 0x3B,
    // never zero, so a read of what was not filled shows. Only with CB_FILL=1 (under test).
    const auto fill_structures = [&](const ImportHit& hit, Uc& machine) {
        if (!impl_->env.models || !env::flag("CB_FILL")) return;
        const std::optional<StubModel> model = impl_->env.models(hit.api);
        if (!model) return;
        for (const FillArgument& f : model->fills) {
            if (f.seg_arg + 1 >= hit.args_stack.size()) continue;
            const std::uint32_t selector = static_cast<std::uint32_t>(hit.args_stack[f.seg_arg]), offset = static_cast<std::uint32_t>(hit.args_stack[f.seg_arg + 1]);
            if (selector == 0) continue;
            Bytes bytes(f.bytes);
            for (std::uint32_t i = 0; i < f.bytes; ++i) bytes[i] = static_cast<std::uint8_t>(0x40 + (i * 5) % 0x3B);
            machine.mem_write(static_cast<std::uint64_t>(selector_base(machine, selector)) + offset, bytes);
        }
    };

    Setup setup = options;
    if (options.cdecl_args) std::reverse(setup.args.begin(), setup.args.end());   // pushed in Pascal order: C's right to left needs them turned
    std::optional<Heaps> heaps;   // made with the machine, at the first call
    std::map<std::string, std::uint32_t> asked;   // how often each was called (Setup::vary)
    std::vector<std::pair<std::string, std::uint32_t>> answered;   // (what the stand-ins made up: Trace16::answered)
    auto wrapped = [&](ImportHit& hit, Uc& machine) -> std::optional<StubResult> {
        if (!heaps) heaps.emplace(machine);
        StubResult res = options.stub ? options.stub(hit, machine, *heaps) : default_stub(hit, *heaps);
        hit.unmodelled = !res.pop.has_value();   // its result: stub_ret, for the path explorer
        fill_structures(hit, machine);
        std::optional<std::uint32_t> result = options.stub_ret;
        const std::uint32_t nth = asked[hit.api]++;
        if (options.vary != 0) result = varied_answer(hit.api, nth, options.vary);
        if (!res.pop) {
            std::string which = std::format("{}#{}", hit.api, nth);
            if (const auto told = told_answer(options.answers, which)) result = told;
            if (options.lengths_fit && gives_length(hit.api)) {
                const auto settled = options.answers.find(which + "=");
                result = settled != options.answers.end() ? settled->second : fitting_length(hit, machine, result.value_or(0));
            }
            answered.emplace_back(std::move(which), result.value_or(0));
        }
        if (!res.pop && result) {      // not modelled: the result asked for
            res.ax = *result & 0xFFFF;
            res.dx = (*result >> 16) & 0xFFFF;
        }
        if (hit.api == "KERNEL.@50" && result.value_or(0) != 0) {
            // GetProcAddress: a function that can be called, not the number itself. Both sides went off into nothing through the number, on every
            // input that got that far, and SUWIN's 2:819E passed with a call of the wrong place in its C.
            res.ax = kProcSlot;
            res.dx = selector(kStackSlot + 1);
        }
        if (!res.pop) {   // remove the arguments, as the real function would
            std::optional<std::uint32_t> size;
            if (hit.api == "KERNEL.CALLPROC32W" || hit.api == "KERNEL.@517") {
                // CallProc32W removes what its last argument says: that many parameters of four bytes, and its own three. (Read as removing none, a
                // function of COMPOBJ that keeps no BP frame returned to one of them)
                constexpr std::int64_t kMostParameters = 32;
                if (!hit.args_stack.empty() && hit.args_stack[0] <= kMostParameters) size = static_cast<std::uint32_t>(4 * hit.args_stack[0] + 12);
            } else if (impl_->env.argument_bytes) {
                size = impl_->env.argument_bytes(hit.api);
            }
            if (!size && options.pushed)
                if (const auto known = options.pushed->find(hit.api); known != options.pushed->end()) size = known->second;
            if (!size && impl_->env.later_argument_bytes) size = impl_->env.later_argument_bytes(hit.api);
            if (size) hit.arg_bytes = *size;
            else hit.arg_bytes.reset();
            if (size && *size) res.pop = *size;
        } else {
            hit.arg_bytes = *res.pop;
        }
        return res;
    };
    const ImportStub stub = wrapped;
    const std::shared_ptr<const Loaded> module = impl_->module(path, options.data_place);
    Execution run(*impl_, module, setup, stub);
    std::optional<std::uint32_t> ordinal;
    if (const auto* o = std::get_if<Ordinal>(&setup.function)) ordinal = o->number;
    const std::optional<CodePoint> where = run.locate(setup.function);
    if (!where) {
        Trace16 bad;
        bad.module = module->name;
        bad.ordinal = ordinal;
        bad.ending = Ending::BadOrdinal;
        return bad;
    }
    Trace16 rec = run.run(*where, ordinal);
    rec.answered.insert(rec.answered.end(), std::make_move_iterator(answered.begin()), std::make_move_iterator(answered.end()));
    if (heaps) {
        for (const auto& [sel, block] : heaps->blocks()) rec.heap_sels[sel] = block.base;
    }
    return rec;
}

Run Runner::recorded(const std::filesystem::path& module, const ProbeOptions& options) {
    return record(std::make_shared<const Trace16>(probe(module, options)));
}

StubResult Runner::default_stub(const ImportHit& hit, HeapContext& heap) const {
    const std::optional<StubModel> model = impl_->env.models ? impl_->env.models(hit.api) : std::nullopt;
    if (!model || (!model->ax && !model->dx && !model->pop)) return StubResult{0, std::nullopt, std::nullopt};   // unknown (or only a fill): a benign 0 (the stack may drift)
    auto value = [&](const std::optional<ModelWord>& word) -> std::optional<std::uint32_t> {
        if (!word) return std::nullopt;
        if (const auto* number = std::get_if<std::int64_t>(&*word)) return static_cast<std::uint32_t>(*number);
        if (std::holds_alternative<FromHeap>(*word)) return heap.alloc_heap();   // a new selector of the stand-in heap
        const std::size_t n = std::get<FromArgument>(*word).index;               // the Nth word of the arguments, as pushed
        return n < hit.args_stack.size() ? static_cast<std::uint32_t>(hit.args_stack[n]) : 0u;
    };
    return StubResult{value(model->ax), value(model->dx), value(model->pop)};
}

std::map<core16::SegOff, std::uint32_t> Runner::cleaned_after(const std::filesystem::path& path) {
    const std::shared_ptr<const Loaded> module = impl_->module(path);
    std::map<std::uint16_t, std::uint32_t> segment_of;   // by selector, its privilege bits off
    for (std::uint32_t i = 1; i <= module->selectors.size(); ++i) segment_of[static_cast<std::uint16_t>(module->selectors[i - 1] & ~3)] = i;
    std::map<core16::SegOff, std::uint32_t> out;
    for (std::uint32_t i = 1; i <= module->images.size(); ++i) {
        if (module->segments[i - 1].is_data()) continue;
        const Bytes& code = module->images[i - 1];
        const auto word = [&code](std::size_t at) { return static_cast<std::uint32_t>(code[at] | code[at + 1] << 8); };
        // (every byte that reads as a call and is followed by a clean-up: bytes that only look like both seldom name a function's first byte)
        for (std::size_t at = 0; at + 6 <= code.size(); ++at) {
            std::size_t after = 0;
            core16::SegOff to;
            if (code[at] == 0xE8) {
                after = at + 3;
                to = {i, static_cast<std::uint32_t>((after + word(at + 1)) & 0xFFFF)};
            } else if (code[at] == 0x9A && at + 8 <= code.size()) {
                after = at + 5;
                const auto segment = segment_of.find(static_cast<std::uint16_t>(word(at + 3) & ~3u));
                if (segment == segment_of.end()) continue;
                to = {segment->second, word(at + 1)};
            } else {
                continue;
            }
            std::uint32_t bytes = 0;
            if (code[after] == 0x83 && code[after + 1] == 0xC4 && code[after + 2] < 0x80) bytes = code[after + 2];
            else if (after + 4 <= code.size() && code[after] == 0x81 && code[after + 1] == 0xC4) bytes = word(after + 2);
            if (bytes == 0 || bytes % 2 != 0 || bytes > 64) continue;
            const auto [known, made] = out.emplace(to, bytes);
            if (!made) known->second = std::min(known->second, bytes);
        }
    }
    return out;
}

std::map<core16::SegOff, Runner::FarCall> Runner::far_calls(const std::filesystem::path& path) {
    const std::shared_ptr<const Loaded> module = impl_->module(path);
    std::map<std::uint16_t, std::uint32_t> segment_of;   // by selector, its privilege bits off
    for (std::uint32_t i = 1; i <= module->selectors.size(); ++i) segment_of[static_cast<std::uint16_t>(module->selectors[i - 1] & ~3)] = i;
    std::map<core16::SegOff, FarCall> out;
    for (std::uint32_t i = 1; i <= module->images.size(); ++i) {
        if (module->segments[i - 1].is_data()) continue;
        const Bytes& code = module->images[i - 1];
        for (std::uint32_t at = 0; at + 5 <= code.size(); ++at) {
            if (code[at] != 0x9A) continue;
            const std::uint32_t offset = static_cast<std::uint32_t>(code[at + 1] | code[at + 2] << 8);
            const auto selector = static_cast<std::uint16_t>((code[at + 3] | code[at + 4] << 8) & ~3);
            if (selector == kImportSelector) {
                if (const auto import = module->imports.find(offset); import != module->imports.end() && !import->second.api.empty()) out[{i, at}] = {import->second.api, {}};
            } else if (const auto segment = segment_of.find(selector); segment != segment_of.end()) {
                out[{i, at}] = {{}, {segment->second, offset}};
            }
        }
    }
    return out;
}

std::map<core16::SegOff, std::vector<core16::SegOff>> Runner::code_places(const std::filesystem::path& path) { return impl_->module(path)->code_places; }

std::map<std::uint32_t, std::string> Runner::import_places(const std::filesystem::path& path) {
    const std::shared_ptr<const Loaded> module = impl_->module(path);
    std::map<std::uint32_t, std::string> out;
    for (const auto& [offset, hit] : module->imports)
        if (!hit.api.empty() && module->handed_out.contains(offset)) out.emplace(offset, hit.api);
    return out;
}

Bytes Runner::relocated_data(const std::filesystem::path& path) {
    const std::shared_ptr<const Loaded> module = impl_->module(path);   // (kept by the file's size and time: a replaced file is read again)
    Bytes out;
    if (module->autodata >= 1 && module->autodata <= module->segments.size() && module->segments[module->autodata - 1u].file_offset != 0) {
        const formats::ne::Segment& s = module->segments[module->autodata - 1u];
        out = module->images[module->autodata - 1u];
        out.resize(s.length, 0);   // the segment's length: what the loader keeps of its window
    }
    return out;
}

}  // namespace cb::emulate::windows16
