#include "formats/pe_functions.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstring>
#include <format>
#include <initializer_list>
#include <set>
#include <string_view>
#include <unordered_set>

#include "core/capstone_api.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"

namespace cb::formats::pe_functions {

namespace {

namespace cs = cb::disasm::capstone;

constexpr const char* kReader = "pe_functions";
constexpr std::size_t kMaxInstructionBytes = 15;

Va to_va(std::uint64_t value, const char* what) {
    if (value > 0xFFFFFFFFull) throw UnsupportedError(kReader, 0, std::format("{} 0x{:x} is not a 32-bit address", what, value));
    return static_cast<Va>(value);
}

// A 32-bit x86 Capstone decoder. Not thread-safe: Capstone keeps decoding state in the handle.
class Decoder {
public:
    explicit Decoder(bool detail) : engine_(CS_ARCH_X86, CS_MODE_32, {.detail = detail, .slot = true}) {}

    // The instruction at the front of `code`; `code` and `address` move past it. nullptr when nothing decodes there
    // (the next call would try the same bytes again). The result is valid until the next call.
    const cs_insn* next(const std::uint8_t*& code, std::size_t& size, std::uint64_t& address) {
        return cs::api().cs_disasm_iter(engine_.handle(), &code, &size, &address, engine_.slot()) ? engine_.slot() : nullptr;
    }

private:
    cs::Engine engine_;
};

Instruction make_instruction(const cs_insn& c) {
    Instruction out;
    out.address = static_cast<Va>(c.address);
    out.size = static_cast<std::uint8_t>(c.size);
    out.mnemonic = c.mnemonic;
    out.op_str = c.op_str;
    if (c.detail != nullptr) {
        const cs_x86& x = c.detail->x86;
        out.disp = x.disp;
        out.disp_size = x.encoding.disp_size;
        out.disp_offset = x.encoding.disp_offset;
        out.imm_size = x.encoding.imm_size;
        out.imm_offset = x.encoding.imm_offset;
        for (int k = 0; k < x.op_count; ++k) {
            const cs_x86_op& o = x.operands[k];
            Operand op;
            switch (o.type) {
            case X86_OP_REG: op.kind = OperandKind::Register; break;
            case X86_OP_IMM:
                op.kind = OperandKind::Immediate;
                op.imm = o.imm;
                break;
            case X86_OP_MEM:
                op.kind = OperandKind::Memory;
                op.base = o.mem.base;
                op.index = o.mem.index;
                op.disp = o.mem.disp;
                break;
            default: break;
            }
            out.operands.push_back(op);
        }
    }
    return out;
}

// The target of `call imm`. With detail the first operand is read; without it, the operand text is a lone "0x..." number
// (how Capstone prints a direct near call).
std::optional<Va> call_target_of(const cs_insn& c, bool detail) {
    if (std::strcmp(c.mnemonic, "call") != 0) return std::nullopt;
    if (detail) {
        if (c.detail == nullptr || c.detail->x86.op_count < 1 || c.detail->x86.operands[0].type != X86_OP_IMM) return std::nullopt;
        const std::int64_t imm = c.detail->x86.operands[0].imm;
        if (imm < 0 || imm > 0xFFFFFFFFll) return std::nullopt;
        return static_cast<Va>(imm);
    }
    const std::string_view op = c.op_str;
    if (op.size() < 3 || op[0] != '0' || op[1] != 'x') return std::nullopt;
    std::uint64_t value = 0;
    const auto [end, ec] = std::from_chars(op.data() + 2, op.data() + op.size(), value, 16);
    if (ec != std::errc() || end != op.data() + op.size() || value > 0xFFFFFFFFull) return std::nullopt;
    return static_cast<Va>(value);
}

// The address a `push imm32` or a `mov ..., imm32` gives, read off the operand text: a constant the code passes or keeps (a
// function's address handed to the runtime -- the constructor the `eh vector constructor iterator` runs on each element).
std::optional<Va> constant_of(const cs_insn& c) {
    if (std::strcmp(c.mnemonic, "push") != 0) return std::nullopt;
    const std::string_view op = c.op_str;
    const std::size_t at = op.rfind("0x");
    if (at == std::string_view::npos || (at != 0 && op[at - 1] != ' ')) return std::nullopt;
    std::uint64_t value = 0;
    const auto [end, ec] = std::from_chars(op.data() + at + 2, op.data() + op.size(), value, 16);
    if (ec != std::errc() || end != op.data() + op.size() || value > 0xFFFFFFFFull || value < 0x10000) return std::nullopt;
    return static_cast<Va>(value);
}

struct Carved {
    std::vector<Va> addresses, targets;   // ascending; the sweep's decoded addresses and every direct call target
    std::vector<Function> functions;
};

// Whether the bytes at `at` are a C string: 8 or more printable characters and the zero that ends them. A thunk compiler keeps its
// names in .text, after padding (lz32.dll pushes the address of "FT_LzFTThkThkConnectionData"). Shorter runs can be code: a function
// that saves five registers and pushes a number ending in 00 begins "QSUVWh" and a zero. (A driver's messages for the debugger end their lines:
// "   ScsiId = %x\n" of NCR53C9X.SYS.)
bool reads_as_text(std::span<const std::uint8_t> data, std::size_t at) {
    std::size_t end = at;
    while (end < data.size() && ((data[end] >= 0x20 && data[end] < 0x7F) || (end > at && (data[end] == '\n' || data[end] == '\r' || data[end] == '\t')))) ++end;
    return end < data.size() && data[end] == 0 && end - at >= 8;
}

const CodeSection* section_holding(std::span<const CodeSection> sections, Va va) {
    for (const CodeSection& s : sections)
        if (s.contains(va)) return &s;
    return nullptr;
}

// The code addresses the module keeps, by its relocation table: an instruction's own number (`mov [window.proc], address`), a table of the data or of the
// code (a virtual table, a list of commands). Left out: what lies inside a function -- a `switch`'s jump table, and the filters and handlers of a
// `__try` (triples of the data: the enclosing one's number, the filter or 0, the handler), and where a `__finally` goes back to.
struct Kept {
    std::set<Va> addresses;
    std::vector<Va> words;   // where the relocation table's words are, sorted: no instruction begins at one, so no function does
    std::set<Va> read;       // the tables of bytes or words beside the code that `mov dl, [eax + table]` reads: a `switch`'s case numbers
    bool driver = false;     // a program of the kernel's side: its functions read and write ports
    std::set<Va> slots;      // the import address table's (with_import_slots)
    std::set<Va> pointers;   // the variables among the code that hold an address, where something names them
};
Kept addresses_kept(const pe::Image& image, std::span<const CodeSection> sections) {
    const Va base = static_cast<Va>(image.header().image_base);
    const auto word = [&](Va at) -> std::optional<Va> {
        if (const CodeSection* s = section_holding(sections, at)) {
            if (at + 4 > s->end()) return std::nullopt;
            const std::uint8_t* p = s->data.data() + (at - s->va);
            return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<Va>(p[3]) << 24);
        }
        const auto p = image.read_rva(at - base, 4);
        if (!p || p->size() < 4) return std::nullopt;
        return static_cast<Va>((*p)[0] | ((*p)[1] << 8) | ((*p)[2] << 16) | (static_cast<Va>((*p)[3]) << 24));
    };
    const auto byte_at = [&](Va at) {
        const CodeSection* s = section_holding(sections, at);
        return s != nullptr ? s->data[at - s->va] : std::uint8_t{0};
    };
    std::vector<Va> places;
    for (const std::uint64_t rva : address_words(image)) places.push_back(base + static_cast<Va>(rva));
    std::ranges::sort(places);
    std::set<Va> jumps;   // the tables `jmp [reg*4 + table]` reads, or `shl reg, 2 / jmp [reg + table]` (Visual C++ 2.x: WSOCK32's)
    for (const Va at : places)
        if (const CodeSection* s = section_holding(sections, at); s != nullptr && at >= s->va + 3 &&
                                                                  ((byte_at(at - 3) == 0xFF && byte_at(at - 2) == 0x24 && (byte_at(at - 1) & 0xC7) == 0x85) ||
                                                                   (byte_at(at - 2) == 0xFF && (byte_at(at - 1) & 0xF8) == 0xA0 && (byte_at(at - 1) & 7) != 4)))
            if (const auto table = word(at)) jumps.insert(*table);
    // (a table the code names for something else than a jump ends the jump table right before it: OLEAUT32 has the methods of its classes there)
    std::set<Va> named;
    for (const Va at : places)
        if (section_holding(sections, at) != nullptr)
            if (const auto table = word(at); table && !jumps.contains(*table) && std::ranges::binary_search(places, *table)) named.insert(*table);
    const auto a_jump_table = [&](Va at) {   // (its first cases may not be there: the table's address is then some words before it)
        const auto j = jumps.upper_bound(at);
        return j != jumps.begin() && at - *std::prev(j) <= 32;
    };
    const auto handler = [&](std::optional<Va> at) { return at && section_holding(sections, *at) != nullptr && byte_at(*at) == 0x8B && byte_at(*at + 1) == 0x65; };
    const auto outer = [](std::optional<Va> w) { return w && (*w == 0xFFFFFFFF || *w < 64); };
    std::set<Va> out, read, pointers;
    const auto reads_it = [&](Va at) {   // (`mov r8, [reg + table]`, `movzx`, `movsx`; not where the byte before is as well `mov reg, number`)
        const std::uint8_t modrm = byte_at(at - 1);
        if ((modrm & 0xC0) != 0x80 || (modrm & 7) == 4 || modrm >= 0xB8) return false;
        const std::uint8_t op = byte_at(at - 2);
        return op == 0x8A || (byte_at(at - 3) == 0x0F && (op == 0xB6 || op == 0xB7 || op == 0xBE || op == 0xBF));
    };
    // ... and `[reg*n + table]` with no other register: `mov cx, [eax*4 + table]`, `test byte [eax*4 + table + 3], 1` (XCOPY32's messages, four bytes each, at the
    // front of its code). Not a jump or a call through it.
    const auto reads_scaled = [&](Va at) {
        if ((byte_at(at - 1) & 7) != 5 || (byte_at(at - 1) & 0x38) == 0x20 || (byte_at(at - 2) & 0xC7) != 0x04) return false;
        const std::uint8_t op = byte_at(at - 3);
        if (byte_at(at - 4) == 0x0F && (op == 0xB6 || op == 0xB7 || op == 0xBE || op == 0xBF)) return true;
        return (op >= 0x88 && op <= 0x8B) || op == 0xF6 || op == 0xF7 || (op >= 0x80 && op <= 0x83) || op == 0xC6 || op == 0xC7 || (op < 0x40 && (op & 7) < 4);
    };
    // `push <behind it> / <the code of a __finally> / ret`: code made small goes into it that way, and what it gives back to is the function's own.
    // (88 functions of Windows NT 4's file systems and kernel lost their ends, which had no frame by themselves: FASTFAT's FatCheckFileAccess.)
    std::set<Va> behind;
    for (const Va at : places)
        if (section_holding(sections, at) == nullptr && word(at - 4) == Va{0} && outer(word(at - 8)))
            if (const auto final = word(at); final && section_holding(sections, *final) != nullptr && byte_at(*final - 5) == 0x68)
                if (const auto back = word(*final - 4); back && std::ranges::binary_search(places, *final - 4)) behind.insert(*back);
    bool in_jumps = false;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const Va at = places[i];
        const bool follows = i > 0 && at - places[i - 1] == 4;
        const bool overlaps = (i > 0 && at - places[i - 1] < 4) || (i + 1 < places.size() && places[i + 1] - at < 4);
        const bool in_code = section_holding(sections, at) != nullptr;
        in_jumps = in_code && (jumps.contains(at) || (!named.contains(at) && (follows ? in_jumps : a_jump_table(at))));
        if (in_jumps || overlaps) continue;
        const auto target = word(at);
        if (!target || section_holding(sections, *target) == nullptr) continue;
        if (in_code && (reads_it(at) || reads_scaled(at))) {
            read.insert(*target);
            continue;
        }
        if (std::ranges::binary_search(places, *target)) {   // (a pointer kept there: the ones a thunk calls through)
            pointers.insert(*target);
            continue;
        }
        if (!in_code) {
            if (handler(target)) continue;
            if (handler(word(at + 4)) && outer(word(at - 4))) continue;
            if (word(at - 4) == Va{0} && word(at - 8) == Va{0xFFFFFFFF}) continue;
        }
        // (what a C++ function's frame gives, pushed before `mov eax, fs:[0]`: `mov eax, its facts / jmp the runtime` -- newer compilers check the frame's
        // cookies first)
        const auto frame_handler = [&](Va start) {
            if (byte_at(start) == 0xB8 && byte_at(start + 5) == 0xE9) return true;
            if (!in_code || byte_at(at - 1) != 0x68 || byte_at(at + 4) != 0x64 || byte_at(at + 5) != 0xA1) return false;
            for (Va k = start; k < start + 48; ++k)
                if (byte_at(k) == 0xB8 && byte_at(k + 5) == 0xE9) return true;
            return false;
        };
        if (frame_handler(*target)) continue;
        out.insert(*target);
    }
    for (const Va table : read) out.erase(table);
    for (const Va back : behind) out.erase(back);
    return {std::move(out), std::move(places), std::move(read), image.optional_header().subsystem == 1, std::move(pointers)};
}

// Whether a short text lies at `at`: three printable characters or more and a zero, or an empty one before another. `QSUVWh` and a zero is a function
// that saves its registers and pushes a number.
bool short_text(std::span<const std::uint8_t> data, std::size_t at) {
    const auto b = [&](std::size_t k) { return at + k < data.size() ? data[at + k] : std::uint8_t{0xFF}; };
    if (b(0) == 0 && b(1) == 0) return true;
    std::size_t run = 0, pushes = 0;
    while (b(run) >= 0x20 && b(run) < 0x7F) ++run;
    while (pushes < run && b(pushes) >= 0x50 && b(pushes) <= 0x57) ++pushes;
    const bool saves = pushes >= 2 && pushes < run && (b(pushes) == 0x68 || b(pushes) == 0x6A);
    if (run >= 3 && b(run) == 0 && !saves) return true;
    std::size_t wide = 0;   // (three or more 16-bit characters: SHDOCVW's "AlignLeft")
    while (b(2 * wide) >= 0x20 && b(2 * wide) < 0x7F && b(2 * wide + 1) == 0) ++wide;
    return wide >= 3 && b(2 * wide) == 0 && b(2 * wide + 1) == 0;
}

// Whether the place `word` bytes behind `at` is one of the printable characters there, before the zero that ends them.
bool inside_a_text(std::span<const std::uint8_t> data, std::size_t at, std::size_t word) {
    std::size_t run = 0;
    while (at + run < data.size() && data[at + run] >= 0x20 && data[at + run] < 0x7F) ++run;
    return word < run;
}

// Whether an identifier of COM's lies at `at`: one of Microsoft's own ({000214E4-0000-0000-C000-000000000046}), or one made from the clock in 1994 to 1998
// ({..-..-11CF-A7EB-..}), or before that on one of Microsoft's own machines ({9BFBBC02-EFF1-101A-84ED-00AA00341D07}) or one of Digital's
// ({1CF2B120-547D-101B-8E65-08002B2BD119}: OLEAUT32's).
bool identifier(std::span<const std::uint8_t> data, std::size_t at) {
    if (data.size() < 16 || at > data.size() - 16) return false;
    const std::span<const std::uint8_t> b = data.subspan(at, 16);
    static constexpr std::array<std::uint8_t, 12> own{0, 0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46};
    return std::ranges::equal(b.subspan(4), own) || (b[7] == 0x11 && b[6] >= 0xCD && b[6] <= 0xD2 && (b[8] & 0xC0) == 0x80) ||
           ((b[7] & 0xF0) == 0x10 && (b[8] & 0xC0) == 0x80 && ((b[10] == 0 && b[11] == 0xAA && b[12] == 0) || (b[10] == 0x08 && b[11] == 0 && b[12] == 0x2B)));
}

// The register a name of it belongs to, among those a function keeps for its caller: 0 ebx, 1 esi, 2 edi, 3 ebp; -1 for the others.
int kept_register(std::string_view name) {
    if (name == "ebx" || name == "bx" || name == "bl" || name == "bh") return 0;
    if (name == "esi" || name == "si") return 1;
    if (name == "edi" || name == "di") return 2;
    if (name == "ebp" || name == "bp") return 3;
    return -1;
}

// Whether an identifier or a table read as instructions lies at `at` (SHELL32 pushes the addresses of the ones it has beside its code): one of the first six
// is none a compiler writes, or there is none. `driver`: what a driver calls, which may begin with `in al, dx` (ETH16I.SYS).
bool reads_as_data(Decoder& decoder, std::span<const std::uint8_t> data, std::size_t at, bool driver = false) {
    static const std::set<std::string_view> odd{"in",  "out", "insb", "insd", "outsb", "outsd", "hlt",  "arpl", "bound", "into", "aaa",  "aas",  "daa",
                                                "das", "aam", "aad",  "salc", "ljmp",  "lcall", "popal", "pushal", "int1", "les", "xlatb", "cmc"};
    if (identifier(data, at)) return true;
    const std::uint8_t* p = data.data() + at;
    std::size_t left = data.size() - at;
    std::uint64_t address = at;
    bool pushed = false, alone = false, all_saved = false;
    for (int n = 0; n < 6; ++n) {
        const std::uint8_t* const here = p;
        const cs_insn* ins = decoder.next(p, left, address);
        if (ins == nullptr) return true;
        const std::string_view m = ins->mnemonic, ops = ins->op_str;
        if ((here[0] == 0xE8 || here[0] == 0xE9) && here[4] != 0 && here[4] != 0xFF) return true;   // (to a place 16 MB away: REGEDIT's rows of numbers from 03E9h)
        if (n == 0 && m == "pushal" && left > 0 && p[0] == 0x8B) {   // (written by hand: `pushad / mov eax, [esp+20h]`, MSJAVA's)
            all_saved = pushed = true;
            continue;
        }
        const bool port = driver && (m == "in" || m == "out");
        if ((odd.contains(m) && !port && !(all_saved && m == "popal")) || (here[0] == 0 && p - here >= 2 && here[1] == 0)) return true;
        if (m == "pop" && !pushed && (ops == "ds" || ops == "es" || ops == "ss")) return true;
        if (m == "push") pushed = true;
        // (an identifier may begin with the byte of a `ret`, HLINK's 79EAC9C3: a function of nothing else has another behind it, or padding)
        if (m == "ret" && n == 0 && left > 1 && p[0] != 0 && p[0] != 0xCC && p[0] != 0x90) {
            alone = true;
            continue;
        }
        if (m == "ret" || m == "jmp" || (alone && left > 0 && p[0] == 0)) return false;
    }
    return false;
}

// Whether what reads as a short text is code that begins by pushing a number: `push 5236h / mov eax, [window]` is "h6R" and a zero (CDPLAYER's timer). Its
// instructions go on to the first address that the loader changes, `word` bytes behind `at`, and one of them has it in it.
bool pushes_a_number(Decoder& decoder, std::span<const std::uint8_t> data, std::size_t at, std::size_t word) {
    std::size_t push = at;
    while (push < data.size() && data[push] >= 0x50 && data[push] < 0x58) ++push;
    if (word > 64 || push + 5 > data.size() || data[push] != 0x68 || data[push + 3] != 0 || data[push + 4] != 0) return false;
    const std::uint8_t* p = data.data() + at;
    std::size_t left = data.size() - at;
    std::uint64_t address = 0;
    while (left > 0) {
        const cs_insn* ins = decoder.next(p, left, address);
        if (ins == nullptr) return false;
        if (address >= word + 4) return ins->address < word;
        const std::string_view m = ins->mnemonic;
        if (address > word || m == "ret" || m == "jmp") return false;
    }
    return false;
}

// Whether a function may begin at `at`: no text, a way out of it (a return or a jump) with no byte before it that is no instruction, and nothing done with a
// register it keeps for its caller before it has one of its own there: a `case` or a handler goes on with the registers of the function it is in.
// `word`: how far behind `at` the first address is that the loader changes. (`push esi / push 1002838h` reads as "Vh8(" and a zero, but no text has such an
// address in it: 3DTEXT's cleaning up at its end.)
bool begins_a_function(Decoder& decoder, std::span<const std::uint8_t> data, std::size_t at, std::size_t word = std::string_view::npos,
                       bool driver = false) {
    constexpr std::size_t kInstructions = 400;
    if ((short_text(data, at) && !inside_a_text(data, at, word) && !pushes_a_number(decoder, data, at, word)) || identifier(data, at)) return false;
    const auto starts_with = [&](std::initializer_list<std::uint8_t> bytes, std::size_t skip = 0) {
        return at + skip + bytes.size() <= data.size() && std::equal(bytes.begin(), bytes.end(), data.begin() + static_cast<std::ptrdiff_t>(at + skip));
    };
    if (starts_with({0xE8}) && (starts_with({0x66, 0xCB}, 13) || starts_with({0x66, 0xCB}, 10))) return true;   // (what 16-bit code calls: `call / call [ebp-4] / call / retfw`, OLECLI32's)
    const std::uint8_t* p = data.data() + at;
    std::size_t left = data.size() - at;
    std::uint64_t address = at;
    std::array<bool, 4> own{}, saved{};
    // (`mov eax, its facts / call the runtime` builds a C++ function's frame; `fld st / fabs / fld [infinity]`, reached through a table, is the runtime's pow going on
    // in the frame of its caller; one that saves every register may use them all)
    if (word == 1 && starts_with({0xB8}) && starts_with({0xE8}, 5)) own[3] = saved[3] = true;
    if (starts_with({0x60}) || (word == 6 && starts_with({0xD9, 0xC0, 0xD9, 0xE1, 0xDB, 0x2D}))) own.fill(true);
    bool after_push = false;
    for (std::size_t n = 0; n < kInstructions; ++n) {
        const cs_insn* ins = decoder.next(p, left, address);
        if (ins == nullptr) return false;
        const std::string_view m = ins->mnemonic, ops = ins->op_str;
        if (m == "ret") return true;
        if (!driver && (m == "in" || m == "out" || m == "insb" || m == "insd" || m == "outsb" || m == "outsd" || m == "hlt")) return false;
        if (m == "arpl" || m == "bound" || m == "into" ||
            m == "retf" || m == "aaa" || m == "aas" || m == "daa" || m == "das" || m == "aam" || m == "aad" || m == "iretd" || m == "salc")
            return false;
        const std::size_t comma = ops.find(',');
        const std::string_view first = ops.substr(0, comma);
        const int target = kept_register(first);
        const bool popped = m == "pop";
        if (m == "leave" && !own[3]) return false;
        if (m == "push" && target >= 0) saved[static_cast<std::size_t>(target)] = true;
        else if (popped && target >= 0) {
            if (!saved[static_cast<std::size_t>(target)] && !after_push) return false;   // (`push 1 / pop esi` gives it a number)
            own[static_cast<std::size_t>(target)] = true;
        } else {
            const std::string_view rest = comma == std::string_view::npos ? std::string_view{} : ops.substr(comma + 1);
            // (`sbb esi, esi` is 0 or -1 by the carry, `or esi, -1` is -1: whatever was in it is gone)
            const bool all_ones = m == "or" && target >= 0 && (rest == " 0xffffffff" || rest == " -1");
            const bool cleared = all_ones || (m == "xor" || m == "sub" || m == "sbb") && target >= 0 && rest.find(first) != std::string_view::npos && rest.find('[') == std::string_view::npos;
            const bool written = cleared || m == "mov" || m == "lea" || m == "movzx" || m == "movsx";
            const std::string_view read = cleared ? std::string_view{} : written && target >= 0 ? rest : ops;
            for (std::size_t i = 0; i < read.size();) {
                if (std::isalpha(static_cast<unsigned char>(read[i])) == 0) {
                    ++i;
                    continue;
                }
                std::size_t end = i;
                while (end < read.size() && std::isalnum(static_cast<unsigned char>(read[end])) != 0) ++end;
                if (const int r = kept_register(read.substr(i, end - i)); r >= 0 && !own[static_cast<std::size_t>(r)]) return false;
                i = end;
            }
            if (written && target >= 0) own[static_cast<std::size_t>(target)] = true;
        }
        if (m == "jmp") return true;
        after_push = m == "push";
    }
    return starts_with({0x55, 0x8B, 0xEC});   // (that many instructions without a way out: one that makes a frame is a long function, MSHTML's 790)
}

// KERNEL32 looks at what a program hands over before the function itself does, in assembly: `push handler / push fs:[edx] / mov fs:[edx], esp`, a read of
// each place, `pop fs:[edx] / add esp, n / pop edi / jmp function`. -> the function, where the instruction at `at` is that `pop`.
std::optional<Va> checked_function(const CodeSection& s, std::size_t at) {
    static constexpr std::array<std::uint8_t, 5> kTakenOff = {0x64, 0x8F, 0x02, 0x83, 0xC4};   // pop fs:[edx]; add esp, n
    const std::span<const std::uint8_t> d = s.data;
    if (at + kTakenOff.size() > d.size() || !std::ranges::equal(d.subspan(at, kTakenOff.size()), kTakenOff)) return std::nullopt;
    std::size_t k = at + kTakenOff.size() + 1;
    while (k < d.size() && d[k] >= 0x58 && d[k] <= 0x5F) ++k;   // pop register
    if (k + 5 > d.size()) return std::nullopt;
    if (d[k] == 0xEB) return s.va + static_cast<Va>(k + 2) + static_cast<Va>(static_cast<std::int32_t>(static_cast<std::int8_t>(d[k + 1])));
    if (d[k] != 0xE9) return std::nullopt;
    return s.va + static_cast<Va>(k + 5) + (d[k + 1] | (d[k + 2] << 8) | (d[k + 3] << 16) | (static_cast<Va>(d[k + 4]) << 24));
}

// The linear sweep, the function starts (exports, the entry point, direct-call targets in code, standard prologues) and
// the extents start-to-next-start. `detail`: read call targets from Capstone's operand detail (and keep the lists of
// decoded addresses and call targets); without it only the functions are wanted and the target is read off the operand text.
Carved carve_sections(std::span<const CodeSection> sections, const std::map<Va, std::string>& exports,
                      std::optional<Va> entry, bool detail, const Kept& kept, const std::set<Va>& also = {}) {
    Decoder decoder(detail);
    std::unordered_set<Va> decoded, called, constants, checked, continued;

    // The end of a `catch`: `mov eax, place / ret` tells the runtime where its function goes on, with the frame it has. (A function of nothing else, behind
    // padding or another's end, gives back a function's address -- unless the place is right behind it. One that makes a frame is a function.)
    const auto goes_on_at = [&](const CodeSection& s, const cs_insn& ins) -> std::optional<Va> {
        const std::size_t here = static_cast<std::size_t>(ins.address - s.va);
        if (ins.size != 5 || s.data[here] != 0xB8 || here + 5 >= s.data.size() || s.data[here + 5] != 0xC3) return std::nullopt;
        const Va place = s.data[here + 1] | (s.data[here + 2] << 8) | (s.data[here + 3] << 16) | (static_cast<Va>(s.data[here + 4]) << 24);
        const CodeSection* const there = section_holding(sections, place);
        if (there == nullptr || there->data[place - there->va] == 0x55) return std::nullopt;
        const std::uint8_t ahead = here > 0 ? s.data[here - 1] : std::uint8_t{0xCC};
        const bool alone = ahead == 0xC3 || ahead == 0xCC || ahead == 0x90;
        return !alone || place == static_cast<Va>(ins.address) + 6 ? std::optional<Va>(place) : std::nullopt;
    };
    // The sweep: every section from its start; a byte that does not decode is stepped over.
    for (const CodeSection& s : sections) {
        const std::uint8_t* p = s.data.data();
        std::size_t left = s.data.size();
        std::uint64_t address = s.va;
        while (left > 0) {
            const cs_insn* ins = decoder.next(p, left, address);
            if (ins == nullptr) {
                ++p;
                --left;
                ++address;
                continue;
            }
            decoded.insert(static_cast<Va>(ins->address));
            if (const auto behind = checked_function(s, static_cast<std::size_t>(ins->address - s.va))) checked.insert(*behind);
            if (const auto place = goes_on_at(s, *ins)) continued.insert(*place);
            if (auto t = call_target_of(*ins, detail)) called.insert(*t);
            else if (auto k = constant_of(*ins)) {
                // (not the handler a frame installs: `push -1 / push handler / mov eax, fs:[0]` -- it is the function's own)
                const std::size_t here = static_cast<std::size_t>(ins->address - s.va);
                const bool frame = (here >= 2 && s.data[here - 2] == 0x6A && (s.data[here - 1] == 0xFF || s.data[here - 1] == 0xFE)) ||
                                   (here + ins->size + 1 < s.data.size() && s.data[here + ins->size] == 0x64 && s.data[here + ins->size + 1] == 0xA1);
                if (!frame) constants.insert(*k);
            }
        }
    }

    std::set<Va> starts;
    for (const auto& [va, name] : exports) {
        const CodeSection* const sec = section_holding(sections, va);
        if (sec == nullptr || !identifier(sec->data, va - sec->va)) starts.insert(va);   // (AVIFIL32 exports IID_IAVIFile from among its code)
    }
    if (entry) starts.insert(*entry);
    for (Va a : also)   // (OLEAUT32's symbols name an identifier among its code)
        if (const CodeSection* const sec = section_holding(sections, a); sec != nullptr && !identifier(sec->data, a - sec->va)) starts.insert(a);
    for (Va t : called)
        if (section_holding(sections, t) != nullptr) starts.insert(t);
    for (Va t : checked)
        if (section_holding(sections, t) != nullptr && decoded.contains(t)) starts.insert(t);
    // a code address the code pushes as a constant, at an instruction just after one that ends a function: a function no call reaches,
    // whose address is handed on (a constructor for the runtime's array loops). A return address kept as a number follows a call.
    const auto first_word = [&](Va k) {
        const auto word = std::ranges::upper_bound(kept.words, k);
        return word != kept.words.end() ? static_cast<std::size_t>(*word - k) : std::string_view::npos;
    };
    for (Va k : constants) {
        const CodeSection* sec = section_holding(sections, k);
        if (sec == nullptr || !decoded.contains(k) || k < sec->va + 3 || reads_as_text(sec->data, k - sec->va)) continue;
        const std::uint8_t* d = sec->data.data() + (k - sec->va);
        if ((short_text(sec->data, k - sec->va) && !inside_a_text(sec->data, k - sec->va, first_word(k)) && !pushes_a_number(decoder, sec->data, k - sec->va, first_word(k))) || reads_as_data(decoder, sec->data, k - sec->va)) continue;   // (TASKMAN gives a window an empty name so, EXPLORER a command "open")
        // (`push <address>` in front of the code of a `__finally`, whose `ret` goes there: the function goes on with its own frame, `mov eax, [ebp-20h]`)
        if ((d[0] == 0x8B || d[0] == 0x83 || d[0] == 0xC7 || d[0] == 0xFF) && k + 1 < sec->va + sec->data.size() && ((d[1] & 0xC7) == 0x45 || (d[1] & 0xC7) == 0x85)) continue;
        // (the instruction before it ends a function: ret, ret n, int3, or a jump that does not come back -- a jmp to a tail)
        const bool ends = (decoded.contains(k - 1) && (d[-1] == 0xC3 || d[-1] == 0xCC)) || (decoded.contains(k - 3) && d[-3] == 0xC2) ||
                          (k >= sec->va + 5 && decoded.contains(k - 5) && d[-5] == 0xE9) || (decoded.contains(k - 2) && d[-2] == 0xEB);
        if (ends) starts.insert(k);
    }
    // ... and one it keeps in some other way (`mov [window.proc], address`, a table of the data): COMCTL32 gives a sort its comparison so. The function before
    // it ended there, padding or a table or not. Its code need not lie on the sweep's own listing, which a text before it may have led astray: it is
    // followed below. (The last line but one of `ends`: after `jmp eax`, `jmp [eax+8]`, `jmp [slot]`.)
    // (or right behind the case numbers of its last `switch`, which fill the place up to it: JOY.CPL's window procedure)
    const auto behind_a_table = [&](const CodeSection& sec, Va k) {
        constexpr Va kLongest = 0x200;
        constexpr std::uint8_t kCases = 0x40;
        const auto after = kept.read.lower_bound(k);
        if (after == kept.read.begin() || k - *std::prev(after) > kLongest || *std::prev(after) < sec.va) return false;
        for (Va a = *std::prev(after); a < k; ++a)
            if (sec.data[a - sec.va] >= kCases) return false;
        return true;
    };
    // (or a method of a class with several bases begins there: the one of another base, `sub dword [esp+4], 4` or `sub ecx, 8`, makes its object the whole one and runs
    // on into it -- OLE32's AddRef and Release. Or an identifier the code compares with lies before it: OLEAUT32, DIGSIG.)
    const auto behind_a_change_of_base = [](const CodeSection& sec, std::size_t at) {
        const auto has = [&](std::size_t back, std::initializer_list<std::uint8_t> bytes) { return back <= at && std::equal(bytes.begin(), bytes.end(), sec.data.begin() + static_cast<std::ptrdiff_t>(at - back)); };
        return has(5, {0x83, 0x6C, 0x24, 0x04}) || has(8, {0x81, 0x6C, 0x24, 0x04}) || has(3, {0x83, 0xE9}) || has(6, {0x81, 0xE9}) || (at >= 16 && identifier(sec.data, at - 16));
    };
    const auto ended_before = [&](const CodeSection& sec, Va k) {
        const std::size_t at = k - sec.va;
        const auto b = [&](std::size_t back) { return back <= at ? sec.data[at - back] : std::uint8_t{0}; };
        const Va before = b(4) | (b(3) << 8) | (b(2) << 16) | (static_cast<Va>(b(1)) << 24);
        return b(1) == 0xC3 || b(1) == 0xCC || b(1) == 0x90 || b(1) == 0 || (b(2) == 0x66 && b(1) == 0xCB) || (b(5) == 0xE9 && decoded.contains(k - 5)) || (b(2) == 0xEB && decoded.contains(k - 2)) ||
               (b(2) == 0x8B && (b(1) == 0xC0 || b(1) == 0xFF || b(1) == 0xC9)) ||
               (b(2) == 0xFF && ((b(1) & 0xF8) == 0xE0 || (b(1) & 0xF8) == 0x20)) || (b(3) == 0xFF && (b(2) & 0xF8) == 0x60) || (b(6) == 0xFF && (b(5) == 0x25 || (b(5) & 0xF8) == 0xA0)) || section_holding(sections, before) != nullptr ||
               kept.pointers.contains(k - 4) ||   // (a variable of its own between two functions: where a class of OLEAUT32's finds its texts)
               behind_a_change_of_base(sec, at) || behind_a_table(sec, k);
    };
    std::set<Va> followed;
    for (Va k : kept.addresses) {
        const CodeSection* sec = section_holding(sections, k);
        if (sec == nullptr || starts.contains(k) || continued.contains(k)) continue;
        const std::size_t at = k - sec->va;
        if (!ended_before(*sec, k) || reads_as_data(decoder, sec->data, at) || !begins_a_function(decoder, sec->data, at, first_word(k), kept.driver)) continue;
        starts.insert(k);
        followed.insert(k);
    }
    // (Visual C++ 2 reads the chain of handlers before it makes the frame of a function with a `__try`: `mov eax, fs:[0] / push ebp / mov ebp, esp` begins there)
    static constexpr std::array<std::uint8_t, 6> kReadsChain = {0x64, 0xA1, 0, 0, 0, 0};
    // (Visual C++ 4 puts one instruction of the function before the frame, where the processor runs the two side by side: `cmp [variable], 0 / push ebp /
    // mov ebp, esp / push esi / jne`. The frame alone would test a flag that nothing set -- SPOOLSS's AddPortEx. -> its size, 0 for none: one that reads
    // or tests a variable or an argument, behind the end of another function or where a function is known to begin; not where the frame itself is entered.)
    const auto before_the_frame = [&](const CodeSection& s, std::size_t frame) -> std::size_t {
        const Va at = s.va + static_cast<Va>(frame);
        if (called.contains(at) || exports.contains(at) || also.contains(at) || kept.addresses.contains(at) || (entry && at == *entry)) return 0;
        const auto fits = [&](std::initializer_list<int> bytes, std::size_t size, std::size_t address) {   // (-1: any byte; `address`: where it holds one, 0 for none)
            if (frame < size) return false;
            const std::uint8_t* d = s.data.data() + (frame - size);
            if (!std::ranges::equal(bytes, std::span(d, bytes.size()), [](int want, std::uint8_t has) { return want < 0 || want == has; })) return false;
            const Va start = at - static_cast<Va>(size);
            if (address != 0 && !kept.words.empty() && !std::ranges::binary_search(kept.words, start + static_cast<Va>(address))) return false;
            return decoded.contains(start) && (starts.contains(start) || ended_before(s, start));
        };
        if (fits({0x83, 0x3D}, 7, 2) || fits({0x80, 0x3D}, 7, 2) || fits({0xF6, 0x05}, 7, 2)) return 7;   // cmp dword [v], n; cmp byte [v], n; test byte [v], n
        if (fits({0x66, 0x83, 0x3D}, 8, 3)) return 8;                                                     // cmp word [v], n
        if (fits({0x81, 0x3D}, 10, 2) || fits({0xF7, 0x05}, 10, 2)) return 10;                            // cmp dword [v], number; test dword [v], number
        if (fits({0x66, 0x81, 0x3D}, 9, 3)) return 9;                                                     // cmp word [v], number
        if (fits({0x66, 0xA1}, 6, 2)) return 6;                                                           // mov ax, [v]
        if (fits({0x0F, 0xB7, 0x05}, 7, 3) || fits({0x0F, 0xB6, 0x05}, 7, 3)) return 7;                   // movzx eax, [v]
        if (fits({0x0F, 0xB7, 0x44, 0x24}, 5, 0) || fits({0x0F, 0xB6, 0x44, 0x24}, 5, 0)) return 5;       // movzx eax, [argument]
        if (fits({0x83, 0x79}, 4, 0) || fits({0xF6, 0x41}, 4, 0)) return 4;                               // cmp dword [ecx+n], n; test byte [ecx+n], n
        if (fits({0x66, 0x83, 0x79}, 5, 0)) return 5;                                                     // cmp word [ecx+n], n
        return 0;
    };
    for (const CodeSection& s : sections) {
        const std::size_t n = s.data.size();
        const std::uint8_t* d = s.data.data();
        for (std::size_t i = 0; i + 4 < n; ++i) {   // a prologue starts at an index with four bytes behind it
            if (d[i] == 0x55 && d[i + 1] == 0x8b && d[i + 2] == 0xec) {
                const bool behind = i >= kReadsChain.size() && std::equal(kReadsChain.begin(), kReadsChain.end(), d + (i - kReadsChain.size())) &&
                                    decoded.contains(s.va + static_cast<Va>(i - kReadsChain.size()));
                starts.insert(s.va + static_cast<Va>(behind ? i - kReadsChain.size() : i - before_the_frame(s, i)));
            }
            else if (d[i] == 0x8b && d[i + 1] == 0xff && d[i + 2] == 0x55 && d[i + 3] == 0x8b && d[i + 4] == 0xec)
                starts.insert(s.va + static_cast<Va>(i));
        }
    }

    // (a call of a place inside an instruction, which a table read as instructions makes: a function only if it begins as one)
    for (Va t : called) {
        const CodeSection* sec = section_holding(sections, t);
        if (sec == nullptr || decoded.contains(t) || exports.contains(t) || also.contains(t) || followed.contains(t) || (entry && t == *entry)) continue;
        if (reads_as_data(decoder, sec->data, t - sec->va, kept.driver) || !begins_a_function(decoder, sec->data, t - sec->va, std::string_view::npos, kept.driver)) starts.erase(t);
    }
    // (a table of pointers whose address the code pushes: GDI32 gives its thunks one; nor does one begin inside such a word, where a call that a table read as
    // instructions makes may go: EXPLORER's 421456, in a class's table)
    const auto in_a_word = [&](Va at) {
        const auto after = std::ranges::upper_bound(kept.words, at);
        return after != kept.words.begin() && at - *std::prev(after) < 4;
    };
    std::erase_if(starts, in_a_word);

    // A start the sweep did not decode (it began inside another instruction): decode from it until the sweep's listing.
    // Only a start something vouches for -- an export, the entry point, a call target -- is followed; a prologue is not.
    Decoder decoder_ahead(false);
    std::vector<Va> pending;
    for (Va s : starts)
        if (!decoded.contains(s)) pending.push_back(s);
    for (std::size_t next = 0; next < pending.size(); ++next) {
        const Va start = pending[next];
        if (!(exports.contains(start) || called.contains(start) || also.contains(start) || followed.contains(start) || (entry && start == *entry))) continue;
        const CodeSection* sec = section_holding(sections, start);
        if (sec == nullptr) continue;
        const std::size_t off = start - sec->va;
        const std::uint8_t* p = sec->data.data() + off;
        std::size_t left = sec->data.size() - off;
        std::uint64_t address = start;
        while (left > 0) {
            const cs_insn* ins = decoder.next(p, left, address);
            if (ins == nullptr) break;
            const Va at = static_cast<Va>(ins->address);
            if (decoded.contains(at) && at != start) break;
            if (auto t = call_target_of(*ins, detail)) {
                if (detail) called.insert(*t);
                // (a function only such code calls: a table before it had led the sweep astray, NAC's 7D5357A0)
                const CodeSection* const holds = section_holding(sections, *t);
                if (holds != nullptr && !starts.contains(*t) && !in_a_word(*t) && !reads_as_data(decoder_ahead, holds->data, *t - holds->va, kept.driver) &&
                    begins_a_function(decoder_ahead, holds->data, *t - holds->va, std::string_view::npos, kept.driver)) {
                    starts.insert(*t);
                    followed.insert(*t);
                    if (!decoded.contains(*t)) pending.push_back(*t);
                }
            }
            decoded.insert(at);
        }
    }

    Carved out;
    std::vector<Va> order;
    for (Va s : starts)
        if (decoded.contains(s) && !kept.slots.contains(s)) order.push_back(s);
    if (detail) {
        out.addresses.assign(decoded.begin(), decoded.end());
        std::ranges::sort(out.addresses);
        out.targets.assign(called.begin(), called.end());
        std::ranges::sort(out.targets);
    }
    for (std::size_t i = 0; i < order.size(); ++i) {
        const CodeSection* s = section_holding(sections, order[i]);
        Va end = s->end();
        if (i + 1 < order.size() && order[i + 1] < end) end = order[i + 1];
        Function f;
        f.start = order[i];
        f.end = end;
        if (auto it = exports.find(order[i]); it != exports.end()) f.name = it->second;
        out.functions.push_back(std::move(f));
    }
    return out;
}

// (the import address table can lie in the code: OPENGL32's 7D281030 is DCIBeginAccess' slot, and holds the address the file was bound to. No function begins there)
std::set<Va> import_slots(const pe::Image& image) {
    std::set<Va> out;
    for (const pe::Import& i : image.imports())
        if (i.slot_va <= 0xFFFFFFFFull) out.insert(static_cast<Va>(i.slot_va));
    return out;
}

Kept with_import_slots(Kept kept, const pe::Image& image) {
    kept.slots = import_slots(image);
    return kept;
}

std::vector<CodeSection> code_sections_of(const pe::Image& image) {
    std::vector<CodeSection> out;
    for (const auto& c : image.code_sections()) {
        CodeSection s;
        s.va = to_va(c.va, "section address");
        s.data = image.section_data(*c.section);
        to_va(c.va + s.data.size(), "section end");
        s.name = c.section->name;
        out.push_back(std::move(s));
    }
    return out;
}

std::map<Va, std::string> exports_of(const pe::Image& image) {
    std::map<Va, std::string> out;
    for (const pe::Export& e : image.exports()) {
        const Va va = to_va(image.header().image_base + e.rva, "export address");
        out[va] = (e.name && !e.name->empty()) ? *e.name : std::format("Ord{}", e.ordinal);
    }
    return out;
}

void require_pe32(const pe::Image& image) {
    if (image.header().is_plus) throw UnsupportedError(kReader, 0, "a PE32+ image has no 32-bit code to carve");
    to_va(image.header().image_base, "image base");
}

std::optional<Va> entry_of(const pe::Image& image) {
    if (auto e = image.entry_va()) return to_va(*e, "entry point");
    return std::nullopt;
}

}  // namespace

std::optional<Va> Instruction::call_target() const {
    if (mnemonic != "call" || operands.empty() || operands[0].kind != OperandKind::Immediate) return std::nullopt;
    if (operands[0].imm < 0 || operands[0].imm > 0xFFFFFFFFll) return std::nullopt;
    return static_cast<Va>(operands[0].imm);
}

// ---- PeCarve ------------------------------------------------------------------------------------------------------

struct PeCarve::Lazy {
    std::mutex mutex;
    Decoder decoder{true};
    bool refs_done = false;
    std::map<Va, std::vector<Va>> refs;       // function start -> data addresses
    std::map<Va, std::vector<Va>> referrers;  // data address -> function starts
};

PeCarve::PeCarve(PeCarve&&) noexcept = default;
PeCarve& PeCarve::operator=(PeCarve&&) noexcept = default;
PeCarve::~PeCarve() = default;

PeCarve PeCarve::open(const std::filesystem::path& file, const std::set<Va>& also) { return from_image(pe::Image::open(file), also); }

PeCarve PeCarve::from_image(pe::Image image, const std::set<Va>& also) {
    require_pe32(image);
    PeCarve c;
    c.image_ = std::make_unique<pe::Image>(std::move(image));   // sections point into the image's bytes: it stays put
    const pe::Image& img = *c.image_;
    c.image_base_ = to_va(img.header().image_base, "image base");
    c.sections_ = code_sections_of(img);
    for (const pe::Import& i : img.imports()) {
        if (i.slot_va > 0xFFFFFFFFull) continue;
        c.imports_.insert_or_assign(static_cast<Va>(i.slot_va), ImportName{i.dll, i.name});
    }
    c.exports_ = exports_of(img);
    Carved carved = carve_sections(c.sections_, c.exports_, entry_of(img), true, with_import_slots(addresses_kept(img, c.sections_), img), also);
    c.addresses_ = std::move(carved.addresses);
    c.call_targets_ = std::move(carved.targets);
    for (Function& f : carved.functions) {
        const Va start = f.start;
        c.functions_.emplace(start, std::move(f));
    }
    c.lazy_ = std::make_unique<Lazy>();
    return c;
}

const CodeSection* PeCarve::section_of(Va address) const { return section_holding(sections_, address); }

bool PeCarve::has_instruction(Va address) const { return std::ranges::binary_search(addresses_, address); }

namespace {

// The instruction at `address` of a section: Capstone reads at most 15 bytes.
std::optional<Instruction> decode_at(Decoder& decoder, const CodeSection& s, Va address) {
    const std::size_t off = address - s.va;
    const std::uint8_t* p = s.data.data() + off;
    std::size_t left = std::min(kMaxInstructionBytes, s.data.size() - off);
    std::uint64_t at = address;
    const cs_insn* ins = decoder.next(p, left, at);
    if (ins == nullptr) return std::nullopt;
    return make_instruction(*ins);
}

}  // namespace

std::optional<Instruction> PeCarve::instruction_at(Va address) const {
    if (!has_instruction(address)) return std::nullopt;
    const CodeSection* s = section_of(address);
    if (s == nullptr) return std::nullopt;
    std::lock_guard lock(lazy_->mutex);
    return decode_at(lazy_->decoder, *s, address);
}

std::optional<std::string> PeCarve::resolve_call(const Instruction& ins) const {
    if ((ins.mnemonic != "call" && ins.mnemonic != "jmp") || ins.operands.empty()) return std::nullopt;
    const Operand& op = ins.operands[0];
    if (op.kind == OperandKind::Immediate) {
        if (op.imm < 0 || op.imm > 0xFFFFFFFFll) return std::nullopt;
        const Va t = static_cast<Va>(op.imm);
        if (auto it = exports_.find(t); it != exports_.end()) return it->second;
        if (functions_.contains(t) || section_of(t) != nullptr) return std::format("sub_{:x}", t);
        return std::nullopt;
    }
    if (op.kind == OperandKind::Memory && op.base == 0 && op.index == 0) {
        // An absolute [disp] with no base or index is an IAT slot (or a global / loader-connected thunk pointer). Capstone
        // gives the displacement signed, so it is masked to 32 bits before matching the IAT map. A hit is a named import;
        // a miss is an internal indirect (the per-module QT_Thunk pointer) and honestly stays unresolved.
        if (const ImportName* imp = imports_.find(static_cast<Va>(op.disp))) return imp->dll + "!" + imp->name;
    }
    return std::nullopt;
}

std::vector<std::string> PeCarve::calls_in(Va start) const {
    std::vector<std::string> out;
    const auto f = functions_.find(start);
    if (f == functions_.end()) return out;
    for (Va va = start; va < f->second.end;) {
        const std::optional<Instruction> ins = instruction_at(va);
        if (!ins) {
            ++va;
            continue;
        }
        if (auto name = resolve_call(*ins)) out.push_back(std::move(*name));
        va += ins->size;
    }
    return out;
}

std::vector<DisasmLine> PeCarve::disassemble(Va start) const {
    std::vector<DisasmLine> rows;
    const auto f = functions_.find(start);
    if (f == functions_.end()) return rows;
    for (Va va = start; va < f->second.end;) {
        std::optional<Instruction> ins = instruction_at(va);
        if (!ins) {
            ++va;
            continue;
        }
        va += ins->size;
        rows.push_back({ins->address, std::move(ins->mnemonic), std::move(ins->op_str)});
    }
    return rows;
}

bool PeCarve::in_image(std::uint64_t address) const {
    const std::uint64_t base = image_->header().image_base;
    for (const pe::Section& s : image_->sections()) {
        const std::uint64_t lo = base + s.virtual_address;
        if (address >= lo && address < lo + std::max(s.virtual_size, s.raw_size)) return true;
    }
    return false;
}

const std::map<Va, std::vector<Va>>& PeCarve::data_refs() const {
    std::lock_guard lock(lazy_->mutex);
    if (lazy_->refs_done) return lazy_->refs;
    std::map<Va, std::set<Va>> found;
    for (Va addr : addresses_) {
        // the function the instruction lies in: the last start at or before it, if its extent reaches it
        auto it = functions_.upper_bound(addr);
        if (it == functions_.begin()) continue;
        --it;
        const Function& fn = it->second;
        if (addr >= fn.end) continue;
        const CodeSection* sec = section_of(addr);
        if (sec == nullptr) continue;
        const std::optional<Instruction> ins = decode_at(lazy_->decoder, *sec, addr);
        if (!ins) continue;
        const bool branch = ins->mnemonic == "call" || ins->mnemonic == "jmp" || ins->mnemonic.starts_with('j');
        for (const Operand& op : ins->operands) {
            std::optional<Va> target;
            if (op.kind == OperandKind::Immediate) {
                if (branch) continue;
                target = static_cast<Va>(op.imm);
            } else if (op.kind == OperandKind::Memory && op.base == 0 && op.index == 0) {
                const Va candidate = static_cast<Va>(op.disp);
                if (imports_.contains(candidate)) continue;
                target = candidate;
            }
            if (target && in_image(*target)) found[fn.start].insert(*target);
        }
    }
    for (const auto& [fs, vas] : found) {
        lazy_->refs[fs].assign(vas.begin(), vas.end());
        for (Va v : vas) lazy_->referrers[v].push_back(fs);   // `found` iterates functions ascending: each list is sorted
    }
    lazy_->refs_done = true;
    return lazy_->refs;
}

std::vector<Va> PeCarve::xrefs_to(Va address) const {
    data_refs();
    const auto it = lazy_->referrers.find(address);
    return it == lazy_->referrers.end() ? std::vector<Va>() : it->second;
}

std::map<Va, std::vector<std::pair<Va, std::string>>> PeCarve::string_refs(
    const std::unordered_map<Va, std::string>& text_at) const {
    std::map<Va, std::vector<std::pair<Va, std::string>>> out;
    for (const auto& [fs, vas] : data_refs()) {
        std::vector<std::pair<Va, std::string>> hits;
        for (Va v : vas)
            if (auto t = text_at.find(v); t != text_at.end()) hits.emplace_back(v, t->second);
        if (!hits.empty()) out.emplace(fs, std::move(hits));
    }
    return out;
}

// ---- the rest -------------------------------------------------------------------------------------------------------

std::shared_ptr<const PeCarve> CarveCache::get(const std::filesystem::path& file) {
    const std::string key = file.lexically_normal().generic_string();
    {
        std::lock_guard lock(mutex_);
        if (auto it = kept_.find(key); it != kept_.end()) return it->second;
    }
    pe::Image image = pe::Image::open(file);
    const std::set<Va> also = also_ ? also_(image) : std::set<Va>{};
    auto carve = std::make_shared<const PeCarve>(PeCarve::from_image(std::move(image), also));
    std::lock_guard lock(mutex_);
    return kept_.emplace(key, std::move(carve)).first->second;
}

std::vector<Function> function_spans(const pe::Image& image) {
    require_pe32(image);
    const std::vector<CodeSection> sections = code_sections_of(image);
    return carve_sections(sections, exports_of(image), entry_of(image), false, with_import_slots(addresses_kept(image, sections), image)).functions;
}

std::vector<std::uint64_t> address_words(const pe::Image& image, bool by_table) {
    std::vector<std::uint64_t> told = by_table ? image.base_relocs() : std::vector<std::uint64_t>();
    constexpr std::uint64_t kApart = 0x01000000, kSystem = 0xB0000000;
    const std::uint64_t base = image.header().image_base;
    if (!told.empty() || image.header().is_plus || base < kApart || image.sections().empty()) return told;
    std::uint64_t first = image.optional_header().image_size;
    for (const pe::Section& s : image.sections()) first = std::min<std::uint64_t>(first, s.virtual_address);
    const auto word = [](ByteView d, std::size_t at) { return static_cast<Va>(d[at] | (d[at + 1] << 8) | (d[at + 2] << 16) | (static_cast<Va>(d[at + 3]) << 24)); };
    const auto names_a_place = [&](Va v) {
        if (v < base + first || v >= base + image.optional_header().image_size) return false;
        for (const pe::Section& s : image.sections())   // (nothing points at a resource: KERNEL32's BFFCEFF8h is a mask of flags)
            if ((s.name == ".rsrc" || s.name == ".reloc") && v - base >= s.virtual_address && v - base < s.virtual_address + std::max(s.virtual_size, s.raw_size)) return false;
        return true;
    };
    std::set<std::uint64_t> out;
    const auto apart = [&](std::uint64_t rva) {   // (not over a word taken already)
        const auto after = out.lower_bound(rva);
        return (after == out.end() || *after - rva >= 4) && (after == out.begin() || rva - *std::prev(after) >= 4);
    };
    Decoder decoder(true);
    for (const pe::Section& s : image.sections()) {
        const ByteView d = image.section_data(s);
        const auto is_word = [&](std::size_t at) { return at + 4 <= d.size() && names_a_place(word(d, at)); };
        if (s.is_code()) {
            const std::uint8_t* p = d.data();
            std::size_t left = d.size();
            std::uint64_t address = base + s.virtual_address;
            while (left > 0) {
                const std::size_t at = static_cast<std::size_t>(p - d.data());
                const cs_insn* ins = decoder.next(p, left, address);
                if (ins == nullptr) {
                    ++p, --left, ++address;
                    continue;
                }
                const cs_x86_encoding& e = ins->detail->x86.encoding;
                if (e.disp_size == 4 && is_word(at + e.disp_offset)) out.insert(s.virtual_address + at + e.disp_offset);
                const bool branch = ins->mnemonic[0] == 'j' || std::string_view(ins->mnemonic) == "call";
                if (e.imm_size == 4 && !branch && is_word(at + e.imm_offset)) out.insert(s.virtual_address + at + e.imm_offset);
            }
            for (std::size_t at = 0; at + 4 <= d.size(); at += 4)   // (a table of a `switch`, one of functions)
                if (is_word(at) && (is_word(at + 4) || (at >= 4 && is_word(at - 4))) && apart(s.virtual_address + at)) out.insert(s.virtual_address + at);
            // (there no other number is one: what a table led the listing astray at, tables on odd bytes)
            for (std::size_t at = 0; base >= kSystem && at + 4 <= d.size(); ++at)
                if (is_word(at) && apart(s.virtual_address + at)) out.insert(s.virtual_address + at);
        } else if (s.name != ".rsrc" && s.name != ".edata" && s.name != ".idata" && s.name != ".reloc") {
            for (const std::size_t step : {std::size_t{4}, std::size_t{2}, std::size_t{1}})   // (a far pointer's offset may be on an odd word; LZ32's thunks are code among its data)
                for (std::size_t at = 0; (step > 1 || base >= kSystem) && at + 4 <= d.size(); at += step)
                    if (is_word(at) && apart(s.virtual_address + at)) out.insert(s.virtual_address + at);
        }
    }
    return {out.begin(), out.end()};
}

std::vector<ListingRow> disassemble_listing(ByteView code, Va base) {
    std::vector<ListingRow> rows;
    Decoder decoder(false);
    std::size_t pos = 0;
    while (pos < code.size()) {
        const std::uint8_t* p = code.data() + pos;
        std::size_t left = std::min(kMaxInstructionBytes, code.size() - pos);
        std::uint64_t address = base + pos;
        const cs_insn* ins = decoder.next(p, left, address);
        ListingRow row;
        row.at = static_cast<std::uint32_t>(base + pos);
        if (ins == nullptr) {
            row.text = "(bad)";
            pos += 1;
        } else {
            row.text = ins->op_str[0] == '\0' ? std::string(ins->mnemonic) : std::format("{} {}", ins->mnemonic, ins->op_str);
            pos += ins->size;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

PeSeg PeSeg::open(const std::filesystem::path& file, std::string_view module, const std::optional<std::string>& section,
                  std::shared_ptr<const PeCarve> carve) {
    if (!carve) carve = std::make_shared<const PeCarve>(PeCarve::open(file));
    const pe::Image& image = carve->image();
    const std::span<const CodeSection> secs = carve->sections();
    if (secs.empty()) throw FormatError(kReader, 0, std::format("{}: no executable section", module));
    const CodeSection* pick = nullptr;
    if (!section) {   // the ".text" section, else the largest (the first of the largest)
        for (const CodeSection& s : secs)
            if (s.name == ".text") {
                pick = &s;
                break;
            }
        if (pick == nullptr) {
            pick = &secs[0];
            for (const CodeSection& s : secs)
                if (s.data.size() > pick->data.size()) pick = &s;
        }
    } else {
        for (const CodeSection& s : secs)
            if (s.name == *section) {
                pick = &s;
                break;
            }
        if (pick == nullptr) throw FormatError(kReader, 0, std::format("{}: no section '{}'", module, *section));
    }

    PeSeg seg;
    seg.module = module;
    seg.path = file;
    seg.base = carve->image_base();
    seg.va = pick->va;
    seg.code.assign(pick->data.begin(), pick->data.end());
    seg.name = pick->name;
    seg.rows = disassemble_listing(seg.code, 0);
    for (std::size_t i = 0; i < seg.rows.size(); ++i) seg.row_at.emplace(seg.rows[i].at, i);

    // The carve's functions that fall inside THIS section, as offsets from its start.
    const Va lo = pick->va, hi = pick->end();
    for (const auto& [start, f] : carve->functions()) {
        if (start < lo || start >= hi) continue;
        Function local;
        local.start = start - lo;
        local.end = std::min(f.end, hi) - lo;
        local.name = f.name;
        if (f.name && !f.name->empty()) seg.export_names.emplace(local.start, *f.name);
        seg.funcs.emplace(local.start, std::move(local));
    }
    seg.carve = std::move(carve);

    // The base-relocation mask, section-relative (each HIGHLOW covers 4 bytes).
    seg.reloc_mask.assign(seg.code.size(), false);
    const std::int64_t section_rva = static_cast<std::int64_t>(seg.va) - static_cast<std::int64_t>(seg.base);
    for (std::uint64_t rva : image.base_relocs()) {
        const std::int64_t o = static_cast<std::int64_t>(rva) - section_rva;
        if (o < 0 || o >= static_cast<std::int64_t>(seg.code.size())) continue;
        for (std::int64_t k = 0; k < 4 && o + k < static_cast<std::int64_t>(seg.code.size()); ++k)
            seg.reloc_mask[static_cast<std::size_t>(o + k)] = true;
    }
    return seg;
}

}  // namespace cb::formats::pe_functions
