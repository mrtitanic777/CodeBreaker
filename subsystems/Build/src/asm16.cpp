#include "build/asm16.hpp"

#include "decompile/describe.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <format>

#include "toolchain/msc6.hpp"
#include "core/capstone_api.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"

namespace cb::build::asm16 {

namespace ne = cb::formats::ne;
namespace assembly = cb::build::assembly;

namespace {

// Source types of a relocation record.
constexpr unsigned kSourceByte = 0, kSourceSelector = 2, kSourceFar = 3, kSourceOffset = 5;
// What the loader allocates past the stored bytes is zeros it then fixes up: a far jump at the very end of a segment
// has its selector there (GDI's segment 15). Up to this many bytes are taken.
constexpr std::size_t kMaxLoaderPadding = 16;
constexpr std::size_t kLongestInsn = 16;
constexpr int kNear = 24;   // a far pointer's selector is within this many bytes of its offset

// ---- decoding -----------------------------------------------------------------------------------------------------

struct Operand {
    int type = 0;
    std::int64_t imm = 0;
    unsigned segment = 0, base = 0, index = 0;   // of a memory operand
    std::int64_t disp = 0;
};

// What this module reads of Capstone's record.
// `mov word [bx], n` and `mov word es:[bp+d16], n`: the shortest and the longest store of a number in 16-bit code.
constexpr std::uint32_t kShortestWordStore = 4, kLongestWordStore = 7;

struct Decoded {
    std::uint32_t size = 0;
    std::array<std::uint8_t, kLongestInsn> bytes{};
    std::string mnemonic, op_str;
    bool jump_or_call = false;
    std::vector<Operand> operands;
};

// An instruction as its two texts, kept to look back at.
struct Step {
    std::string mnemonic, op_str;
};

// How many places the table of a switch has, `jmp word ptr cs:[bx + table]` with the steps `before` it: what the unsigned compare that guards it
// lets through (`cmp ax, 5 / ja .. / add ax, ax / xchg bx, ax`: 6). Nullopt where no compare is seen, or the index is made in some other way.
std::optional<std::uint32_t> table_places(const std::vector<Step>& before, std::string_view jump) {
    const std::size_t open = jump.find("cs:[");
    if (open == std::string_view::npos || jump.size() < open + 6) return std::nullopt;
    std::string index(jump.substr(open + 4, 2)), copy;
    bool doubled = false;
    for (std::size_t k = before.size(); k-- > 0;) {
        const auto& [mn, ops] = before[k];
        const std::size_t comma = ops.find(", ");
        const std::string to = ops.substr(0, comma), from = comma == std::string::npos ? "" : ops.substr(comma + 2);
        if ((mn == "ja" || mn == "jae") && k > 0 && before[k - 1].mnemonic == "cmp") {
            const std::string& compared = before[k - 1].op_str;
            const std::size_t cut = compared.find(", ");
            if (cut == std::string::npos) return std::nullopt;
            const std::string what = compared.substr(0, cut);
            if (what != index && what != copy) return std::nullopt;
            const std::string number = compared.substr(cut + 2);
            char* stop = nullptr;
            const unsigned long bound = std::strtoul(number.c_str(), &stop, 0);
            if (number.empty() || *stop != 0 || bound > 0x400 || (mn == "jae" && bound == 0)) return std::nullopt;
            const std::uint32_t largest = static_cast<std::uint32_t>(bound) - (mn == "jae" ? 1 : 0);
            return doubled ? largest + 1 : largest / 2 + 1;
        }
        if (mn == "xchg" && (to == index || from == index)) {
            index = to == index ? from : to;
        } else if (to != index) {
            if (mn.starts_with('j') || mn == "call" || mn == "lcall") return std::nullopt;   // (another branch: not the guard's own way)
        } else if (((mn == "shl" || mn == "sal") && from == "1") || (mn == "add" && from == index)) {
            if (doubled) return std::nullopt;
            doubled = true;
        } else if (mn == "add" && from.size() == 2 && !doubled) {   // (a copy of itself added: `mov ax, cx / cmp ax, 5 / ja .. / add ax, cx`)
            copy = from;
            doubled = true;
        } else if (mn == "mov" && from.size() == 2) {
            index = from;
        } else {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// The instruction at the start of `window` (which is at address `at`), or nullopt where it does not decode.
std::optional<Decoded> decode_one(const platforms::Decoder& md, ByteView window, std::uint32_t at) {
    std::optional<Decoded> out;
    md.each(window, at, 1, [&](const cs_insn& c) {
        Decoded d;
        d.size = c.size;
        std::copy_n(c.bytes, std::min<std::size_t>(c.size, d.bytes.size()), d.bytes.begin());
        d.mnemonic = c.mnemonic;
        d.op_str = c.op_str;
        if (c.detail) {
            for (int g = 0; g < c.detail->groups_count; ++g) {
                if (c.detail->groups[g] == CS_GRP_JUMP || c.detail->groups[g] == CS_GRP_CALL) d.jump_or_call = true;
            }
            const cs_x86& x = c.detail->x86;
            for (int k = 0; k < x.op_count; ++k) {
                const cs_x86_op& o = x.operands[k];
                d.operands.push_back(Operand{.type = static_cast<int>(o.type),
                                             .imm = o.imm,
                                             .segment = static_cast<unsigned>(o.mem.segment),
                                             .base = static_cast<unsigned>(o.mem.base),
                                             .index = static_cast<unsigned>(o.mem.index),
                                             .disp = o.mem.disp});
            }
        }
        out = std::move(d);
        return false;
    });
    return out;
}

// ---- small text helpers ---------------------------------------------------------------------------------------------

using cb::text::is_word;

// Names are not empty when they are names (a symbol_for that says "" says none).
std::optional<std::string> named(std::optional<std::string> s) {
    if (s && s->empty()) return std::nullopt;
    return s;
}

// An instruction that gives a number of two bytes, as its last two: `push n`, `mov reg, n`, `mov word [m], n`, `cmp word [m], n`.
struct Gives {
    enum class Kind { Push, Load, Store, Compare } kind = Kind::Push;
    std::uint32_t number = 0;      // where the number is
    std::uint32_t what = 0;        // the register; the memory's registers and its segment prefix
    std::int32_t disp = 0;         // the memory's displacement
};

// The memory a form byte at `form` addresses: its registers (`[bp + n]` of either size is 6; `[n]` alone, which has the number of `[bp]`, 8), its displacement,
// and where the bytes of it end.
struct Addressed {
    std::uint32_t registers = 0;
    std::int32_t disp = 0;
    std::uint32_t end = 0;
};

Addressed addressed_at(ByteView b, std::uint32_t form) {
    const auto byte = [&](std::uint32_t k) { return k < b.size() ? b[k] : std::uint8_t{0}; };
    const unsigned mode = byte(form) >> 6, registers = byte(form) & 7;
    const std::uint32_t size = mode == 1 ? 1 : mode == 2 || (mode == 0 && registers == 6) ? 2 : 0;
    std::int32_t disp = 0;
    if (size == 1) disp = static_cast<std::int8_t>(byte(form + 1));
    else if (size == 2) disp = static_cast<std::int16_t>(byte(form + 1) | byte(form + 2) << 8);
    return {mode == 0 && registers == 6 ? 8U : registers, disp, form + 1 + size};
}

std::optional<Gives> gives_at(ByteView b, std::uint32_t at) {
    const auto byte = [&](std::uint32_t k) { return k < b.size() ? b[k] : std::uint8_t{0}; };
    const auto whole = [&](const Gives& g) -> std::optional<Gives> { return g.number + 2 <= b.size() ? std::optional(g) : std::nullopt; };
    std::uint32_t p = at, prefix = 0;
    if (byte(p) == 0x26 || byte(p) == 0x2E || byte(p) == 0x36 || byte(p) == 0x3E) prefix = byte(p++);
    const std::uint8_t op = byte(p), form = byte(p + 1);
    if (prefix == 0 && op == 0x68) return whole({Gives::Kind::Push, p + 1, 0, 0});
    if (prefix == 0 && op >= 0xB8 && op <= 0xBF) return whole({Gives::Kind::Load, p + 1, op & 7U, 0});
    const bool stores = op == 0xC7 && (form & 0x38) == 0, compares = op == 0x81 && (form & 0x38) == 0x38;
    if ((!stores && !compares) || form >= 0xC0) return std::nullopt;
    const Addressed m = addressed_at(b, p + 1);
    return whole({stores ? Gives::Kind::Store : Gives::Kind::Compare, m.end, prefix << 8 | m.registers, m.disp});
}

// `mov [m], reg` of two bytes, the register a segment's or not.
struct RegisterStore {
    bool segment = false;
    unsigned reg = 0;
    std::uint32_t what = 0;        // (as in Gives)
    std::int32_t disp = 0;
    std::uint32_t end = 0;
};

std::optional<RegisterStore> register_store_at(ByteView b, std::uint32_t at) {
    const auto byte = [&](std::uint32_t k) { return k < b.size() ? b[k] : std::uint8_t{0}; };
    std::uint32_t p = at, prefix = 0;
    if (byte(p) == 0x26 || byte(p) == 0x2E || byte(p) == 0x36 || byte(p) == 0x3E) prefix = byte(p++);
    const std::uint8_t op = byte(p), form = byte(p + 1);
    RegisterStore s;
    if (op == 0xA3) {   // (`mov [n], ax`)
        s = {false, 0, prefix << 8 | 8U, static_cast<std::int16_t>(byte(p + 1) | byte(p + 2) << 8), p + 3};
    } else if ((op == 0x89 || op == 0x8C) && form < 0xC0) {
        const Addressed m = addressed_at(b, p + 1);
        s = {op == 0x8C, form >> 3 & 7U, prefix << 8 | m.registers, m.disp, m.end};
    } else {
        return std::nullopt;
    }
    return s.end <= b.size() ? std::optional(s) : std::nullopt;
}

// Whether the number the instruction at `at` gives is put together with DS or SS into a far address: pushed right after it, or stored in the word below it, by
// itself (`mov [bp-8], n; mov [bp-6], ds`) or through its register. Then it is a place in the data, whatever function has the same number.
bool beside_the_data(ByteView b, const std::set<std::uint32_t>& begins, std::uint32_t at) {
    const auto here = begins.find(at);
    const std::optional<Gives> given = gives_at(b, at);
    if (here == begins.end() || !given) return false;
    if (given->kind == Gives::Kind::Push) {
        if (here == begins.begin()) return false;
        const std::uint32_t before = *std::prev(here);
        return before + 1 == at && (b[before] == 0x1E || b[before] == 0x16);
    }
    if (given->kind == Gives::Kind::Compare) return false;
    std::uint32_t next = given->number + 2, what = given->what;
    std::int32_t disp = given->disp;
    if (given->kind == Gives::Kind::Load) {
        const std::optional<RegisterStore> low = register_store_at(b, next);
        if (!low || low->segment || low->reg != given->what) return false;
        next = low->end;
        what = low->what;
        disp = low->disp;
    }
    const std::optional<RegisterStore> high = register_store_at(b, next);
    return high && high->segment && (high->reg == 2 || high->reg == 3) && high->what == what &&
           static_cast<std::uint16_t>(high->disp) == static_cast<std::uint16_t>(disp + 2);
}

std::string db_bytes(ByteView b) {
    std::string out;
    for (std::size_t i = 0; i < b.size(); ++i) {
        if (i) out += ", ";
        out += std::format("0{:02X}h", b[i]);
    }
    return out;
}

std::string_view linkage_text(Linkage k) {
    switch (k) {
        case Linkage::Near: return "near";
        case Linkage::Far: return "far";
        case Linkage::Byte: return "byte";
        case Linkage::Absolute: return "abs";
    }
    return "near";
}

std::string pad_right(std::string s, std::size_t width) {
    if (s.size() < width) s.append(width - s.size(), ' ');
    return s;
}

// "call near ptr X" / "jmp  near ptr X": the mnemonic padded to four.
std::string transfer_text(bool call, std::string_view symbol) {
    return std::format("{} near ptr {}", pad_right(call ? "call" : "jmp", 4), symbol);
}

// `ops` with every whole-word 0x<hex of disp> (as the decoder writes it, lower case) made the label.
std::string replace_hex_word(std::string_view ops, std::uint32_t disp, std::string_view label) {
    const std::string token = std::format("0x{:x}", disp);
    std::string out;
    std::size_t i = 0;
    while (i < ops.size()) {
        const bool here = ops.compare(i, token.size(), token) == 0 && (i == 0 || !is_word(ops[i - 1])) &&
                          (i + token.size() == ops.size() || !is_word(ops[i + token.size()]));
        if (here) {
            out += label;
            i += token.size();
        } else {
            out += ops[i++];
        }
    }
    return out;
}

// `[0x1234]` with no segment before it is `ds:[0x1234]`, and so is `[8]`, as the decoder writes the first ten places: to MASM both are numbers, not places.
std::string default_ds(std::string_view ops) {
    std::string out;
    std::size_t i = 0;
    while (i < ops.size()) {
        if (ops[i] == '[') {
            const bool segment_before = i >= 2 && ops[i - 1] == ':' && ops[i - 2] >= 'a' && ops[i - 2] <= 'z';
            const bool is_hexadecimal = ops.compare(i + 1, 2, "0x") == 0;
            const std::size_t digits = is_hexadecimal ? i + 3 : i + 1;
            std::size_t k = digits;
            if (!segment_before) {
                while (k < ops.size() && ((ops[k] >= '0' && ops[k] <= '9') || (is_hexadecimal && ops[k] >= 'a' && ops[k] <= 'f'))) ++k;
                if (k > digits && k < ops.size() && ops[k] == ']') {
                    out += "ds:";
                    out.append(ops.substr(i, k + 1 - i));
                    i = k + 1;
                    continue;
                }
            }
        }
        out += ops[i++];
    }
    return out;
}

// `text` ending in the immediate `value` written as 0...hhhh h (the assembler's hexadecimal): that immediate made `offset name`.
// nullopt when the text does not end that way.
std::optional<std::string> offset_in_place_of_immediate(std::string_view text, std::uint32_t value, std::string_view name) {
    if (text.empty()) return std::nullopt;
    std::size_t word = text.size();
    while (word > 0 && is_word(text[word - 1])) --word;   // the word that ends the text
    if (value < 10 && text.substr(word) == std::to_string(value)) return std::string(text.substr(0, word)) + "offset " + std::string(name);   // (`push   0`: no `h`)
    if (text.back() != 'h' && text.back() != 'H') return std::nullopt;
    std::string_view token = text.substr(word, text.size() - 1 - word);
    const std::string digits = std::format("{:X}", value);
    std::size_t zeros = 0;
    while (zeros < token.size() && token[zeros] == '0') ++zeros;
    token.remove_prefix(zeros);
    if (!text::iequals(token, digits)) return std::nullopt;
    return std::string(text.substr(0, word)) + "offset " + std::string(name);
}

// ---- relocations ---------------------------------------------------------------------------------------------------

struct Place {
    std::uint32_t offset = 0;
    unsigned source = 0;
    std::uint32_t addend = 0;
    const ne::Relocation* record = nullptr;
};

// Every relocated place of a segment, following the chains the file keeps (each place holds the offset of the next;
// 0xFFFF ends one). An additive record names one place and carries its addend in it.
std::vector<Place> relocated_places(const std::vector<ne::Relocation>& records, ByteView blob) {
    std::vector<Place> out;
    for (const ne::Relocation& r : records) {
        std::uint32_t off = r.offset;
        for (int hops = 0; off != 0xFFFF && off + 1 < blob.size() && hops < 0x10000; ++hops) {
            const std::uint16_t word = static_cast<std::uint16_t>(blob[off] | (blob[off + 1] << 8));
            out.push_back(Place{off, r.source, r.additive() ? word : 0u, &r});
            if (r.additive()) break;
            off = word;
        }
    }
    return out;
}

// Whether a segment's bytes are text and nothing else: nine in ten of them printable ASCII, white space or NUL, and enough of
// them (a few bytes of code can read as text by chance; a segment of strings cannot be anything else).
bool asm16_segment_is_text(ByteView bytes) {
    if (bytes.size() < 64) return false;
    std::size_t text = 0;
    for (const std::uint8_t b : bytes) {
        if (b == 0 || b == '\t' || b == '\n' || b == '\r' || (b >= 0x20 && b < 0x7F)) ++text;
    }
    return text * 10 >= bytes.size() * 9;
}

// KERNEL's huge-pointer constants, __AHSHIFT (113) and __AHINCR (114), taken as a byte or a word: the number the
// loader writes there in protected mode, 3 and 8. (`db low offset _KERNEL_113` does not assemble: SETUPX's segment 28,
// its decompressor, fell back to C over it -- and faulted 15% into copying files.)
std::optional<unsigned> huge_pointer_constant(const Which& what) {
    if (const auto* n = std::get_if<std::uint16_t>(&what)) {
        if (*n == 113) return 3;
        if (*n == 114) return 8;
        return std::nullopt;
    }
    const std::string& s = std::get<std::string>(what);
    if (s == "__AHSHIFT") return 3;
    if (s == "__AHINCR") return 8;
    return std::nullopt;
}

std::string which_text(const Which& w) {
    return std::holds_alternative<std::uint16_t>(w) ? std::to_string(std::get<std::uint16_t>(w)) : std::get<std::string>(w);
}

// The offset of an instruction is in a set of places?  (does [from, to) hold any member)
template <class Set>
bool any_in(const Set& set, std::uint32_t from, std::uint32_t to) {
    auto it = set.lower_bound(from);
    return it != set.end() && *it < to;
}

// `push -1` of a double word: our assembler reads any negative number as one of 32 bits, as Open Watcom's does, and Microsoft's reads a word.
bool pushes_a_negative_double_word(const Bytes& code) {
    return (code.size() == 3 && code[0] == 0x66 && code[1] == 0x6A && code[2] >= 0x80) || (code.size() == 6 && code[0] == 0x66 && code[1] == 0x68 && code[5] >= 0x80);
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------

Function::Function(const ne::Module& module, const Request& request, const SymbolFor& symbol_for, platforms::DecoderSet& decoders) {
    build(module, request, symbol_for, decoders);
}

void Function::build(const ne::Module& module, const Request& request, const SymbolFor& symbol_for, platforms::DecoderSet& decoders) {
    if (request.publics.empty()) throw UsageError("asm16::Function: a request needs at least one public symbol");
    const std::vector<ne::Segment> segs = decompile::describe::segments_read(module);
    if (request.seg == 0 || request.seg > segs.size()) {
        throw UsageError(std::format("asm16::Function: segment {} of {} segments", request.seg, segs.size()));
    }
    const std::uint32_t start = request.start;
    std::uint32_t end = request.end;
    const std::uint16_t seg = request.seg;

    // the holes do not overlap: the last one starting at or before x. An empty one has nothing to place.
    for (const Hole& h : request.holes) {
        if (h.start < h.end) holes_.push_back(h);
    }
    std::sort(holes_.begin(), holes_.end());
    const auto hole_at = [&](std::uint32_t x) -> const Hole* {
        auto it = std::upper_bound(holes_.begin(), holes_.end(), x, [](std::uint32_t v, const Hole& h) { return v < h.start; });
        if (it == holes_.begin()) return nullptr;
        --it;
        return x < it->end ? &*it : nullptr;
    };
    publics_ = request.publics;
    std::sort(publics_.begin(), publics_.end());
    const std::string public_symbol = publics_.front().symbol;

    const ne::Segment& s = segs[seg - 1];
    // a 32-bit code segment is read as 32-bit code -- read as 16-bit, `66 B8 iw` took the next two bytes for its
    // immediate and the `mov gs, ax` after it became a near call far past the segment's end. It is written into the
    // 16-bit code class all the same, each instruction as its bytes with its 32-bit spelling beside them: the linker
    // keeps a class's 16- and 32-bit segments apart, and a use32 segment went after all of the original's, renumbering
    // both (the 2000h flag is the segment's link option: docs/design/architecture.md, "Limits and open problems")
    bits_ = ne::is_32bit_code(module.header(), s) ? 32 : 16;
    if (s.file_offset != 0) {
        // (a file cut short gives a shorter segment: the range check below says so)
        const ByteView data = module.data();
        const std::uint64_t from = std::min<std::uint64_t>(s.file_offset, data.size());
        const std::uint64_t to = std::min<std::uint64_t>(s.file_offset + s.length, data.size());
        blob_.assign(data.begin() + static_cast<std::ptrdiff_t>(from), data.begin() + static_cast<std::ptrdiff_t>(to));
    }
    if (!blob_.empty() && s.min_alloc > blob_.size() && s.min_alloc - blob_.size() <= kMaxLoaderPadding) {
        if (end == blob_.size()) end = s.min_alloc;
        blob_.resize(s.min_alloc, 0);
    }
    if (!(start < end && end <= blob_.size())) {
        why_ = "its bytes are not in the file";
        return;
    }
    start_ = start;
    end_ = end;
    for (const ne::Segment& x : segs) {
        if (!x.is_data()) code_segments_[x.index] = x.length;
    }
    std::map<std::uint32_t, ne::Entry> entries;   // by ordinal
    for (const ne::Entry& e : module.entries()) {
        if (e.kind == ne::Entry::Kind::Fixed || e.kind == ne::Entry::Kind::Moveable) entries[e.ordinal] = e;
    }
    const std::vector<std::string> refs = module.module_refs();

    std::map<std::uint32_t, std::uint16_t> internal_selector;   // offset -> segment: a selector of the module's own
    struct Half {   // one word of a far address of the module's own code
        bool selector = false;
        std::uint16_t tseg = 0;
        std::string symbol;
    };
    std::map<std::uint32_t, Half> halves;
    const std::vector<ne::Relocation> records = module.relocations(s);
    for (const Place& place : relocated_places(records, blob_)) {
        const std::uint32_t off = place.offset;
        if (off < start || off >= end || hole_at(off)) continue;
        const unsigned src = place.source;
        std::uint32_t width = 0;
        switch (src) {
            case kSourceByte: width = 1; break;
            case kSourceSelector: width = 2; break;
            case kSourceFar: width = 4; break;
            case kSourceOffset: width = 2; break;
            default: break;
        }
        if (width == 0 || off + width > end) {
            why_ = std::format("a fix-up of kind {} at {:04x}", src, off);
            return;
        }
        const ne::Relocation& r = *place.record;
        const std::uint32_t add = place.addend;
        std::string sym;
        bool internal = false;
        std::uint16_t tseg = 0;
        if (const auto* ord = std::get_if<ne::ImportOrdinalRef>(&r.target); ord || std::holds_alternative<ne::ImportNameRef>(r.target)) {
            const std::uint16_t module_index = ord ? ord->module : std::get<ne::ImportNameRef>(r.target).module;
            std::optional<std::string> mod;
            if (module_index > 0 && module_index <= refs.size()) mod = refs[module_index - 1];
            const Which what = ord ? Which(ord->ordinal) : Which(module.imported_name(std::get<ne::ImportNameRef>(r.target).name_offset));
            if (mod && *mod == "KERNEL" && (src == kSourceByte || src == kSourceOffset)) {
                if (const auto konst = huge_pointer_constant(what)) {
                    const std::uint32_t value = (*konst + (r.additive() ? add : 0)) & (src == kSourceByte ? 0xFFu : 0xFFFFu);
                    sites_[off] = Directive{width, src == kSourceByte ? std::format("db   0{:02X}h", value) : std::format("dw   0{:04X}h", value)};
                    continue;
                }
            }
            std::optional<std::string> found;
            if (mod && !mod->empty()) found = named(symbol_for(ImportRef{*mod, what}));
            if (!found) {
                why_ = std::format("an import ({}.{}) with no symbol", mod.value_or("?"), which_text(what));
                return;
            }
            sym = *found;
            imports_[sym] = Import{*mod, what};
            externs_[sym] = Linkage::Far;
        } else if (const auto* in = std::get_if<ne::InternalRef>(&r.target)) {
            std::uint32_t toff = 0;
            if (in->segment == 0xFF) {
                const auto e = entries.find(in->entry);
                if (e == entries.end()) {
                    why_ = std::format("a fix-up to entry {}, which the module does not have", in->entry);
                    return;
                }
                tseg = e->second.segment;
                toff = e->second.offset;
            } else {
                tseg = in->segment;
                toff = in->entry;
            }
            toff = (toff + add) & 0xFFFF;
            const bool is_data = tseg > 0 && tseg <= segs.size() && segs[tseg - 1].is_data();
            std::optional<std::string> found;
            if (is_data) {   // a data segment: the auto one or one carried
                found = named(symbol_for(DataRef{tseg}));
                if (found) {
                    externs_[*found] = Linkage::Byte;
                    if (src != kSourceSelector && toff) *found += std::format(" + {}", toff);
                }
            } else if (src == kSourceSelector) {
                // a selector through an entry is the entry's function's (USER's 2:010C, `mov dx, seg` of a far pointer to
                // 2:01F5 through entry 352): by the segment's first symbol, the linker made another entry for that one
                if (in->segment == 0xFF) found = named(symbol_for(FunctionRef{tseg, toff}));
                if (!found) found = named(symbol_for(SegmentRef{tseg}));
                if (found) externs_[*found] = Linkage::Far;
            } else {
                found = named(symbol_for(FunctionRef{tseg, toff}));
                if (found) externs_[*found] = Linkage::Far;
            }
            if (!found) {
                if (why_.empty()) why_ = std::format("a fix-up to {}:{:04x}, where nothing has a symbol", tseg, toff);
                if (src == kSourceSelector || is_data) return;
                pointed_missing_.insert({tseg, toff});   // (every such place is told, for the build to give each a label)
                continue;
            }
            sym = *found;
            internal = true;
        } else {
            // a floating-point instruction the loader makes a call of the emulator where there is no coprocessor: its first two bytes (`fwait` and the
            // next) with the name of its kind added, which the linker makes the same fix-up of
            static constexpr std::array<const char*, 6> kEmulated = {"FIARQQ", "FISRQQ", "FICRQQ", "FIERQQ", "FIDRQQ", "FIWRQQ"};   // (types 1 to 6)
            const std::uint16_t type = std::get<ne::OsFixupRef>(r.target).fixup_type;
            if (src != kSourceOffset || type < 1 || type > kEmulated.size()) {
                why_ = std::format("an operating-system fix-up (floating point, type {}) at {:04x}", type, off);
                return;
            }
            const std::string name = kEmulated[type - 1];
            externs_[name] = Linkage::Absolute;
            sites_[off] = Directive{width, std::format("dw   {} + 0{:04X}h", name, blob_u16(off))};
            continue;
        }
        std::string text;
        switch (src) {
            case kSourceSelector: text = "dw   seg " + sym; break;
            case kSourceFar: text = "dd   " + sym; break;
            case kSourceOffset: text = "dw   offset " + sym; break;
            default: text = "db   low offset " + sym; break;
        }
        if (add && !internal && src != kSourceSelector) text += std::format(" + {}", add);
        sites_[off] = Directive{width, text};
        if (internal && src == kSourceSelector) internal_selector[off] = tseg;
        if (internal && (src == kSourceSelector || src == kSourceOffset) && !(tseg > 0 && tseg <= segs.size() && segs[tseg - 1].is_data()))
            halves[off] = Half{src == kSourceSelector, tseg, sym.substr(0, sym.find(' '))};
    }
    if (!pointed_missing_.empty()) return;
    // The two words of a far address, each with a fix-up of its own (`call far` to 3:8B64: the offset, then the segment; `push seg / push offset`): the
    // segment is the one the function is in. By the segment's first symbol it was where the function had been, and a function of more code than its
    // segment holds goes to another: SYSDETMG called 3:0000 for DMSQUERYIOMEM, placed at the start of a segment of its own.
    for (auto one = halves.begin(); one != halves.end();) {
        const auto two = std::next(one);
        if (two == halves.end()) break;
        if (one->second.selector == two->second.selector || one->second.tseg != two->second.tseg || two->first - one->first > 6) {
            one = two;
            continue;
        }
        const auto& [at, half] = one->second.selector ? *one : *two;
        const Half& place = one->second.selector ? two->second : one->second;
        if (half.symbol != place.symbol) {
            sites_[at] = Directive{2, "dw   seg " + place.symbol};
            externs_[place.symbol] = Linkage::Far;
        }
        one = std::next(two);
    }

    // the instructions: near calls and jumps leaving the function, and references to its own segment
    const platforms::Decoder& md = decoders.get(platforms::Arch::X86, bits_, true);
    std::map<std::uint32_t, std::string> sym_of;   // site offset -> the symbol text of its directive
    for (const auto& [off, d] : sites_) {
        const std::size_t cut = d.text.find(' ');
        if (cut == std::string::npos) {
            sym_of[off] = d.text;
        } else {
            sym_of[off] = std::string(text::ltrim(std::string_view(d.text).substr(cut)));
        }
    }
    // The instructions are found by following the code from its entry points (each function of the run, and any
    // other place called into from outside): what nothing reaches is data and stays bytes. A jump through a table in
    // the run is followed into the table.
    std::set<std::uint32_t> entry_points;
    for (const PublicSymbol& p : publics_) entry_points.insert(p.offset);
    for (const std::uint32_t e : request.extra_entries) entry_points.insert(e);
    for (const std::uint32_t p : request.data_places) entry_points.erase(p);
    std::vector<std::uint32_t> work(entry_points.begin(), entry_points.end());
    // A segment the file calls code that holds text and nothing else -- NETDI's segment 54 is 12554 bytes of strings ("NONET",
    // "NETDI: Nothing selected in CB.") that far pointers name -- has no code to follow: read as instructions the strings gave 666
    // "functions" that did not assemble back to their bytes (12766 for 12554) and fell to C and then to stand-ins. They stay bytes.
    if (!work.empty() && asm16_segment_is_text(blob_)) work.clear();
    std::set<std::uint32_t> seen;
    missing_.clear();
    tables_.clear();
    const ByteView blob(blob_);
    const auto site_in = [&](std::uint32_t from, std::uint32_t to) {
        const auto it = sites_.lower_bound(from);
        return it != sites_.end() && it->first < to;
    };
    const std::uint32_t mask_address = bits_ == 16 ? 0xFFFFu : 0xFFFFFFFFu;
    while (!work.empty()) {
        std::uint32_t at = work.back();
        work.pop_back();
        std::vector<Step> before;   // the instructions just before, in order
        while (start <= at && at < end && !seen.contains(at) && !hole_at(at)) {
            const std::size_t room = std::min<std::size_t>(end, at + kLongestInsn) - at;
            const std::optional<Decoded> decoded = decode_one(md, blob.subspan(at, room), at);
            if (!decoded || at + decoded->size > end || hole_at(at + decoded->size - 1)) break;   // (nothing runs on into a function rebuilt from C)
            const Decoded& ins = *decoded;
            seen.insert(at);
            const bool covered = site_in(at, at + ins.size);   // (its few bytes, looked up)
            const std::uint8_t b0 = ins.bytes[0];
            const std::string& mn = ins.mnemonic;
            if (b0 == 0x8C && ins.size >= 2 && ((ins.bytes[1] >> 3) & 7) == 1) cs_registers_ = true;   // mov rm, cs
            if (covered) {
                // the forms with a symbolic spelling: a far call or jump to a symbol, a symbol's selector or offset
                // loaded or pushed
                const std::uint32_t site = at + 1;
                const auto site_at = sites_.find(site);
                if ((b0 == 0x9A || b0 == 0xEA) && ins.size == 5 && site_at != sites_.end() && site_at->second.size == 4) {
                    symbolic_[at] = Directive{5, std::format("{} far ptr {}", b0 == 0x9A ? "call" : "jmp", sym_of[site])};
                } else if ((b0 == 0x9A || b0 == 0xEA) && ins.size == 5 && internal_selector.contains(at + 3) && site_at != sites_.end() &&
                           site_at->second.text.starts_with("dw   offset ")) {
                    // (its offset has a fix-up of its own too: what the file holds there is a chain's link, not a place)
                    symbolic_[at] = Directive{5, std::format("{} far ptr {}", b0 == 0x9A ? "call" : "jmp", site_at->second.text.substr(12))};
                    sites_.erase(at + 1);
                    sites_.erase(at + 3);
                } else if ((b0 == 0x9A || b0 == 0xEA) && ins.size == 5 && internal_selector.contains(at + 3)) {
                    // a far call into the module: the file relocates only its selector; its offset is plain bytes --
                    // the target's, which moves with it: the whole is the name
                    const std::uint16_t target_seg = internal_selector[at + 3];
                    const std::uint32_t target_off = blob_u16(at + 1);
                    const std::optional<std::string> name = named(symbol_for(FunctionRef{target_seg, target_off}));
                    if (!name) {
                        far_missing_.insert({target_seg, target_off});
                        why_ = std::format("a far {} to {}:{:04x}, where no function has a symbol", mn, target_seg, target_off);
                        if (target_seg == seg) missing_.insert(target_off);
                        return;
                    }
                    externs_[*name] = Linkage::Far;
                    symbolic_[at] = Directive{5, std::format("{} far ptr {}", b0 == 0x9A ? "call" : "jmp", *name)};
                    sites_.erase(at + 3);
                } else if (((b0 >= 0xB8 && b0 <= 0xBF) || b0 == 0x68) && ins.size == 3 && site_at != sites_.end() && site_at->second.size == 2) {
                    static constexpr std::string_view kRegisters[] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
                    const std::string& what = sym_of[site];   // `seg X` or `offset X`
                    symbolic_[at] = Directive{3, b0 != 0x68 ? std::format("mov  {}, {}", kRegisters[b0 - 0xB8], what) : "push " + what};
                }
            } else {
                for (const Operand& op : ins.operands) {
                    if (op.type != X86_OP_MEM || op.segment != X86_REG_CS) continue;
                    const std::uint32_t disp = static_cast<std::uint32_t>(op.disp) & 0xFFFF;
                    const bool plain = op.base == 0 && op.index == 0;
                    if (plain && disp < request.cs_ok) continue;   // the segment's lead-in: where it was
                    if (!plain && ins.size < 4 && !disp) cs_registers_ = true;
                    if (request.whole && plain && !hole_at(disp)) { // the whole segment is where it was, unless its pieces move up: see moves_whole
                        cs_numbers_[at] = disp;
                        continue;
                    }
                    if (hole_at(disp)) {
                        why_ = std::format("it reads a function rebuilt from C through CS ({} {} at {:04x})", mn, ins.op_str, at);
                        reaches_ = disp;   // (that one is the assembly's own: a table)
                        return;
                    }
                    if (start <= disp && disp < end && ins.size >= 3) {
                        cs_labels_[at] = disp;   // a table or a variable of the run: a label
                        if ((mn == "jmp" || mn == "call") && op.index == 0 && op.base != 0 && bits_ == 16) {
                            // a jump or call table: its words are places in the run to go on from (it ends, at the
                            // latest, where the first place it sends to after it begins: past that is the code it
                            // goes on to)
                            std::uint32_t t = disp, first = end;
                            if (const std::optional<std::uint32_t> places = mn == "jmp" ? table_places(before, ins.op_str) : std::nullopt) {
                                first = std::min(end, disp + 2 * *places);   // (as many as the compare before it lets through)
                            }
                            while (start <= t && t < std::min(end - 1, first) && !seen.contains(t)) {
                                const std::uint32_t target = blob_u16(t);
                                if (!(start <= target && target < end)) break;
                                if (target > disp) first = std::min(first, target);
                                tables_.insert(t);
                                work.push_back(target);
                                t += 2;
                            }
                        }
                        continue;
                    }
                    if (request.whole) continue;
                    why_ = std::format("it reads its own segment through CS ({} {} at {:04x})", mn, ins.op_str, at);
                    return;
                }
            }
            std::optional<std::uint32_t> target;
            if (!covered && ins.jump_or_call && !ins.operands.empty() && ins.operands[0].type == X86_OP_IMM && b0 != 0x9A && b0 != 0xEA) {
                const std::uint32_t t = static_cast<std::uint32_t>(ins.operands[0].imm) & mask_address;
                target = t;
                const Hole* h = hole_at(t);
                // (`push cs / ds: call`, five bytes: a far call wlink made near -- seen in our own builds of SETUPX, SYSDETMG and NETDI; the prefix kept, the call by its name.
                // Taken for a jump, it made every function it calls assembly, one a pass, and SYSDETMG's segment 5 never came to an end)
                const bool prefixed = b0 == 0x3E && ins.size == 4 && (ins.bytes[1] == 0xE8 || ins.bytes[1] == 0xE9);
                const int op = prefixed ? ins.bytes[1] : b0;
                const auto by_name = [&](const std::string& symbol) {
                    return Directive{ins.size, (prefixed ? "db   03Eh\n        " : "") + transfer_text(op == 0xE8, symbol)};
                };
                if (h && t == h->start && (op == 0xE8 || op == 0xE9)) {
                    externs_[h->symbol] = Linkage::Near;   // a function rebuilt from C: by its name
                    calls_[at] = by_name(h->symbol);
                } else if (h) {
                    why_ = std::format("a jump into the middle of {}, rebuilt from C ({} at {:04x})", h->symbol, mn, at);
                    reaches_ = t;
                    return;
                } else if (start <= t && t < end) {
                    ins_[at] = Insn{Bytes(ins.bytes.begin(), ins.bytes.begin() + ins.size), mn, ins.op_str, t};
                    work.push_back(t);
                } else if (t >= blob_.size()) {
                    // (past the end of the segment: no code jumps or calls there -- bytes read as code. NETDI's segment
                    // 54 ends in strings far pointers name ("NETDI: ", "netlog.txt"), described as functions: `ja
                    // 316C` in a segment 310A long refused all 666 of its functions. Followed no further: bytes. A
                    // near call there was taken for one to a function at that place: an entry no piece defines, a
                    // stand-in in another segment, and a link that failed -- "relocation not in the same segment")
                    break;
                } else if (op != 0xE8 && op != 0xE9) {
                    why_ = std::format("a short jump out of itself ({} at {:04x})", mn, at);
                    reaches_ = t;
                    return;
                } else {
                    const std::optional<std::string> sym = named(symbol_for(FunctionRef{seg, t}));
                    if (!sym) {
                        missing_.insert(t);
                    } else {
                        externs_[*sym] = Linkage::Near;
                        calls_[at] = by_name(*sym);
                    }
                }
            } else if (!covered) {
                if (const std::optional<std::string> name = near_entry_target(at, ByteView(ins.bytes.data(), ins.size), symbol_for, static_cast<std::uint16_t>(seg))) {
                    externs_.emplace(*name, Linkage::Far);
                    sites_[at] = Directive{4, std::format("db   08Dh, 0{:02X}h\n        dw   offset {}", ins.bytes[1], *name)};
                } else {
                    ins_[at] = Insn{Bytes(ins.bytes.begin(), ins.bytes.begin() + ins.size), mn, ins.op_str, std::nullopt};
                }
            }
            if (mn == "ret" || mn == "retf" || mn == "iret" || mn == "jmp" || mn == "ljmp" || mn == "hlt") break;   // the code does not go on past it
            before.push_back({mn, ins.op_str});
            if (before.size() > 8) before.erase(before.begin());
            at += ins.size;
        }
    }
    if (!missing_.empty()) {
        std::string list;
        for (const std::uint32_t t : missing_) list += (list.empty() ? "" : ", ") + std::format("{:04x}", t);
        why_ = "a near call or jump to " + list + ", where no function has a symbol";
        reaches_ = *missing_.begin();
        return;
    }
    if (!calls_.empty() && bits_ == 32) {
        // (a near call or jump out of the run, by its name, would be written as 16-bit code)
        why_ = std::format("a near call or jump out of a 32-bit segment's run ({:04x})", calls_.begin()->first);
        return;
    }
    begins_ = std::move(seen);
    if (bits_ == 16) far_pointer_offsets(md, symbol_for, internal_selector, seg);   // (its numbers are imm16s: see there)
    if (bits_ == 16) near_pointer_offsets(blob_, symbol_for, seg);
    raw_far_pointers(symbol_for, internal_selector);
    if (bits_ == 16) find_numbers_left(symbol_for, internal_selector);
    if (const auto jump = raw_jump_into_a_hole()) {
        why_ = std::format("a jump into the middle of a function rebuilt from C, at {:04x} ({:04x})", jump->second, jump->first);
        reaches_ = jump->second;
        return;
    }
    module_ = module.module_name();
    seg_ = seg;
    public_ = public_symbol;
    // a jump into the middle of an instruction: that instruction is not written as one (each instruction's own few
    // bytes looked up in the set: not every target for each)
    std::set<std::uint32_t> targets;
    for (const auto& [a, i] : ins_) {
        if (i.target) targets.insert(*i.target);
    }
    const auto erase_over = [&](const std::set<std::uint32_t>& places, std::uint32_t skip) {
        // an instruction a place falls inside is not written as one; `skip` is how far into it the check begins
        for (auto it = ins_.begin(); it != ins_.end();) {
            const std::uint32_t a = it->first;
            if (any_in(places, a + skip, a + static_cast<std::uint32_t>(it->second.bytes.size()))) {
                it = ins_.erase(it);
            } else {
                ++it;
            }
        }
    };
    erase_over(targets, 1);
    // a place read through CS is a label too: no instruction may run over it
    std::set<std::uint32_t> read;
    for (const auto& [a, d] : cs_labels_) read.insert(d);
    erase_over(read, 1);
    for (auto it = cs_labels_.begin(); it != cs_labels_.end();) it = ins_.contains(it->first) ? std::next(it) : cs_labels_.erase(it);
    for (const auto& [a, i] : ins_) {
        if (i.target && ins_.contains(*i.target)) labels_.insert(*i.target);
    }
    for (auto it = ins_.begin(); it != ins_.end();) {   // (its target is not an instruction start)
        it = it->second.target && !labels_.contains(*it->second.target) ? ins_.erase(it) : std::next(it);
    }
    for (const auto& [a, d] : cs_labels_) labels_.insert(d);
    std::set<std::uint32_t> held;
    for (const std::uint32_t t : tables_) {   // what a jump table holds: labels, as words
        labels_.insert(blob_u16(t));
        held.insert(t);
        held.insert(t + 1);
    }
    erase_over(held, 0);
    text_ = write(std::set<std::uint32_t>{});
}

std::uint16_t Function::blob_u16(std::uint32_t at) const {
    CB_ASSERT(at + 1 < blob_.size(), "asm16: a word read past the segment");
    return static_cast<std::uint16_t>(blob_[at] | (blob_[at + 1] << 8));
}

// A near entry to a far function of its own segment takes the function's address with `lea` and jumps to a helper that makes the near
// return address far (Windows 1.01 USER's 1:87A1: `lea bx, [3B69h] / jmp 87E7`, and at 87E7 `pop ax / push cs / push ax / jmp bx`). The
// address is the function's, by its name: rebuilt from C and placed elsewhere, the number would run the filler where it was.
std::optional<std::string> Function::near_entry_target(std::uint32_t at, ByteView bytes, const SymbolFor& symbol_for, std::uint16_t seg) const {
    if (bits_ != 16 || bytes.size() != 4 || bytes[0] != 0x8D || (bytes[1] & 0xC7) != 0x06) return std::nullopt;   // lea r16, [disp16]
    const std::uint32_t next = at + 4;
    std::uint32_t helper;
    if (next + 2 <= blob_.size() && blob_[next] == 0xEB) {
        helper = (next + 2 + static_cast<std::int8_t>(blob_[next + 1])) & 0xFFFF;
    } else if (next + 3 <= blob_.size() && blob_[next] == 0xE9) {
        helper = (next + 3 + static_cast<std::int16_t>(blob_u16(next + 1))) & 0xFFFF;
    } else {
        return std::nullopt;
    }
    if (helper + 3 > blob_.size()) return std::nullopt;
    const std::uint8_t pop = blob_[helper];
    if (pop < 0x58 || pop > 0x5F || blob_[helper + 1] != 0x0E || blob_[helper + 2] != pop - 8) return std::nullopt;   // pop r / push cs / push r
    const std::uint32_t target = blob_u16(at + 2);
    for (const Hole& h : holes_) {
        if (h.start == target) return h.symbol;
    }
    return named(symbol_for(FunctionRef{seg, target}));
}

// The same far pointers where the frame is written as bytes (code not followed, a table): a selector fix-up to one of
// the module's code segments, and in the two bytes before it the offset -- of `call far` (9A) or of a pointer stored --
// is a number. If it is where a function begins, it is that function's offset, by its name (USER's 25:23DF `call far
// 12:085E`, LoadIcon's, in code reached only through a table: with 085E rebuilt from C and placed after its frame, the
// call ran its filler into the next function).
void Function::raw_far_pointers(const SymbolFor& symbol_for, const std::map<std::uint32_t, std::uint16_t>& internal_selector) {
    std::set<std::uint32_t> covered;
    for (const auto& [a, i] : ins_) {
        for (std::size_t k = 0; k < i.bytes.size(); ++k) covered.insert(a + static_cast<std::uint32_t>(k));
    }
    for (const auto& [a, d] : symbolic_) {
        for (std::uint32_t k = 0; k < d.size; ++k) covered.insert(a + k);
    }
    for (const auto& [off, tseg] : internal_selector) {
        if (!sites_.contains(off)) continue;
        // the offset before the selector (a stored pointer, `call far`), or pushed right after it (`push seg X` / `push
        // 0FF1h`: 68 ss ss 68 oo oo)
        std::int64_t place = static_cast<std::int64_t>(off) - 2;
        if (off >= 1 && blob_[off - 1] == 0x68 && off + 2 < blob_.size() && blob_[off + 2] == 0x68) place = static_cast<std::int64_t>(off) + 3;
        const std::int64_t p = place;
        if (p < start_ || p + 2 > end_) continue;
        const std::uint32_t q = static_cast<std::uint32_t>(p);
        if (sites_.contains(q) || sites_.contains(q + 1)) continue;
        const std::uint16_t value = blob_u16(q);
        const auto name = named(symbol_for(FunctionRef{tseg, value}));
        if (covered.contains(q) || covered.contains(q + 1)) {
            // no instruction begins with a fix-up: what runs up to a selector's, over the offset of a function of that segment, is a table read as code
            // (USER exports one by name, FT_USRFTHKTHKCONNECTIONDATA at 29:04FA: `jmp far [bp + si]` was the end of one pointer and the start of
            // INITTHREADINPUT's, whose number stayed, and KERNEL32 called the function that had come to lie there)
            if (!name || place != static_cast<std::int64_t>(off) - 2 || covered.contains(off) || symbolic_.contains(q)) continue;
            bool named_already = false;
            for (const auto& [a, d] : symbolic_) named_already = named_already || (a < off && a + d.size > q);
            if (named_already) continue;
            std::erase_if(ins_, [&](const auto& i) { return i.first < off && i.first + i.second.bytes.size() > q; });
        }
        if (name) {
            externs_.emplace(*name, Linkage::Far);
            sites_[q] = Directive{2, "dw   offset " + *name};
            selector_names(off, *name);
            continue;
        }
        if (q == off + 3 || (q >= 1 && (blob_[q - 1] == 0x9A || blob_[q - 1] == 0xEA))) {
            // a call or a pushed pointer into the middle of a function: that place is an entry of its own (USER 35:035A
            // `call far 43:0234`, inside sub_43_01D4 -- rebuilt from C, the call ran its filler)
            raw_far_entries_.insert({tseg, value});
        }
    }
}

// The code segment whose selector makes a far pointer with the number the instruction at `at` gives, in one of the two
// shapes a far pointer is built in -- `push seg X` right before `push n`, or the two words stored side by side (`mov
// [m], n` / `mov [m+2], seg X`, either order) -- or nullopt.
std::optional<std::uint16_t> Function::pointer_selector(const platforms::Decoder& md, std::uint32_t at, const Insn& data,
                                                        const std::map<std::uint32_t, std::uint16_t>& selectors) const {
    if (data.bytes[0] == 0x68 && data.bytes.size() == 3) {
        if (at >= 3 && blob_[at - 3] == 0x68) {
            const auto it = selectors.find(at - 2);
            if (it != selectors.end()) return it->second;
        }
        return std::nullopt;
    }
    const auto decode_at = [&](std::uint32_t where) {
        const std::size_t room = std::min<std::size_t>(blob_.size() - where, kLongestInsn);
        return decode_one(md, ByteView(blob_).subspan(where, room), where);
    };
    const std::optional<Decoded> me = decode_at(at);
    if (!me) return std::nullopt;
    const Operand* m = nullptr;
    for (const Operand& o : me->operands) {
        if (o.type == X86_OP_MEM) {
            m = &o;
            break;
        }
    }
    if (!m) return std::nullopt;
    // (the store right after it, and each that may end where it begins: read here, since one with a fix-up in it may be kept as its bytes)
    std::vector<std::uint32_t> others{at + static_cast<std::uint32_t>(data.bytes.size())};
    if (selectors.contains(at - 2)) {
        for (std::uint32_t size = kShortestWordStore; size <= kLongestWordStore && size <= at; ++size) others.push_back(at - size);
    }
    for (const std::uint32_t other : others) {
        if (other >= blob_.size()) continue;
        const std::optional<Decoded> ins = decode_at(other);
        if (!ins || ins->size < kShortestWordStore || (other < at && other + ins->size != at)) continue;
        const auto sel = selectors.find(other + ins->size - 2);
        if (sel == selectors.end()) continue;
        const Operand* om = nullptr;
        for (const Operand& o : ins->operands) {
            if (o.type == X86_OP_MEM) {
                om = &o;
                break;
            }
        }
        if (om && om->base == m->base && om->index == m->index && om->segment == m->segment && om->disp == m->disp + 2) return sel->second;
    }
    return std::nullopt;
}

// The instruction that gives the offset of the far address whose selector is the fix-up at `selector`: the next thing pushed after it, another register loaded
// beside it, the word below it in memory stored or compared a few instructions away. nullopt: its selector is used alone, or the offset is no number.
std::optional<std::uint32_t> Function::partner_of(std::uint32_t selector) const {
    constexpr int kInstructions = 4;
    auto own = begins_.upper_bound(selector);
    if (own == begins_.begin()) return std::nullopt;
    --own;
    const std::optional<Gives> mine = gives_at(blob_, *own);
    if (!mine || mine->number != selector) return std::nullopt;
    const auto pushes = [&](std::uint32_t at) {
        const std::uint8_t b = blob_[at] == 0x66 && at + 1 < blob_.size() ? blob_[at + 1] : blob_[at];
        const std::uint32_t next = at + (blob_[at] == 0x66 ? 2 : 1);
        return (b >= 0x50 && b <= 0x57) || b == 0x06 || b == 0x0E || b == 0x16 || b == 0x1E || b == 0x68 || b == 0x6A || b == 0x60 || b == 0x9C ||
               (b == 0xFF && next < blob_.size() && (blob_[next] & 0x38) == 0x30);
    };
    const auto goes_elsewhere = [&](std::uint32_t at) {   // a call or a jump: what is pushed after it is another call's
        const std::uint8_t b = blob_[at];
        const std::uint8_t form = at + 1 < blob_.size() ? (blob_[at + 1] >> 3 & 7) : std::uint8_t{0};
        return (b >= 0xE8 && b <= 0xEB) || b == 0x9A || (b >= 0x70 && b <= 0x7F) || (b >= 0xE0 && b <= 0xE3) || (b == 0xFF && form >= 2 && form <= 5);
    };
    const auto is_partner = [&](std::uint32_t at) {
        const std::optional<Gives> other = gives_at(blob_, at);
        if (!other || other->kind != mine->kind) return false;
        if (mine->kind == Gives::Kind::Load) {   // (a 0 beside a selector is as well a count, or the low half of a number: an offset in DX:AX, or in a register that addresses)
            const bool addresses = other->what == 3 || other->what >= 6, in_dx_ax = mine->what == 2 && other->what == 0;
            // (or the two are pushed right after, the selector first: COMMDLG's 3:19F6 hands SetWindowLong the function at 3:0000, `mov cx, 0; mov dx, seg 3;
            // push dx; push cx`)
            const std::uint32_t after = std::max(mine->number, other->number) + 2;
            const bool pushed = after + 2 <= blob_.size() && blob_[after] == 0x50 + mine->what && blob_[after + 1] == 0x50 + other->what;
            return other->what != mine->what && (blob_u16(other->number) != 0 || addresses || in_dx_ax || pushed);
        }
        return other->what == mine->what && static_cast<std::uint16_t>(other->disp + 2) == static_cast<std::uint16_t>(mine->disp);
    };
    int count = 0;
    std::uint32_t last = *own;
    for (auto after = std::next(own); after != begins_.end() && count < kInstructions && *after - last <= kLongestInsn; last = *after, ++after, ++count) {
        if (mine->kind == Gives::Kind::Push) {   // (what is pushed next is the offset, whatever it is)
            if (pushes(*after)) return blob_[*after] == 0x68 ? std::optional(*after) : std::nullopt;
            if (goes_elsewhere(*after)) return std::nullopt;
        } else if (is_partner(*after)) {
            return *after;
        }
        if (mine->kind == Gives::Kind::Load) break;   // (right beside it)
    }
    if (mine->kind == Gives::Kind::Push) return std::nullopt;
    count = 0;
    last = *own;
    for (auto before = own; before != begins_.begin() && count < kInstructions; ++count) {
        --before;
        if (last - *before > kLongestInsn) break;
        if (is_partner(*before)) return *before;
        if (mine->kind == Gives::Kind::Load) break;
        last = *before;
    }
    return std::nullopt;
}

// The last look, at what is written and not at why: each such selector whose offset is a number, and still that number.
void Function::find_numbers_left(const SymbolFor& symbol_for, const std::map<std::uint32_t, std::uint16_t>& selectors) {
    const auto is_named = [&](std::uint32_t number) {
        if (sites_.contains(number)) return true;
        const auto after = symbolic_.upper_bound(number);
        if (after == symbolic_.begin()) return false;
        const auto& [at, d] = *std::prev(after);
        return number < at + d.size;
    };
    for (const auto& [off, segment] : selectors) {
        std::optional<std::uint32_t> number;
        const auto next = begins_.upper_bound(off);
        const bool followed = next != begins_.begin() && off - *std::prev(next) < kLongestInsn && gives_at(blob_, *std::prev(next)).has_value();
        if (const auto partner = partner_of(off)) number = gives_at(blob_, *partner)->number;
        else if (!followed && off >= start_ + 2 && !begins_.contains(off - 1)) number = off - 2;   // (a table's entry, a far call)
        if (!number || *number < start_ || *number + 2 > end_ || is_named(*number) || is_named(*number + 1)) continue;
        const std::uint16_t value = blob_u16(*number);
        if (const auto name = named(symbol_for(FunctionRef{segment, value}))) numbers_left_.push_back({off, segment, value, *name});
    }
}

// A far pointer to one of the module's functions put together in the code: its selector is a fix-up (or CS), its offset
// a plain number -- the function's, in the original. Built from the number, the pointer would still go where the
// function WAS (USER's 3:1505 `mov word ptr [bp-18h], 1587h` with segment 10's selector: the window procedure BEAR306,
// rebuilt from C and placed after its frame, entered at its old place -- the frame's filler). So that number is written
// as the function's offset, by its name.
// selectors: {offset of the fix-up: the segment it is the selector of}
void Function::far_pointer_offsets(const platforms::Decoder& md, const SymbolFor& symbol_for,
                                   const std::map<std::uint32_t, std::uint16_t>& selectors, std::uint16_t seg) {
    // (the selector is the one beside it -- a few instructions away: a frame may hold selectors of several segments,
    // each with a function at the same offset: USER's `push seg 12; push 0FF1h`, LoadDIBCursorHandler, where 35:0FF1 is
    // a function too)
    std::vector<std::uint32_t> own;
    for (const auto& [a, i] : ins_) {
        if ((i.mnemonic == "push" && i.operands == "cs") || (i.mnemonic == "mov" && std::string_view(i.operands).ends_with(", cs"))) own.push_back(a);
    }
    if (selectors.empty() && own.empty()) return;
    const auto near_to = [](std::uint32_t a, std::uint32_t b) { return std::abs(static_cast<std::int64_t>(a) - static_cast<std::int64_t>(b)) <= kNear; };
    std::map<std::uint32_t, std::uint32_t> partners;   // {the instruction that gives the offset: the fix-up of its selector}
    for (const auto& [off, t] : selectors)
        if (const auto p = partner_of(off)) partners.emplace(*p, off);
    std::vector<std::pair<std::uint32_t, Insn>> candidates(ins_.begin(), ins_.end());
    for (const auto& [at, i] : candidates) {
        const Bytes& data = i.bytes;
        const auto partner = partners.find(at);
        if (i.target || (i.mnemonic != "mov" && i.mnemonic != "push" && (i.mnemonic != "cmp" || partner == partners.end())) || data.size() < 3) continue;
        const bool imm16_form = data[0] == 0x68 || (data[0] >= 0xB8 && data[0] <= 0xBF) || data[0] == 0xC7 ||
                                ((data[0] == 0x26 || data[0] == 0x2E || data[0] == 0x36 || data[0] == 0x3E) && data.size() > 3 && data[1] == 0xC7);
        if (!imm16_form && i.mnemonic != "cmp") continue;   // (an imm16 form: push, mov reg / mem)
        const std::uint16_t value = static_cast<std::uint16_t>(data[data.size() - 2] | (data[data.size() - 1] << 8));
        // (in the exact shape of a far pointer its selector says whose offset it is: VER's `push seg DGROUP; push 10h` is the data its 32-bit side
        // connects to, not the function at 4:0010, whose selector is in the table before -- Windows' first start died in ThunkConnect16)
        const std::optional<std::uint16_t> in_shape = pointer_selector(md, at, i, selectors);
        const std::optional<std::uint16_t> its_own = in_shape || partner == partners.end() ? in_shape : std::optional(selectors.at(partner->second));
        // (a 0 only in that shape: NETDI's 43:0138 puts the dialog procedure at 43:0000 in its property page, and got the function that stood there after it)
        if (value == 0 && !its_own) continue;
        // (beside DS or SS it is a place in the data, though a selector of a segment with a function there is near: SYSDETMG's 5:83FC hands on the text at DS:4F56,
        // and got the offset of 5:4F56)
        if (!its_own && beside_the_data(blob_, begins_, at)) continue;
        std::set<std::uint16_t> segs;
        if (its_own) segs.insert(*its_own);
        for (const auto& [o, t] : selectors) {
            if (!its_own && near_to(o, at)) segs.insert(t);
        }
        if (!its_own && std::any_of(own.begin(), own.end(), [&](std::uint32_t a) { return near_to(a, at); })) segs.insert(seg);
        std::set<std::string> names;
        for (const std::uint16_t t : segs) {
            if (const auto n = named(symbol_for(FunctionRef{t, value}))) names.insert(*n);
        }
        if (names.empty()) {
            // a far pointer to where no function is known to begin: a function nothing else calls (USER's callback at
            // 1:3452, `push seg 1 / push 3452h`, passed to an enumeration -- taken for the tail of sub_1_3412, and gone
            // with it when that was rebuilt from C): that place is an entry of its own. Only in the exact shapes of a
            // far pointer -- a number merely near a selector is not one (taken loosely, 126 of USER's functions went
            // back to assembly for constants)
            if (in_shape) {
                const auto limit = code_segments_.find(*in_shape);
                if (value < (limit == code_segments_.end() ? 0u : limit->second)) raw_far_entries_.insert({*in_shape, value});
            }
            continue;
        }
        if (names.size() != 1) continue;
        const std::string& name = *names.begin();
        const std::string line = mnemonic(at);
        const auto replaced = offset_in_place_of_immediate(line, value, name);
        if (!replaced) continue;
        externs_.emplace(name, Linkage::Far);
        symbolic_[at] = Directive{static_cast<std::uint32_t>(data.size()), *replaced};   // (written by its name: see write)
        // its selector, right beside it, is of the segment that function is put in
        const std::uint32_t number = at + static_cast<std::uint32_t>(data.size()) - 2;
        std::optional<std::uint32_t> beside;
        if (partner != partners.end()) beside = partner->second;
        else for (const auto& [o, t] : selectors) {
            const std::uint32_t away = o > number ? o - number : number - o;
            if (away > 6 || named(symbol_for(FunctionRef{t, value})) != name) continue;
            if (!beside || away < (*beside > number ? *beside - number : number - *beside)) beside = o;
        }
        if (beside) selector_names(*beside, name);
    }
}

// A near pointer to a function of the segment kept in a word of the data (`mov word [1579h], 3EFh`, SUWIN's segment 10), or one compared with it: the
// function's offset, by its name.
void Function::near_pointer_offsets(ByteView segment, const SymbolFor& symbol_for, std::uint16_t seg) {
    std::optional<std::set<std::pair<std::uint16_t, std::uint16_t>>> kept;
    const std::vector<std::pair<std::uint32_t, Insn>> all(ins_.begin(), ins_.end());
    for (const auto& [at, i] : all) {
        const Bytes& data = i.bytes;
        if (data.size() != 6 || !((data[0] == 0xC7 && data[1] == 0x06) || (data[0] == 0x81 && data[1] == 0x3E))) continue;
        if (!kept) kept = decompile::describe::near_pointer_targets(segment);
        const std::uint16_t word = static_cast<std::uint16_t>(data[2] | data[3] << 8), value = static_cast<std::uint16_t>(data[4] | data[5] << 8);
        if (!kept->contains({word, value})) continue;
        const auto name = named(symbol_for(FunctionRef{seg, value}));
        if (!name) continue;
        const auto replaced = offset_in_place_of_immediate(mnemonic(at), value, *name);
        if (!replaced) continue;
        externs_.emplace(*name, Linkage::Near);
        symbolic_[at] = Directive{static_cast<std::uint32_t>(data.size()), *replaced};
    }
}

// The selector at `off` is written as the segment `name` is in: in its directive, and in the instruction that holds it.
void Function::selector_names(std::uint32_t off, const std::string& name) {
    const auto site = sites_.find(off);
    if (site == sites_.end() || !site->second.text.starts_with("dw   seg ")) return;
    const std::string was = site->second.text.substr(5);   // `seg X`
    site->second.text = "dw   seg " + name;
    for (auto& [at, d] : symbolic_) {
        if (at <= off && off < at + d.size && d.text.ends_with(was)) d.text = d.text.substr(0, d.text.size() - was.size()) + "seg " + name;
    }
}

std::string Function::mnemonic(std::uint32_t at) const {
    const Insn& i = ins_.at(at);
    const std::string& ops = i.operands;
    if (const auto op = assembly::string_op(i.mnemonic + " ")) {
        std::string without = text::replace_all(ops, "es:[di]", "");
        if (without.find(':') == std::string::npos) {
            return std::string(text::trim(std::string(op->prefix) + std::string(op->op) + op->width));
        }
    }
    if (i.target) {
        const std::string label = std::format("L_{:04X}", *i.target);
        const std::string& mn = i.mnemonic;
        if (mn == "loop" || mn == "loope" || mn == "loopne" || mn == "jcxz" || mn == "jecxz") return std::format("{} {}", pad_right(mn, 6), label);
        return std::format("{} {} {}", pad_right(mn, 6), i.bytes.size() == 2 ? "short" : "near ptr", label);
    }
    std::string shown = ops;
    if (const auto cs = cs_labels_.find(at); cs != cs_labels_.end()) {   // what it reads through CS, by its label
        const std::uint32_t disp = cs->second;
        if (disp) {
            shown = replace_hex_word(shown, disp, std::format("L_{:04X}", disp));
        } else {
            shown = text::replace_first(shown, "cs:[", "cs:[L_0000 + ");
        }
    }
    shown = default_ds(shown);
    return assembly::with_its_index_said(assembly::instruction(i.mnemonic, shown));
}

bool Function::stays_inside(std::uint32_t at, std::uint32_t lo, std::uint32_t hi) const {
    const Insn& i = ins_.at(at);
    if (i.target && !(lo <= *i.target && *i.target < hi)) return false;
    const auto disp = cs_labels_.find(at);
    return disp == cs_labels_.end() || (lo <= disp->second && disp->second < hi);
}

// Whether a label is referred to from inside [lo, hi) (so a piece writes it).
bool Function::used(std::uint32_t label, std::uint32_t lo, std::uint32_t hi) {
    if (!(lo <= label && label < hi)) return false;
    if (!refs_) {   // (who refers to each label, once)
        refs_.emplace();
        for (const auto& [a, i] : ins_) {
            if (i.target) (*refs_)[*i.target].push_back(a);
        }
        for (const auto& [a, d] : cs_labels_) (*refs_)[d].push_back(a);
        for (const std::uint32_t t : tables_) (*refs_)[blob_u16(t)].push_back(t);
    }
    const auto it = refs_->find(label);
    if (it == refs_->end()) return false;
    return std::any_of(it->second.begin(), it->second.end(), [&](std::uint32_t a) { return lo <= a && a < hi; });
}

std::map<std::uint32_t, assembly::Candidate> Function::candidates() const {
    std::map<std::uint32_t, assembly::Candidate> out;
    if (bits_ != 16) return out;   // (see write)
    for (const auto& [at, i] : ins_) {
        // (these stay their bytes, which are the same to every assembler)
        if (pushes_a_negative_double_word(i.bytes) || assembly::has_another_encoding_in_masm(i.bytes)) continue;
        if (!i.target && !cs_labels_.contains(at)) {   // (a CS label is checked in the whole)
            out[at] = assembly::Candidate{mnemonic(at), i.bytes, Bytes(i.bytes.size(), 0)};
        }
    }
    return out;
}

std::map<std::string, std::uint32_t> Function::raw_calls_into_holes() {
    std::map<std::string, std::uint32_t> out;
    const platforms::Decoder md = platforms::Decoder::open(platforms::Arch::X86, bits_, false);
    const std::size_t size = bits_ == 16 ? 3 : 5;
    std::set<std::uint32_t> decoded;
    for (const auto& [a, i] : ins_) {
        for (std::size_t k = 0; k < i.bytes.size(); ++k) decoded.insert(a + static_cast<std::uint32_t>(k));
    }
    std::map<std::uint32_t, std::string> hole_symbol;
    for (const Hole& h : holes_) hole_symbol[h.start] = h.symbol;
    const auto in_hole = [&](std::uint32_t x) {
        return std::any_of(holes_.begin(), holes_.end(), [&](const Hole& h) { return h.start <= x && x < h.end; });
    };
    std::uint32_t at = start_;
    while (at < end_) {
        if (decoded.contains(at) || in_hole(at)) {
            ++at;
            continue;
        }
        std::uint32_t stop = at;
        while (stop < end_ && !decoded.contains(stop) && !in_hole(stop)) ++stop;
        const auto call_at = [&](std::uint32_t a, std::uint8_t op, std::uint8_t lo8, std::uint8_t hi8) {
            const auto rel = static_cast<std::int16_t>(lo8 | (hi8 << 8));
            const auto h = hole_symbol.find(static_cast<std::uint32_t>(static_cast<std::int64_t>(a) + 3 + rel) & 0xFFFF);
            if (h == hole_symbol.end()) return;
            out.emplace(h->second, a);
            raw_hole_calls_[a] = HoleCall{h->second, op};
        };
        // (texts and tables lie between such code, and their bytes are not all instructions: read on after the one that is not. The first of them
        // ended the reading, and SYSDETMG's 4:0EE2, behind a table of its strings' addresses, called into the C placed where 4:1070 had been)
        for (std::uint32_t from = at; from < stop;) {
            std::uint32_t next = from;
            for (const platforms::Insn& ins : md.disasm(ByteView(blob_).subspan(from, stop - from), from)) {
                if ((ins.bytes[0] == 0xE8 || ins.bytes[0] == 0xE9) && ins.size == size && bits_ == 16)
                    call_at(static_cast<std::uint32_t>(ins.address), ins.bytes[0], ins.bytes[1], ins.bytes[2]);
                next = static_cast<std::uint32_t>(ins.address + ins.size);
            }
            from = next + 1;
        }
        // (`push cs / call`, a far function called in its own segment, wherever the reading stood when it came there)
        for (std::uint32_t a = at; bits_ == 16 && a + 4 <= stop; ++a)
            if (blob_[a] == 0x0E && blob_[a + 1] == 0xE8) call_at(a + 1, 0xE8, blob_[a + 2], blob_[a + 3]);
        at = stop;
    }
    return out;
}

void Function::name_place(std::uint32_t offset, std::string symbol) {
    publics_.push_back({offset, std::move(symbol)});
    std::sort(publics_.begin(), publics_.end());
}

void Function::unname_place(const std::string& symbol) {
    std::erase_if(publics_, [&](const PublicSymbol& p) { return p.symbol == symbol; });
}

// Code no function's instructions reach is kept as its bytes, and a jump in it goes where it went: into filler, where the function it ends in became C and is
// placed elsewhere. WINOA386's 2:4670, called from such bytes too (2:02EE), pushes two numbers and goes on in the middle of 2:4687: every DOS window that closed
// fast crashed. Text and tables are such bytes as well, and read as code they are full of jumps: only what a near call of theirs calls is followed, to its ends,
// and one that comes upon bytes that are no instruction says nothing.
std::optional<std::pair<std::uint32_t, std::uint32_t>> Function::raw_jump_into_a_hole() const {
    if (holes_.empty() || bits_ != 16) return std::nullopt;
    const platforms::Decoder md = platforms::Decoder::open(platforms::Arch::X86, bits_, false);
    const std::uint32_t end = std::min<std::uint32_t>(end_, static_cast<std::uint32_t>(blob_.size()));
    std::vector<bool> taken(end, false);   // decoded already, or a function rebuilt from C
    for (const auto& [a, i] : ins_)
        for (std::size_t k = 0; k < i.bytes.size() && a + k < end; ++k) taken[a + k] = true;
    for (const auto& [a, d] : calls_)
        for (std::uint32_t k = a; k < std::min(end, a + 3); ++k) taken[k] = true;
    for (const Hole& h : holes_)
        for (std::uint32_t k = h.start; k < std::min(end, h.end); ++k) taken[k] = true;
    const auto rel16 = [&](std::uint32_t a) { return (a + 2 + (blob_[a] | blob_[a + 1] << 8)) & 0xFFFF; };
    std::set<std::uint32_t> called;
    for (std::uint32_t a = start_; a + 3 <= end; ++a) {
        if (blob_[a] != 0xE8 || taken[a]) continue;
        if (const std::uint32_t t = rel16(a + 1); t >= start_ && t < end && !taken[t]) called.insert(t);
    }
    for (const std::uint32_t entry : called) {
        std::optional<std::pair<std::uint32_t, std::uint32_t>> found;
        std::set<std::uint32_t> seen;
        std::vector<std::uint32_t> work{entry};
        bool code = true;
        while (code && !work.empty()) {
            std::uint32_t at = work.back();
            work.pop_back();
            while (code && seen.insert(at).second) {
                if (at < start_ || at >= end) {
                    code = false;
                    break;
                }
                if (taken[at]) break;   // (on into code that is followed)
                const std::vector<platforms::Insn> one = md.disasm(ByteView(blob_).subspan(at, std::min<std::size_t>(15, end - at)), at, 1);
                if (one.empty()) {
                    code = false;
                    break;
                }
                const std::uint32_t next = at + static_cast<std::uint32_t>(one[0].size);
                const std::uint8_t op = blob_[at];
                std::optional<std::uint32_t> to;
                if (op == 0xEB || (op >= 0x70 && op <= 0x7F) || (op >= 0xE0 && op <= 0xE3)) to = (next + static_cast<std::uint32_t>(static_cast<std::int8_t>(blob_[at + 1]))) & 0xFFFF;
                else if ((op == 0xE8 || op == 0xE9) && one[0].size == 3) to = rel16(at + 1);
                else if (op == 0x0F && one[0].size == 4 && (blob_[at + 1] & 0xF0) == 0x80) to = rel16(at + 2);
                if (to) {
                    const auto hole = std::find_if(holes_.begin(), holes_.end(), [&](const Hole& h) { return h.start <= *to && *to < h.end; });
                    const bool by_name = hole != holes_.end() && *to == hole->start && (op == 0xE8 || op == 0xE9);   // (written by its name)
                    if (hole != holes_.end() && !by_name && !found) found = {at, *to};
                    if (hole == holes_.end() && op != 0xE8) work.push_back(*to);
                }
                if (op == 0xEB || op == 0xE9 || op == 0xEA || op == 0xC2 || op == 0xC3 || op == 0xCA || op == 0xCB || op == 0xCF || (op == 0xFF && (blob_[at + 1] & 0x30) == 0x20)) break;
                at = next;
            }
        }
        if (code && found) return found;
    }
    return std::nullopt;
}

std::string Function::write(const Good& good_in, std::optional<std::pair<std::uint32_t, std::uint32_t>> piece) {
    const std::uint32_t lo = piece ? piece->first : start_;
    const std::uint32_t hi = piece ? piece->second : end_;
    Good good = good_in;
    if (bits_ == 32) good = std::set<std::uint32_t>{};   // (its instructions as their bytes: see the constructor)
    if (!holes_.empty() && !raw_scanned_) {
        // (a call in bytes not followed as code to a function rebuilt from C is written by its name: the function is
        // placed elsewhere, and the displacement in the bytes would not)
        raw_scanned_ = true;
        raw_calls_into_holes();
        for (const auto& [a, c] : raw_hole_calls_) externs_[c.symbol] = Linkage::Near;
    }
    const auto inside = [&](std::uint32_t x) { return lo <= x && x < hi; };
    const auto good_has = [&](std::uint32_t a) { return !good || good->contains(a); };
    std::set<std::uint32_t> covered;   // (inside an instruction)
    if (!good) {
        for (const auto& [a, i] : ins_) {
            for (std::size_t k = 1; k < i.bytes.size(); ++k) covered.insert(a + static_cast<std::uint32_t>(k));
        }
    } else {
        for (const std::uint32_t a : *good) {
            const auto i = ins_.find(a);
            if (i == ins_.end()) continue;
            for (std::size_t k = 1; k < i->second.bytes.size(); ++k) covered.insert(a + static_cast<std::uint32_t>(k));
        }
    }
    std::vector<std::string> out;
    out.push_back(std::format("; {}, {}: {}:{:04x}-{:04x} -- written in assembly, as its author wrote it: what the", module_, public_, seg_, lo, hi));
    out.push_back("; loader fixes and the calls out of the function are written as what they refer to;");
    out.push_back("; an instruction the assembler would encode differently is given as bytes.");
    out.push_back(std::format("CODE{} segment byte public use16 'MCODE'", seg_));
    out.push_back(".386p");   // (behind the segment's line: in front of it MASM takes 32 bits as what an address without a register has, `ds:[046h]`)
    out.push_back(std::format("        assume cs:CODE{0}, ds:nothing, es:nothing, ss:nothing", seg_));
    std::set<std::string> mine;
    std::map<std::string, Linkage> links;   // other pieces of the frame are near; what the code names comes after and wins
    for (const PublicSymbol& p : publics_) {
        if (inside(p.offset)) {
            mine.insert(p.symbol);
        } else {
            links[p.symbol] = Linkage::Near;
        }
    }
    for (const auto& [sym, k] : externs_) links[sym] = k;
    for (const auto& [sym, k] : links) {
        if (!mine.contains(sym)) out.push_back(std::format("        extrn {}:{}", sym, linkage_text(k)));
    }
    std::map<std::uint32_t, std::vector<std::string>> entry;
    for (const PublicSymbol& p : publics_) {
        if (inside(p.offset)) {
            out.push_back("        public " + p.symbol);
            entry[p.offset].push_back(p.symbol);
        }
    }
    // an instruction something enters in its middle (hand-written overlapping entries: `cmp ax, 0B1xxh` chains entered
    // one byte in, where they read `mov cl, xx`) is written as its bytes -- the same bytes, and the place inside it gets
    // its label
    std::set<std::uint32_t> targets;
    for (const auto& [o, names] : entry) targets.insert(o);
    for (const std::uint32_t x : labels_) {
        if (inside(x)) targets.insert(x);
    }
    std::set<std::uint32_t> split;
    for (const auto& [a, i] : ins_) {
        if (inside(a) && any_in(targets, a + 1, a + static_cast<std::uint32_t>(i.bytes.size()))) split.insert(a);
    }
    std::map<std::size_t, std::uint32_t> jumps;   // where in the text a jump to a label is -> the jump
    Bytes run;
    const auto flush = [&] {
        for (std::size_t i = 0; i < run.size(); i += 16) {
            out.push_back("        db   " + db_bytes(ByteView(run).subspan(i, std::min<std::size_t>(16, run.size() - i))));
        }
        run.clear();
    };
    std::uint32_t at = lo, last = lo;   // (last: where the item before began)
    // A symbol inside what was written as one item -- a table's entry, a far address -- gets its label there. Without a label the assembler gives a public
    // the value 0 and says nothing: SUWIN's sub_2_6801 stood at 0000:0000.
    const auto names_passed = [&] {
        for (auto e = entry.upper_bound(last); e != entry.end() && e->first < at; ++e) {
            out.push_back(std::format("        org  $-{}", at - e->first));
            for (const std::string& name : e->second) out.push_back(name + ":");
            out.push_back(std::format("        org  $+{}", at - e->first));
        }
        last = at;
    };
    while (at < hi) {
        names_passed();
        const auto hole = std::find_if(holes_.begin(), holes_.end(), [&](const Hole& h) { return h.start == at; });
        if (hole != holes_.end()) {
            flush();
            out.push_back(std::format("        db   {} dup (0CCh)                         ; {}, rebuilt from C, is placed after this", hole->end - hole->start, hole->symbol));
            last = at = hole->end;
            continue;
        }
        if (const auto e = entry.find(at); e != entry.end()) {
            flush();
            for (const std::string& name : e->second) out.push_back(name + ":");
        }
        if (labels_.contains(at) && used(at, lo, hi)) {
            flush();
            out.push_back(std::format("L_{:04X}:", at));
        }
        if (const auto d = symbolic_.find(at); d != symbolic_.end() && good) {
            flush();
            out.push_back("        " + d->second.text);
            at += d->second.size;
        } else if (const auto s = sites_.find(at); s != sites_.end()) {
            flush();
            out.push_back("        " + s->second.text);
            at += s->second.size;
        } else if (tables_.contains(at) && inside(blob_u16(at))) {
            flush();
            const std::uint32_t t = blob_u16(at);
            // an entry is a label where an instruction of this piece is written; anywhere else (a function rebuilt from
            // C, the middle of an instruction: a table guessed too long reads on into data) it is the number it is -- the
            // same bytes
            const bool held = ins_.contains(t) && good_has(t) && !covered.contains(t) &&
                              !std::any_of(holes_.begin(), holes_.end(), [&](const Hole& h) { return h.start <= t && t < h.end; });
            out.push_back(held ? std::format("        dw   L_{:04X}", t) : std::format("        dw   0{:04X}h", t));
            at += 2;
        } else if (const auto c = calls_.find(at); c != calls_.end()) {
            flush();
            out.push_back("        " + c->second.text);
            at += c->second.size;
        } else if (ins_.contains(at) && good_has(at) && !split.contains(at) && stays_inside(at, lo, hi)) {
            flush();
            if (ins_.at(at).target) jumps.emplace(out.size(), at);
            out.push_back("        " + mnemonic(at));
            at += static_cast<std::uint32_t>(ins_.at(at).bytes.size());
        } else if (const auto other = ins_.find(at); other != ins_.end() && !split.contains(at) && other->second.target &&
                                                        !inside(*other->second.target) && !other->second.bytes.empty() &&
                                                        (other->second.bytes[0] == 0xE8 || other->second.bytes[0] == 0xE9) &&
                                                        std::any_of(publics_.begin(), publics_.end(), [&](const PublicSymbol& p) { return p.offset == *other->second.target; })) {
            // a near call or jump to the start of a function another piece of this segment writes: by that function's name.
            // As bytes the call held only while nothing between moved -- PAINT's `push cs / call 1445`, _SelectFontFaceItem
            // from _DispatchMenuCommand, called the wrong place once a function rebuilt from C left no filler
            flush();
            const std::uint32_t t = *other->second.target;
            const auto p = std::find_if(publics_.begin(), publics_.end(), [&](const PublicSymbol& q) { return q.offset == t; });
            out.push_back("        " + transfer_text(other->second.bytes[0] == 0xE8, p->symbol));
            at += static_cast<std::uint32_t>(other->second.bytes.size());
        } else if (ins_.contains(at) && !split.contains(at)) {
            flush();
            const Insn& i = ins_.at(at);
            // (a place in this segment it reads through CS -- a switch's table, `jmp word ptr cs:[bx + 0A34h]` -- is the label written
            // there, not its number: the instruction then holds wherever the table goes. The two bytes of the number, found once past
            // the opcode; the list's last pass turns a label no piece defines back into its number)
            std::optional<std::size_t> word_at;
            std::uint32_t t = 0;
            if (const auto cs = cs_labels_.find(at); cs != cs_labels_.end() && cs->second <= 0xFFFF) {
                t = cs->second;
                std::vector<std::size_t> found;
                for (std::size_t k = 1; k + 1 < i.bytes.size(); ++k)
                    if (i.bytes[k] == (t & 0xFF) && i.bytes[k + 1] == ((t >> 8) & 0xFF)) found.push_back(k);
                if (found.size() == 1) word_at = found[0];
            }
            if (word_at) {
                const ByteView all(i.bytes);
                out.push_back(std::format("        db   {} ; {} {}", pad_right(db_bytes(all.subspan(0, *word_at)), 40), i.mnemonic, i.operands));
                out.push_back(std::format("        dw   L_{:04X}", t));
                if (*word_at + 2 < i.bytes.size()) out.push_back("        db   " + db_bytes(all.subspan(*word_at + 2)));
            } else {
                out.push_back(std::format("        db   {} ; {} {}", pad_right(db_bytes(i.bytes), 40), i.mnemonic, i.operands));
            }
            at += static_cast<std::uint32_t>(i.bytes.size());
        } else if (const auto h = raw_hole_calls_.find(at); h != raw_hole_calls_.end()) {
            flush();
            out.push_back("        " + transfer_text(h->second.opcode == 0xE8, h->second.symbol));
            at += bits_ == 16 ? 3 : 5;
        } else {
            run.push_back(blob_[at]);
            ++at;
        }
    }
    flush();
    names_passed();
    out.push_back(std::format("CODE{} ends", seg_));
    out.push_back("end");
    out.push_back("");
    // (a table read on into what is code or data: an entry whose place got no label is the number it is -- the same two
    // bytes)
    std::set<std::string> defined;
    for (const std::string& line : out) {
        if (line.size() == 7 && line.starts_with("L_") && line.back() == ':') defined.insert(line.substr(0, 6));
    }
    constexpr std::string_view kTableWord = "        dw   ";
    for (std::string& line : out) {
        if (line.size() == kTableWord.size() + 6 && line.starts_with(kTableWord) && line.compare(kTableWord.size(), 2, "L_") == 0) {
            const std::string label = line.substr(kTableWord.size());
            const bool four_hex = std::all_of(label.begin() + 2, label.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); });
            if (four_hex && !defined.contains(label)) line = std::string(kTableWord) + "0" + label.substr(2) + "h";
        }
    }
    // (nor is a jump into the middle of what is written as one piece -- a call the loader fixes -- a jump: it was read from the middle of another
    // instruction. USER's 28:1200, the `74 F4` of `push word ptr ss:[si-0Ch]`, goes into the far call at 11F2: one label that was not there, and none
    // of the segment's 66 functions could be its instructions)
    for (const auto& [n, place] : jumps) {
        const Insn& i = ins_.at(place);
        if (!defined.contains(std::format("L_{:04X}", *i.target))) out[n] = std::format("        db   {} ; {} {}", pad_right(db_bytes(i.bytes), 40), i.mnemonic, i.operands);
    }
    return text::join(out, "\n");
}

namespace {

// differences() for the piece [lo, hi) of the function's segment.
std::vector<std::uint32_t> differences_in(ByteView code, ByteView mask, const Function& f, std::uint32_t lo, std::uint32_t hi) {
    const ByteView want = f.blob().subspan(lo, hi - lo);
    std::set<std::uint32_t> fixed;   // offsets in the piece (a place before it wraps to one that is never looked up)
    for (const auto& [at, d] : f.sites()) {
        for (std::uint32_t k = 0; k < d.size; ++k) fixed.insert(at - lo + k);
    }
    for (const auto* group : {&f.calls(), &f.symbolic()}) {
        for (const auto& [at, d] : *group) {
            for (std::uint32_t k = 1; k < d.size; ++k) fixed.insert(at - lo + k);
        }
    }
    for (const std::uint32_t t : f.tables()) {
        fixed.insert(t - lo);
        fixed.insert(t - lo + 1);
    }
    for (const Hole& h : f.holes()) {
        for (std::uint32_t k = h.start; k < h.end; ++k) fixed.insert(k - lo);
    }
    std::vector<std::uint32_t> out;
    const std::size_t n = std::min(code.size(), want.size());
    for (std::size_t i = 0; i < n; ++i) {
        const bool masked = i < mask.size() && mask[i] != 0;
        if (code[i] != want[i] && !fixed.contains(static_cast<std::uint32_t>(i)) && !masked) out.push_back(lo + static_cast<std::uint32_t>(i));
    }
    return out;
}

}  // namespace

std::vector<std::uint32_t> differences(ByteView code, ByteView mask, const Function& f) {
    return differences_in(code, mask, f, f.start(), f.end());
}

std::optional<std::string> check_piece(ByteView object, const Function& f, std::uint32_t lo, std::uint32_t hi) {
    const toolchain::msc6::Code code = toolchain::msc6::object_code(object);
    if (code.code.size() != hi - lo) {
        // (where they part: an instruction encoded otherwise -- the bytes after it all move)
        const std::vector<std::uint32_t> bad = differences_in(code.code, code.mask, f, lo, hi);
        return std::format("{} bytes, the original {}{}", code.code.size(), hi - lo, bad.empty() ? std::string() : std::format(" (first differs at {:04x})", bad.front()));
    }
    // the places the loader sets are those of the piece: the function's own table, with the range narrowed
    const std::vector<std::uint32_t> bad = differences_in(code.code, code.mask, f, lo, hi);
    if (!bad.empty()) return std::format("differs at {:04x}", bad.front());
    return std::nullopt;
}

std::optional<std::string> check(ByteView object, const Function& f) {
    const toolchain::msc6::Code code = toolchain::msc6::object_code(object);
    const std::size_t want = f.end() - f.start();
    if (code.code.size() != want) {
        const std::vector<std::uint32_t> bad = differences(code.code, code.mask, f);
        return std::format("{} bytes, the original {}{}", code.code.size(), want, bad.empty() ? std::string() : std::format(" (first differs at {:04x})", bad.front()));
    }
    const std::vector<std::uint32_t> bad = differences(code.code, code.mask, f);
    if (!bad.empty()) return std::format("differs at {:04x}", bad.front());
    return std::nullopt;
}

}  // namespace cb::build::asm16
