// decompile/engine/capstone_x86.cc -- CB's x86 reader in Capstone's terms (capstone_x86.hh).
//
// The text is built from the reader's detail (each operand's kind, parts and size), not from Capstone: the rules are Capstone 5.0.7's
// Intel printer's (arch/X86/X86IntelInstPrinter.c), checked instruction by instruction against Capstone on a corpus of 11 million
// (work/system-rewrite/cs-compat).
#include "decompile/engine/capstone_x86.hh"

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <capstone/capstone.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cstring>
#include <cctype>
#include <cinttypes>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <vector>

namespace cb::decompile::sleigh::capstone_x86 {

namespace {

#include "decompile/engine/capstone_x86_names.inc"
#include "decompile/engine/capstone_x86_forms.inc"

struct Names {
    std::unordered_map<std::string, unsigned> insn_ids, reg_ids;
    std::vector<const char*> insn_names, reg_names;
    std::vector<unsigned char> size32, size64;
    Names() : insn_names(X86_INS_ENDING, nullptr), reg_names(X86_REG_ENDING, nullptr), size32(X86_REG_ENDING, 0), size64(X86_REG_ENDING, 0) {
#define CB_I(id, name) insn_names[id] = name; insn_ids.emplace(name, id);
        CB_X86_INSNS(CB_I)
#undef CB_I
#define CB_R(id, name, s32, s64) reg_names[id] = name; reg_ids.emplace(name, id); size32[id] = s32; size64[id] = s64;
        CB_X86_REGS(CB_R)
#undef CB_R
    }
};

const Names& names() {
    static const Names n;
    return n;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Capstone's number printing (printImm): 0..9 in decimal, the rest in hex; `positive` prints a negative number as its two's complement
// in `mask`.
std::string number(std::int64_t value, bool positive, std::uint64_t mask = ~0ull) {
    char buffer[32];
    if (positive && value < 0) {   // printed as its two's complement, in hex
        std::snprintf(buffer, sizeof buffer, "0x%" PRIx64, static_cast<std::uint64_t>(value) & mask);
        return buffer;
    }
    if (value < 0) {
        if (value == INT64_MIN) return "0x8000000000000000";
        if (value < -9) std::snprintf(buffer, sizeof buffer, "-0x%" PRIx64, static_cast<std::uint64_t>(-value));
        else std::snprintf(buffer, sizeof buffer, "-%" PRId64, -value);
    } else if (value > 9) {
        std::snprintf(buffer, sizeof buffer, "0x%" PRIx64, static_cast<std::uint64_t>(value));
    } else {
        std::snprintf(buffer, sizeof buffer, "%" PRId64, value);
    }
    return buffer;
}

std::uint64_t mask_of(unsigned bytes) { return bytes >= 8 ? ~0ull : (1ull << (bytes * 8)) - 1; }

// A number as the description prints it ("0x10", "-0x8", "0x1234:0x5678"'s parts), signed.
std::int64_t parse_number(std::string_view text) {
    bool negative = false;
    if (!text.empty() && text[0] == '-') { negative = true; text.remove_prefix(1); }
    std::uint64_t v = 0;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        for (char c : text.substr(2)) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) break;
            v = v * 16 + static_cast<unsigned>(std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(c) - 'a' + 10);
        }
    } else {
        for (char c : text) {
            if (!std::isdigit(static_cast<unsigned char>(c))) break;
            v = v * 10 + static_cast<unsigned>(c - '0');
        }
    }
    return negative ? -static_cast<std::int64_t>(v) : static_cast<std::int64_t>(v);
}

// A register as Capstone names it: lower case, the x87 stack as st(i).
std::string reg(const std::string& name) {
    std::string r = lower(name);
    if (r.size() == 3 && r[0] == 's' && r[1] == 't' && std::isdigit(static_cast<unsigned char>(r[2]))) return std::string("st(") + r[2] + ")";
    return r;
}

// The size word Capstone prints before a memory operand, by the description's word or the operand's size.
std::string size_word(const std::string& text, unsigned size) {
    static const std::pair<const char*, const char*> words[] = {
        {"byte ptr", "byte ptr "},       {"dword ptr", "dword ptr "},     {"qword ptr", "qword ptr "},     {"word ptr", "word ptr "},
        {"xmmword ptr", "xmmword ptr "}, {"ymmword ptr", "ymmword ptr "}, {"zmmword ptr", "zmmword ptr "}, {"float ptr", "dword ptr "},
        {"double ptr", "qword ptr "},    {"tword ptr", "tbyte ptr "},     {"extended double ptr", "xword ptr "}, {"fword ptr", "fword ptr "},
    };
    const std::string t = lower(text);
    std::string best;
    std::size_t best_at = std::string::npos;
    for (const auto& [word, out] : words) {
        const std::size_t at = t.find(word);
        if (at != std::string::npos && (best_at == std::string::npos || at < best_at || (at == best_at && std::string(out).size() > best.size()))) {
            // (dword ptr contains word ptr: the longest match at the first place wins)
            if (at == best_at && std::string(word).size() < best.size()) continue;
            best = out;
            best_at = at;
        }
    }
    if (!best.empty()) return best;
    switch (size) {
        case 1: return "byte ptr ";
        case 2: return "word ptr ";
        case 4: return "dword ptr ";
        case 6: return "fword ptr ";
        case 8: return "qword ptr ";
        case 10: return "xword ptr ";
        case 16: return "xmmword ptr ";
        case 32: return "ymmword ptr ";
        case 64: return "zmmword ptr ";
        default: return "";
    }
}

// Splits "MOVSD.REP" into "movsd" and its prefixes in Capstone's order ("rep ").
struct Mnemonic {
    std::string base;
    std::string prefixes;
};

Mnemonic split_mnemonic(const std::string& sleigh) {
    Mnemonic m;
    std::string text = lower(sleigh);
    std::vector<std::string> suffixes;
    for (std::size_t dot; (dot = text.rfind('.')) != std::string::npos && dot > 0;) {
        suffixes.insert(suffixes.begin(), text.substr(dot + 1));
        text.resize(dot);
    }
    for (const std::string& s : suffixes) {
        if (s == "rep" || s == "repe" || s == "repne" || s == "lock" || s == "bnd" || s == "notrack") m.prefixes += s + " ";
        else text += "." + s;   // a dot of the name itself
    }
    m.base = text;
    return m;
}

// The condition names: the description's (z, nz, c, nc ...) as Capstone's (e, ne, b, ae ...).
std::string condition(std::string cc) {
    static const std::unordered_map<std::string, std::string> map = {
        {"z", "e"}, {"nz", "ne"}, {"c", "b"}, {"nc", "ae"}, {"nae", "b"}, {"nb", "ae"}, {"na", "be"}, {"nbe", "a"},
        {"pe", "p"}, {"po", "np"}, {"nge", "l"}, {"nl", "ge"}, {"ng", "le"}, {"nle", "g"},
    };
    const auto it = map.find(cc);
    return it == map.end() ? cc : it->second;
}

std::string capstone_mnemonic(const std::string& base) {
    if (base == "jmpf") return "ljmp";
    if (base == "callf") return "lcall";
    for (const char* prefix : {"cmov", "set", "j"}) {
        const std::string p = prefix;
        if (base.size() > p.size() && base.compare(0, p.size(), p) == 0 && base != "jmp" && base != "jecxz" && base != "jcxz" && base != "jrcxz")
            return p + condition(base.substr(p.size()));
    }
    return base;
}

// The string instructions' operands as Capstone prints them all ("rep movsd dword ptr es:[edi], dword ptr [esi]"): the description
// prints only the index registers, and not the accumulator or DX.
void string_operands(const std::string& base, const Detail& d, unsigned bits, std::vector<std::string>& ops) {
    static const char* const kinds[] = {"movs", "stos", "lods", "scas", "cmps", "ins", "outs"};
    std::string kind;
    char unit = 0;
    for (const char* k : kinds) {
        const std::string kk = k;
        if (base.size() == kk.size() + 1 && base.compare(0, kk.size(), kk) == 0 && std::string("bwdq").find(base.back()) != std::string::npos) {
            kind = kk;
            unit = base.back();
        }
    }
    if (kind.empty()) return;
    // (SSE's movsd and cmpsd name XMM registers: those are not string instructions)
    for (const Operand& o : d.operands)
        if (o.kind == OperandKind::Register && lower(o.reg).find("mm") != std::string::npos) return;
    const char* word = unit == 'b' ? "byte ptr " : unit == 'w' ? "word ptr " : unit == 'd' ? "dword ptr " : "qword ptr ";
    const char* acc = unit == 'b' ? "al" : unit == 'w' ? "ax" : unit == 'd' ? "eax" : "rax";
    // The address size, by the index register the description names (16-bit di, 32-bit edi, 64-bit rdi).
    std::string si = "esi", di = "edi", source_segment;
    for (const Operand& o : d.operands) {
        const std::string t = lower(o.text);
        const std::size_t colon = t.find(':');
        const std::string r = colon == std::string::npos ? t : t.substr(colon + 1);
        const std::string seg = colon == std::string::npos ? "" : t.substr(0, colon);
        if (r.find("si") != std::string::npos) { si = r; if (!seg.empty()) source_segment = seg + ":"; }
        if (r.find("di") != std::string::npos) di = r;
    }
    if (bits != 64 || (di != "rdi" && si != "rsi")) {
        if (di == "edi" && si.size() == 2) di = "di";
        if (si == "esi" && di.size() == 2) si = "si";
    }
    const std::string dst = std::string(word) + (bits == 64 ? "" : "es:") + "[" + di + "]";
    const std::string src = std::string(word) + source_segment + "[" + si + "]";
    if (kind == "movs") ops = {dst, src};
    else if (kind == "stos") ops = {dst, acc};
    else if (kind == "lods") ops = {acc, src};
    else if (kind == "scas") ops = {acc, dst};
    else if (kind == "cmps") ops = {src, dst};
    else if (kind == "ins") ops = {dst, "dx"};
    else ops = {"dx", src};
}

unsigned id_of(const std::string& base);

struct Encoding;
void x87_registers(std::string& base, const Encoding& e, const std::uint8_t* bytes, std::size_t length, std::vector<std::string>& ops);

// Memory operands Capstone prints with no size word: the x87 and SSE state images, MPX's table entries.
bool no_size_word(const std::string& base) {
    static const char* const names[] = {"fnstenv", "fldenv", "sgdt", "sidt", "lgdt", "lidt", "fxsave", "fxsave64", "fxrstor", "fxrstor64", "xsave", "xsave64",
                                        "xrstor", "xrstor64", "xsaveopt", "xsaveopt64", "xsavec", "xsavec64", "xsaves", "xsaves64", "xrstors",
                                        "xrstors64", "bndstx", "bndldx"};
    for (const char* n : names) if (base == n) return true;
    return false;
}

// The legacy prefixes, REX and the first opcode byte of an encoding.
struct Encoding {
    bool operand16 = false;      // a 66 prefix
    bool address_override = false;   // a 67 prefix
    std::uint8_t rex = 0;
    std::size_t opcode = 0;      // where the opcode starts
    std::uint8_t op = 0;         // its first byte
    std::size_t modrm = 0;       // where a ModRM byte would be (after the opcode, the VEX/EVEX/XOP prefix included)
};

Encoding scan(const std::uint8_t* b, std::size_t n, unsigned bits) {
    Encoding e;
    std::size_t i = 0;
    for (; i < n; ++i) {
        const std::uint8_t c = b[i];
        if (c == 0x66) e.operand16 = true;
        else if (c == 0x67) e.address_override = true;
        else if (c == 0xf0 || c == 0xf2 || c == 0xf3 || c == 0x2e || c == 0x36 || c == 0x3e || c == 0x26 || c == 0x64 || c == 0x65) {}
        else if (bits == 64 && (c & 0xf0) == 0x40) e.rex = c;
        else break;
        if (bits == 64 && (c & 0xf0) != 0x40) e.rex = 0;   // a REX counts only last
    }
    e.opcode = i;
    e.op = i < n ? b[i] : 0;
    const auto at = [&](std::size_t k) -> std::uint8_t { return k < n ? b[k] : 0; };
    const bool vex_form = bits == 64 || (at(i + 1) & 0xc0) == 0xc0;
    if (e.op == 0x0f) e.modrm = (at(i + 1) == 0x38 || at(i + 1) == 0x3a) ? i + 3 : i + 2;
    else if (e.op == 0xc5 && vex_form) e.modrm = i + 3;
    else if (e.op == 0xc4 && vex_form) e.modrm = i + 4;
    else if (e.op == 0x62 && vex_form) e.modrm = i + 5;
    else if (e.op == 0x8f && (at(i + 1) & 0x1f) >= 8) e.modrm = i + 4;
    else e.modrm = i + 1;
    return e;
}

std::int64_t sign_extend(std::int64_t v, unsigned bytes) {
    if (bytes >= 8) return v;
    const unsigned shift = 64 - bytes * 8;
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(v) << shift) >> shift;
}

// The address size an operand's registers say (16-bit di, 32-bit edi, 64-bit rdi).
unsigned address_bytes(const MemoryParts& p, unsigned bits) {
    const std::string r = lower(p.base.empty() ? p.index : p.base);
    if (r.empty()) return bits / 8;
    if (r[0] == 'r') return 8;
    if (r[0] == 'e') return 4;
    return 2;
}

unsigned id_of(const std::string& base) {
    if (const unsigned id = instruction_id(base)) return id;
    // names Capstone prints but numbers as another instruction: faddp is fadd, cmpeqsd is cmpsd, vcmpordps is vcmpps
    if (base == "faddp") return instruction_id("fadd");
    for (const char* family : {"vcmp", "cmp"}) {
        const std::string f = family;
        if (base.size() > f.size() + 2 && base.compare(0, f.size(), f) == 0) {
            const std::string tail = base.substr(base.size() - 2);
            if (tail == "ss" || tail == "sd" || tail == "ps" || tail == "pd" || tail == "sh" || tail == "ph")
                if (const unsigned id = instruction_id(f + tail)) return id;
        }
    }
    return 0;
}

// The x87's register forms as Capstone prints them: D8 (st(0) op st(i)) and DE (st(i) op= st(0), pop) name st(i) alone, DC (st(i) op= st(0))
// names both, and DF E8-F7's compare-and-pop are fucompi / fcompi.
void x87_registers(std::string& base, const Encoding& e, const std::uint8_t* bytes, std::size_t length, std::vector<std::string>& ops) {
    if (e.op < 0xd8 || e.op > 0xdf || e.opcode + 1 >= length) return;
    const std::uint8_t mr = bytes[e.opcode + 1];
    if ((mr & 0xc0) != 0xc0) return;
    if (e.op == 0xde && mr == 0xd9) { ops.clear(); return; }   // fcompp
    const std::string sti = "st(" + std::to_string(mr & 7) + ")";
    if (e.op == 0xd8 || e.op == 0xde) ops = {sti};
    else if (e.op == 0xdc) ops = {sti, "st(0)"};
    else if (e.op == 0xdf && mr >= 0xe8 && mr <= 0xf7) {
        base = mr < 0xf0 ? "fucompi" : "fcompi";
        ops = {sti};
    } else if (e.op == 0xdb && mr >= 0xe8 && mr <= 0xf7) {
        ops = {sti};
    }
}

}  // namespace

Text text(const Detail& d, const std::uint8_t* bytes, unsigned bits) {
    Text t;
    if (d.instruction.length == 0) return t;
    const std::size_t length = d.instruction.length;
    const Encoding e = scan(bytes, length, bits);
    const Mnemonic m = split_mnemonic(d.instruction.mnemonic);
    std::string base = capstone_mnemonic(m.base);
    if (base == "pushad") base = "pushal";
    else if (base == "popad") base = "popal";
    else if (base == "pusha" || base == "popa") base += "w";   // (16-bit operands: pushaw, popaw)
    else if (base == "loopnz") base = "loopne";
    else if (base == "loopz") base = "loope";
    else if (base == "xlat") base = "xlatb";
    // 64-bit's mov of a whole 8-byte constant or to/from an 8-byte address is movabs
    if (base == "mov" && bits == 64 &&
        (((e.op & 0xf8) == 0xb8 && (e.rex & 8) != 0) || (e.op >= 0xa0 && e.op <= 0xa3 && !e.address_override)))
        base = "movabs";
    const std::uint64_t address_mask = bits == 64 ? ~0ull : 0xffffffffull;

    std::vector<std::string> ops;
    unsigned first_size = 0;
    if (base == "xlatb") goto done;
    if ((base == "lcall" || base == "ljmp") && (e.op == 0x9a || e.op == 0xea)) {   // a far pointer: the offset, then the segment
        const unsigned off = (bits == 16) != e.operand16 ? 2 : 4;
        if (e.opcode + 1 + off + 2 <= length) {
            std::uint64_t offset = 0, segment = 0;
            for (unsigned k = 0; k < off; ++k) offset |= static_cast<std::uint64_t>(bytes[e.opcode + 1 + k]) << (8 * k);
            segment = bytes[e.opcode + 1 + off] | (bytes[e.opcode + 2 + off] << 8);
            const std::string so = number(static_cast<std::int64_t>(segment), true), oo = number(static_cast<std::int64_t>(offset), true);
            if (base == "lcall") ops = {so, oo};
            else ops = {so + ":" + oo};
            goto done;
        }
    }
    for (std::size_t i = 0; i < d.operands.size(); ++i) {
        const Operand& o = d.operands[i];
        std::string s;
        switch (o.kind) {
            case OperandKind::Register: {
                const bool plain = !o.text.empty() && std::all_of(o.text.begin(), o.text.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
                s = reg(plain ? o.text : o.reg.empty() ? o.text : o.reg);
                if (first_size == 0) first_size = o.size;
                break;
            }
            case OperandKind::Immediate: {
                const bool flow = d.instruction.flow != Flow::Next && d.instruction.target && o.value == *d.instruction.target;
                std::int64_t v = parse_number(o.text);
                if (flow) {
                    s = number(static_cast<std::int64_t>(o.value & address_mask), true);
                } else if (base == "mov" || base == "movabs") {
                    s = number(v, true, mask_of(first_size ? first_size : o.size));
                } else if (base == "in" || base == "out" || base == "int") {
                    s = number(v & 0xff, true);
                } else if (base == "and" || base == "or" || base == "xor") {
                    s = (v >= 0 && v <= 9) ? number(v, true) : number(v, true, mask_of(o.size > first_size ? o.size : first_size));
                } else if (base == "enter") {
                    // the frame size and the nesting level as the instruction holds them (the description keeps only the level's
                    // low 5 bits, the ones the processor uses): C8 iw ib
                    const std::size_t at = e.opcode + 1 + (i == 0 ? 0 : 2);
                    const std::uint64_t raw = at + (i == 0 ? 2 : 1) <= length ? (i == 0 ? (bytes[at] | (bytes[at + 1] << 8)) : bytes[at]) : (o.value & 0xffff);
                    s = number(static_cast<std::int64_t>(raw), true);
                } else if (base == "ret" || base == "retf") {
                    s = number(v & 0xffff, true);
                } else if (o.size == 1) {
                    s = number(v & 0xff, true);
                } else if (const Field* f = d.immediate(); f != nullptr && f->size >= 2 && !(first_size == 8 && f->size == 4)) {
                    // a constant as wide as its operand: Capstone prints its bits, unsigned
                    s = number(static_cast<std::int64_t>(static_cast<std::uint64_t>(v) & mask_of(f->size)), true);
                } else {
                    s = number(v, false);
                }
                break;
            }
            case OperandKind::Memory: {
                const MemoryParts& p = o.memory;
                if (base == "lea") s = "";
                else if (base == "les" || base == "lds" || base == "lss" || base == "lfs" || base == "lgs") s = "ptr ";
                else if (base == "lcall" || base == "ljmp") s = "";
                else if (base == "bound") s = size_word("", 2 * (d.operands.empty() ? 4 : d.operands[0].size));
                else if (base == "sldt" || base == "str" || base == "lldt" || base == "ltr" || base == "verr" || base == "verw" || base == "smsw" ||
                         base == "lmsw" || base == "lar" || base == "lsl") s = "word ptr ";
                else if (no_size_word(base)) s = "";
                else s = size_word(o.text, o.size);
                if (!p.segment.empty()) s += lower(p.segment) + ":";
                s += "[";
                bool plus = false;
                std::int64_t disp = p.displacement;
                const Field* field = d.displacement();
                if (bits == 64 && p.base.empty() && p.index.empty() && field != nullptr && field->size == 4 && e.modrm < length &&
                    (bytes[e.modrm] & 0xc7) == 0x05) {
                    // RIP-relative: Capstone prints the register and the field
                    s += "rip";
                    plus = true;
                    disp = sign_extend(field->value, 4);
                }
                if (!p.base.empty()) { s += reg(p.base); plus = true; }
                if (!p.index.empty()) {
                    if (plus) s += " + ";
                    s += reg(p.index);
                    if (p.scale != 1) s += "*" + std::to_string(p.scale);
                    plus = true;
                }
                if (plus && (!p.base.empty() || !p.index.empty())) disp = sign_extend(disp, address_bytes(p, bits));
                if (disp != 0) {
                    if (plus) s += disp < 0 ? " - " + number(-disp, true) : " + " + number(disp, true);
                    else s += number(disp, true, address_mask);
                } else if (!plus) {
                    s += "0";
                }
                s += "]";
                if (const std::size_t b = o.text.find("{1to"); b != std::string::npos) s += o.text.substr(b, o.text.find('}', b) + 1 - b);
                if (first_size == 0) first_size = o.size;
                break;
            }
        }
        ops.push_back(std::move(s));
    }
    string_operands(base, d, bits, ops);
    if (e.op >= 0x91 && e.op <= 0x97 && base == "xchg" && ops.size() == 2) std::swap(ops[0], ops[1]);   // Capstone: the register, then the accumulator
    if ((e.op == 0xc0 || e.op == 0xc1 || (e.op >= 0xd0 && e.op <= 0xd3)) && e.modrm < length) {
        const std::uint8_t mr = bytes[e.modrm];
        if (((mr >> 3) & 7) == 6 && base == "shl") base = "sal";   // /6, the encoding Capstone names sal
        if ((e.op == 0xd0 || e.op == 0xd1) && ((mr >> 3) & 7) == 2 && (mr & 0xc0) != 0xc0 && ops.size() == 2) ops.pop_back();   // Capstone's rcl m, 1 has no 1
    }
    x87_registers(base, e, bytes, length, ops);
    if (ops.empty()) {   // the description's short x87 forms name no register: Capstone names the one the encoding holds
        if (base == "fxch" || base == "faddp" || base == "fmulp" || base == "fsubp" || base == "fsubrp" || base == "fdivp" || base == "fdivrp" ||
            base == "fucomp" || base == "fucom" || base == "fcom" || base == "fcomp")
            if (length >= 2) ops.push_back("st(" + std::to_string(bytes[length - 1] & 7) + ")");
    }
done:
    t.mnemonic = m.prefixes + base;
    t.id = id_of(base);
    for (std::size_t i = 0; i < ops.size(); ++i) t.op_str += (i ? ", " : "") + ops[i];
    return t;
}

namespace {

unsigned size_of_word(const std::string& w) {
    static const std::pair<const char*, unsigned> sizes[] = {{"byte", 1}, {"word", 2}, {"dword", 4}, {"fword", 6}, {"qword", 8}, {"tbyte", 10},
                                                             {"xword", 10}, {"xmmword", 16}, {"ymmword", 32}, {"zmmword", 64}};
    for (const auto& [name, size] : sizes) if (w == name) return size;
    return 0;
}

bool numeric(const std::string& s) { return !s.empty() && (std::isdigit(static_cast<unsigned char>(s[0])) || (s[0] == '-' && s.size() > 1)); }

// "a, b, [c + d], e" at its top-level commas.
std::vector<std::string> split_operands(const std::string& text) {
    std::vector<std::string> parts;
    int depth = 0;
    std::string cur;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '[' || c == '{' || c == '(') ++depth;
        if (c == ']' || c == '}' || c == ')') --depth;
        if (c == ',' && depth == 0) {
            parts.push_back(cur);
            cur.clear();
            if (i + 1 < text.size() && text[i + 1] == ' ') ++i;
            continue;
        }
        cur += c;
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

// A register the reader's p-code names, as Capstone numbers it: the flags are EFLAGS, the x87's condition bits and top are FPSW.
unsigned capstone_register(const std::string& sleigh_name) {
    const std::string r = lower(sleigh_name);
    static const char* const flags[] = {"cf", "pf", "af", "zf", "sf", "of", "df", "tf", "if", "nt", "ac", "id", "vif", "vip", "rf", "vm", "iopl", "eflags", "rflags"};
    for (const char* f : flags) if (r == f) return X86_REG_EFLAGS;
    if (r == "c0" || r == "c1" || r == "c2" || r == "c3" || r == "top" || r == "fpustatusword") return X86_REG_FPSW;
    return register_id(reg(r));
}

void add_unique(std::uint16_t* list, std::uint8_t& count, unsigned max, unsigned value) {
    if (value == 0) return;
    for (unsigned i = 0; i < count; ++i) if (list[i] == value) return;
    if (count < max) list[count++] = static_cast<std::uint16_t>(value);
}

}  // namespace

// ---- Capstone's forms: the registers an instruction reads and writes besides its operands, and each operand's access ------------------

struct Form {
    unsigned id;
    std::uint8_t mode;   // 1 64-bit only, 2 not 64-bit
    std::uint16_t size;  // bits
    const char* kinds;   // the encoded operands: r m i
    char variant;        // c: count in CL, 1: by one, k: EVEX masked or broadcast
    std::uint16_t reads[CB_X86_FORM_MAX_READ + 1];
    std::uint16_t writes[CB_X86_FORM_MAX_WRITE + 1];
    const char* access;  // per printed operand: r w b -
    std::uint8_t evex;   // EVEX encoded
    std::uint16_t first; // the register Capstone's printer puts first (insn_regs_intel), or 0
    std::uint8_t immediate;   // its immediate's size (X86ImmSize.inc), or 0
    std::uint8_t u8;          // it has an unsigned 8-bit immediate (printed as one byte)
};

const Form kForms[] = {
#define CB_REGS(...) {__VA_ARGS__}
#define CB_FORM(id, mode, size, kinds, variant, reads, writes, access, evex, first, immediate, u8) \
    {id, mode, size, kinds, variant, reads, writes, access, evex, first, immediate, u8},
    CB_X86_FORMS(CB_FORM)
#undef CB_FORM
#undef CB_REGS
};

struct Slot {
    std::uint8_t map, op;
    std::int8_t reg, kind;
    std::uint16_t form;
};

const Slot kSlots[] = {
#define CB_SLOT(map, op, reg, kind, form) {map, op, reg, kind, form},
    CB_X86_SLOTS(CB_SLOT)
#undef CB_SLOT
};

// Where the opcode is: its map (0 one byte, 1 0F, 2 0F38, 3 0F3A, 4-6 XOP 8-A, 7 3DNow!), its byte, the ModRM byte (if any).
struct Opcode {
    unsigned map = 0;
    std::uint8_t op = 0;
    int modrm = -1;
};

Opcode opcode_of(const std::uint8_t* b, std::size_t n, std::size_t i, unsigned bits) {
    const auto at = [&](std::size_t k) -> int { return k < n ? b[k] : -1; };
    Opcode o;
    const int c = at(i);
    const bool vex_form = bits == 64 || (at(i + 1) & 0xc0) == 0xc0;
    if (c == 0x0f) {
        const int c1 = at(i + 1);
        if (c1 == 0x38 || c1 == 0x3a) { o.map = c1 == 0x38 ? 2 : 3; o.op = static_cast<std::uint8_t>(at(i + 2)); o.modrm = at(i + 3); }
        else if (c1 == 0x0f) { o.map = 7; o.modrm = at(i + 2); o.op = static_cast<std::uint8_t>(n > 0 ? b[n - 1] : 0); }
        else { o.map = 1; o.op = static_cast<std::uint8_t>(c1); o.modrm = at(i + 2); }
    } else if (c == 0xc5 && vex_form) { o.map = 1; o.op = static_cast<std::uint8_t>(at(i + 2)); o.modrm = at(i + 3); }
    else if (c == 0xc4 && vex_form) { o.map = static_cast<unsigned>(at(i + 1) & 0x1f); o.op = static_cast<std::uint8_t>(at(i + 3)); o.modrm = at(i + 4); }
    else if (c == 0x62 && vex_form) { o.map = static_cast<unsigned>(at(i + 1) & 3); o.op = static_cast<std::uint8_t>(at(i + 4)); o.modrm = at(i + 5); }
    else if (c == 0x8f && (at(i + 1) & 0x1f) >= 8) { o.map = 4 + static_cast<unsigned>((at(i + 1) & 0x1f) - 8); o.op = static_cast<std::uint8_t>(at(i + 3)); o.modrm = at(i + 4); }
    else { o.map = 0; o.op = static_cast<std::uint8_t>(c); o.modrm = at(i + 1); }
    return o;
}

// The form Capstone would have decoded: of those at this opcode with this id, the one of this mode that fits the operands best.
const Form* form_of(unsigned id, const Opcode& o, bool evex, unsigned bits, unsigned size, const std::string& kinds, char variant) {
    static const std::vector<std::vector<std::uint16_t>> by_opcode = [] {
        std::vector<std::vector<std::uint16_t>> v(8 * 256);
        for (std::size_t i = 0; i < std::size(kSlots); ++i) v[kSlots[i].map * 256u + kSlots[i].op].push_back(static_cast<std::uint16_t>(i));
        return v;
    }();
    if (o.map >= 8) return nullptr;
    const int reg = o.modrm >= 0 ? (o.modrm >> 3) & 7 : -1;
    const int kind = o.modrm >= 0 ? ((o.modrm & 0xc0) == 0xc0 ? 2 : 1) : 0;
    const Form* best = nullptr;
    int best_score = -1;
    for (std::uint16_t si : by_opcode[o.map * 256u + o.op]) {
        const Slot& s = kSlots[si];
        if (s.reg >= 0 && s.reg != reg) continue;
        if (s.kind != 0 && s.kind != kind) continue;
        const Form& f = kForms[s.form];
        if (f.id != id || (f.evex != 0) != evex) continue;
        if ((bits == 64 && f.mode == 2) || (bits != 64 && f.mode == 1)) continue;
        int score = 0;
        if (f.size == size) score += 8;
        if (f.variant == variant) score += 4;
        if (kinds == f.kinds) score += 2;
        if (score > best_score || (score == best_score && s.form < static_cast<std::uint16_t>(best - kForms))) {
            best = &f;
            best_score = score;
        }
    }
    return best;
}

void replace_register(std::uint16_t* regs, std::uint8_t count, unsigned from, unsigned to) {
    for (std::uint8_t i = 0; i < count; ++i)
        if (regs[i] == from) regs[i] = static_cast<std::uint16_t>(to);
}

void fill_detail(const Detail& d, const Text& t, const std::uint8_t* bytes, unsigned bits, cs_detail* out) {
    std::memset(out, 0, sizeof *out);
    cs_x86& x = out->x86;
    const std::size_t length = d.instruction.length;
    if (length == 0) return;
    const Encoding e = scan(bytes, length, bits);
    const bool mode64 = bits == 64;

    // prefixes, REX, address size, opcode
    for (std::size_t i = 0; i < e.opcode; ++i) {
        const std::uint8_t c = bytes[i];
        if (c == 0xf0 || c == 0xf2 || c == 0xf3) x.prefix[0] = c;
        else if (c == 0x2e || c == 0x36 || c == 0x3e || c == 0x26 || c == 0x64 || c == 0x65) x.prefix[1] = c;
        else if (c == 0x66) x.prefix[2] = c;
        else if (c == 0x67) x.prefix[3] = c;
    }
    x.rex = e.rex;
    x.addr_size = static_cast<std::uint8_t>(bits == 64 ? (e.address_override ? 4 : 8) : bits == 32 ? (e.address_override ? 2 : 4) : (e.address_override ? 4 : 2));
    if (e.op == 0x0f) {
        x.opcode[0] = 0x0f;
        x.opcode[1] = e.opcode + 1 < length ? bytes[e.opcode + 1] : 0;
        if ((x.opcode[1] == 0x38 || x.opcode[1] == 0x3a) && e.opcode + 2 < length) x.opcode[2] = bytes[e.opcode + 2];
    } else if (e.modrm > e.opcode + 1 && e.modrm - 1 < length) {
        x.opcode[0] = bytes[e.modrm - 1];   // the opcode after a VEX, EVEX or XOP prefix
    } else {
        x.opcode[0] = e.op;
    }

    // ModRM, SIB, displacement, immediate: whatever the constants leave after the opcode is ModRM (and SIB)
    const Field* disp = d.displacement();
    const Field* imm = d.immediate();
    std::size_t constants = 0;
    for (const Field& f : d.fields) if (f.offset >= e.modrm) constants += f.size;
    const std::size_t rest = e.modrm < length ? length - e.modrm - std::min(constants, length - e.modrm) : 0;
    if (rest >= 1) {
        x.modrm = bytes[e.modrm];
        x.encoding.modrm_offset = static_cast<std::uint8_t>(e.modrm);
        if (rest >= 2) x.sib = bytes[e.modrm + 1];
    }
    if (disp != nullptr) {
        x.disp = sign_extend(disp->value, disp->size);
        x.encoding.disp_offset = static_cast<std::uint8_t>(disp->offset);
        x.encoding.disp_size = static_cast<std::uint8_t>(disp->size);
    }
    if (imm != nullptr) {
        x.encoding.imm_offset = static_cast<std::uint8_t>(imm->offset);
        x.encoding.imm_size = static_cast<std::uint8_t>(imm->size);
    }

    // operands, parsed from the text Capstone's printer would give
    const auto access_of_register = [&](unsigned id) -> std::uint8_t {
        std::uint8_t a = 0;
        for (const Operand& o : d.operands) {
            if (o.kind != OperandKind::Register) continue;
            const bool plain = !o.text.empty() && std::all_of(o.text.begin(), o.text.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
            if (register_id(reg(plain ? o.text : o.reg)) == id) a |= (o.read ? CS_AC_READ : 0) | (o.written ? CS_AC_WRITE : 0);
        }
        if (a == 0) {
            for (const RegisterUse& u : d.reads) if (capstone_register(u.name) == id) a |= CS_AC_READ;
            for (const RegisterUse& u : d.writes) if (capstone_register(u.name) == id) a |= CS_AC_WRITE;
        }
        return a;
    };
    std::uint8_t memory_access = 0;
    for (const Operand& o : d.operands)
        if (o.kind == OperandKind::Memory) memory_access |= (o.read ? CS_AC_READ : 0) | (o.written ? CS_AC_WRITE : 0);
    std::vector<std::string> parts = split_operands(t.op_str);
    if (parts.size() == 1 && parts[0].find(':') != std::string::npos && parts[0].find('[') == std::string::npos) {   // ljmp seg:off
        const std::string p = parts[0];
        parts = {p.substr(0, p.find(':')), p.substr(p.find(':') + 1)};
    }
    for (const std::string& part0 : parts) {
        if (x.op_count >= 8) break;
        cs_x86_op& op = x.operands[x.op_count];
        std::string part = part0;
        if (const std::size_t b = part.find("{1to"); b != std::string::npos) {
            const int n = std::atoi(part.c_str() + b + 4);
            op.avx_bcast = n == 2 ? X86_AVX_BCAST_2 : n == 4 ? X86_AVX_BCAST_4 : n == 8 ? X86_AVX_BCAST_8 : n == 16 ? X86_AVX_BCAST_16 : X86_AVX_BCAST_INVALID;
            part.resize(b);
        }
        if (part.find("{z}") != std::string::npos) op.avx_zero_opmask = true;
        if (const std::size_t b = part.find(" {"); b != std::string::npos) part.resize(b);   // {k1}, {z}, {sae}
        if (const std::size_t open = part.find('['); open != std::string::npos) {
            op.type = X86_OP_MEM;
            const std::size_t ptr = part.find("ptr");
            if (ptr != std::string::npos && ptr > 0) op.size = static_cast<std::uint8_t>(size_of_word(part.substr(0, ptr - 1)));
            const std::size_t seg_end = part.rfind(':', open);
            if (seg_end != std::string::npos) {
                const std::size_t seg_start = ptr == std::string::npos ? 0 : ptr + 4;
                if (seg_end > seg_start) op.mem.segment = static_cast<x86_reg>(register_id(part.substr(seg_start, seg_end - seg_start)));
            }
            op.mem.scale = 1;
            const std::string inside = part.substr(open + 1, part.find(']', open) - open - 1);
            std::int64_t sign = 1;
            std::string term;
            const auto take = [&](const std::string& tt) {
                if (tt.empty()) return;
                if (numeric(tt)) {
                    op.mem.disp += sign * parse_number(tt);
                } else if (const std::size_t star = tt.find('*'); star != std::string::npos) {
                    op.mem.index = static_cast<x86_reg>(register_id(tt.substr(0, star)));
                    op.mem.scale = std::atoi(tt.c_str() + star + 1);
                } else if (op.mem.base == X86_REG_INVALID) {
                    op.mem.base = static_cast<x86_reg>(register_id(tt));
                } else {
                    op.mem.index = static_cast<x86_reg>(register_id(tt));
                }
            };
            for (std::size_t i = 0; i <= inside.size(); ++i) {
                if (i == inside.size() || inside.compare(i, 3, " + ") == 0 || inside.compare(i, 3, " - ") == 0) {
                    take(term);
                    term.clear();
                    if (i < inside.size()) { sign = inside[i + 1] == '-' ? -1 : 1; i += 2; }
                    continue;
                }
                term += inside[i];
            }
            if (op.size == 0) for (const Operand& o : d.operands) if (o.kind == OperandKind::Memory) { op.size = static_cast<std::uint8_t>(o.size); break; }
            op.access = memory_access ? memory_access : CS_AC_READ;
            if (x.sib != 0 && op.mem.index == X86_REG_INVALID) {
                if ((x.modrm & 0xc0) == 0 && (x.sib & 7) == 5 && ((x.sib >> 3) & 7) != 4) {   // (SIB base 101 with mod 00: no base, the register is the index)
                    op.mem.index = op.mem.base;
                    op.mem.base = X86_REG_INVALID;
                }
                op.mem.scale = 1 << ((x.sib >> 6) & 3);   // (Capstone keeps the SIB's scale, with no index too)
            }
            if (op.mem.base == X86_REG_INVALID && op.mem.index == X86_REG_INVALID && disp != nullptr && !(e.op >= 0xa0 && e.op <= 0xa3))
                op.mem.disp = sign_extend(disp->value, disp->size);   // (an absolute address: Capstone keeps the displacement signed)
            {
                std::string m = t.mnemonic;
                if (const std::size_t sp = m.rfind(' '); sp != std::string::npos) m = m.substr(sp + 1);
                if ((m == "les" || m == "lds" || m == "lss" || m == "lfs" || m == "lgs") && x.op_count > 0) op.size = x.operands[0].size;
            }
            if (x.sib != 0 || op.mem.index != X86_REG_INVALID) {
                x.sib_index = op.mem.index;
                x.sib_scale = static_cast<std::int8_t>(op.mem.scale);
                x.sib_base = op.mem.base;
            }
        } else if (numeric(part)) {
            op.type = X86_OP_IMM;
            op.imm = parse_number(part);
            // Capstone's size: the first operand's; with none, int's 1 and ret's 2, else the operand size (a branch target, push's constant)
            const unsigned operand_size = bits == 64 ? 8 : ((bits == 16) != e.operand16 ? 2 : 4);
            std::string m = t.mnemonic;
            if (const std::size_t sp = m.rfind(' '); sp != std::string::npos) m = m.substr(sp + 1);
            // (an 8-bit constant of its own, not one sign-extended to the operand (6A, 6B, 83), is 1 byte: shifts, bt, SSE's selectors)
            const bool own_byte = imm != nullptr && imm->size == 1 && d.instruction.flow == Flow::Next && e.op != 0x6a && e.op != 0x6b && e.op != 0x83 && m != "enter";
            const bool far_pointer = (m == "lcall" || m == "ljmp") && parts.size() == 2;   // (Capstone: the segment 2 bytes, the offset 4)
            op.size = static_cast<std::uint8_t>(far_pointer ? (x.op_count == 0 ? 2 : 4)
                                                : own_byte ? 1
                                                : x.op_count > 0 ? x.operands[0].size
                                                : m == "int" ? 1
                                                : m == "enter" ? operand_size
                                                : (m == "push" && bits == 64) ? 8
                                                : operand_size);
        } else {
            op.type = X86_OP_REG;
            op.reg = static_cast<x86_reg>(register_id(part));
            op.size = static_cast<std::uint8_t>(register_size(op.reg, mode64));
            op.access = access_of_register(op.reg);
        }
        ++x.op_count;
    }
    {
        std::string m = t.mnemonic;
        if (const std::size_t sp = m.rfind(' '); sp != std::string::npos) m = m.substr(sp + 1);
        if (m == "rcl" && x.op_count == 1 && x.operands[0].type == X86_OP_MEM && (e.op == 0xd0 || e.op == 0xd1)) {
            cs_x86_op& one = x.operands[x.op_count++];
            one = cs_x86_op{};
            one.type = X86_OP_IMM;
            one.imm = 1;
        }
        if ((m == "bndstx" || m == "bndldx") && x.op_count > 0) for (unsigned i = 0; i < x.op_count; ++i) if (x.operands[i].type == X86_OP_MEM) x.operands[i].size = 16;
        if ((m == "fnstenv" || m == "fldenv") && x.op_count == 1 && x.operands[0].type == X86_OP_MEM)
            x.operands[0].size = ((bits == 16) != e.operand16) ? 14 : 28;
        // the descriptor-table registers' images: 6 bytes, 10 in 64-bit mode
        if ((m == "sgdt" || m == "sidt" || m == "lgdt" || m == "lidt") && x.op_count == 1 && x.operands[0].type == X86_OP_MEM)
            x.operands[0].size = bits == 64 ? 10 : 6;
        // lea's memory operand is the destination's size
        if (m == "lea" && x.op_count == 2 && x.operands[1].type == X86_OP_MEM) x.operands[1].size = x.operands[0].size;
    }

    // the registers read and written besides the operands', and each operand's access: Capstone's, by the form it decodes
    {
        std::string base_name = t.mnemonic;
        if (const std::size_t sp = base_name.rfind(' '); sp != std::string::npos) base_name = base_name.substr(sp + 1);
        const Opcode o = opcode_of(bytes, length, e.opcode, bits);
        const unsigned operand_bits = bits == 64 ? (e.rex & 8 ? 64 : e.operand16 ? 16 : 32) : ((bits == 16) != e.operand16 ? 16 : 32);
        unsigned size = operand_bits;
        if (x.op_count > 0 && x.operands[0].type != X86_OP_IMM && x.operands[0].size != 0) size = x.operands[0].size * 8u;
        if (t.id == X86_INS_OUT && x.op_count == 2) size = x.operands[1].size * 8u;   // (out dx, al: the accumulator's)
        std::string kinds;
        for (unsigned i = 0; i < x.op_count; ++i) kinds += x.operands[i].type == X86_OP_REG ? 'r' : x.operands[i].type == X86_OP_MEM ? 'm' : 'i';
        char variant = ' ';
        if (t.op_str.find("{k") != std::string::npos || t.op_str.find("{1to") != std::string::npos) variant = 'k';
        else if (o.map == 0 && (o.op == 0xd2 || o.op == 0xd3)) variant = 'c';
        else if (o.map == 0 && (o.op == 0xd0 || o.op == 0xd1)) variant = '1';
        const bool evex = e.op == 0x62 && o.map != 0;
        const Form* found = form_of(t.id, o, evex, bits, size, kinds, variant);
        if (found == nullptr && (base_name.compare(0, 3, "cmp") == 0 || base_name.compare(0, 4, "vcmp") == 0)) {
            // (cmpeqps, vcmpordsd and the like: Capstone's forms are numbered cmp and vcmp)
            found = form_of(base_name[0] == 'v' ? X86_INS_VCMP : X86_INS_CMP, o, evex, bits, size, kinds, variant);
        }
        if (const Form* f = found) {
            // (an immediate's size, as printOperand gives it: the table's, one byte for an unsigned 8-bit one, else the first operand's)
            const bool far_pointer = (t.id == X86_INS_LCALL || t.id == X86_INS_LJMP);
            const bool printed_first = f->first != 0 && x.op_count > 0 && x.operands[0].type == X86_OP_REG && x.operands[0].reg == f->first;
            if (d.instruction.flow == Flow::Next && !far_pointer && t.id != X86_INS_ENTER)
                for (unsigned i = 0; i < x.op_count; ++i) {
                    if (x.operands[i].type != X86_OP_IMM || (t.id == X86_INS_RCL && x.operands[i].size == 0)) continue;
                    const unsigned printed = printed_first ? i - 1 : i;
                    if (f->u8 != 0) x.operands[i].size = 1;   // (printU8Imm)
                    else if (f->immediate != 0) x.operands[i].size = f->immediate;
                    else if (printed > 0) x.operands[i].size = x.operands[0].size;
                    else if (imm != nullptr) x.operands[i].size = static_cast<std::uint8_t>(imm->size);
                }
            // (the register the printer puts first, when the text has it elsewhere or not at all: fxch st(1) is st(0), st(1))
            if (f->first != 0 && !(x.op_count > 0 && x.operands[0].type == X86_OP_REG && x.operands[0].reg == f->first) && x.op_count < 8) {
                for (unsigned i = x.op_count; i > 0; --i) x.operands[i] = x.operands[i - 1];
                x.operands[0] = cs_x86_op{};
                x.operands[0].type = X86_OP_REG;
                x.operands[0].reg = static_cast<x86_reg>(f->first);
                x.operands[0].size = static_cast<std::uint8_t>(register_size(f->first, mode64));
                ++x.op_count;
            }
            for (const std::uint16_t r : f->reads) if (r != 0 && out->regs_read_count < MAX_IMPL_R_REGS) out->regs_read[out->regs_read_count++] = r;
            for (const std::uint16_t w : f->writes) if (w != 0 && out->regs_write_count < MAX_IMPL_W_REGS) out->regs_write[out->regs_write_count++] = w;
            const std::size_t n_access = std::strlen(f->access);
            for (unsigned i = 0; i < x.op_count; ++i) {
                const char a = i < n_access ? f->access[i] : '-';
                x.operands[i].access = static_cast<std::uint8_t>(a == 'r' ? CS_AC_READ : a == 'w' ? CS_AC_WRITE : a == 'b' ? (CS_AC_READ | CS_AC_WRITE) : 0);
            }
            // (Capstone's adjustments by mode, X86_get_insn_id)
            const auto set_one = [&](unsigned reg_id) {
                out->regs_read[0] = static_cast<std::uint16_t>(reg_id); out->regs_read_count = 1;
                out->regs_write[0] = static_cast<std::uint16_t>(reg_id); out->regs_write_count = 1;
            };
            if (t.id == X86_INS_LOOP || t.id == X86_INS_LOOPE || t.id == X86_INS_LOOPNE) {
                set_one(bits == 16 ? X86_REG_CX : bits == 32 ? X86_REG_ECX : X86_REG_RCX);
                if (t.id != X86_INS_LOOP) { out->regs_read[1] = X86_REG_EFLAGS; out->regs_read_count = 2; }
            } else if (t.id == X86_INS_RET) {
                set_one(bits == 16 ? X86_REG_SP : bits == 32 ? X86_REG_ESP : X86_REG_RSP);
            } else if (t.id == X86_INS_RDTSC && bits != 64) {
                out->regs_write[0] = X86_REG_EAX; out->regs_write[1] = X86_REG_EDX; out->regs_write_count = 2;
            } else if (t.id == X86_INS_RDTSCP && bits != 64) {
                out->regs_write[0] = X86_REG_EAX; out->regs_write[1] = X86_REG_ECX; out->regs_write[2] = X86_REG_EDX; out->regs_write_count = 3;
            }
            const bool si = t.id == X86_INS_LODSB || t.id == X86_INS_LODSD || t.id == X86_INS_LODSQ || t.id == X86_INS_LODSW;
            const bool di = t.id == X86_INS_SCASB || t.id == X86_INS_SCASW || t.id == X86_INS_SCASQ || t.id == X86_INS_STOSB || t.id == X86_INS_STOSD ||
                            t.id == X86_INS_STOSQ || t.id == X86_INS_STOSW;
            const bool both = t.id == X86_INS_CMPSB || t.id == X86_INS_CMPSD || t.id == X86_INS_CMPSQ || t.id == X86_INS_CMPSW || t.id == X86_INS_MOVSB ||
                              t.id == X86_INS_MOVSW || t.id == X86_INS_MOVSD || t.id == X86_INS_MOVSQ;
            if (bits != 32) {
                const unsigned rsi = bits == 16 ? X86_REG_SI : X86_REG_RSI, rdi = bits == 16 ? X86_REG_DI : X86_REG_RDI;
                if (si || both) { replace_register(out->regs_read, out->regs_read_count, X86_REG_ESI, rsi); replace_register(out->regs_write, out->regs_write_count, X86_REG_ESI, rsi); }
                if (di || both) { replace_register(out->regs_read, out->regs_read_count, X86_REG_EDI, rdi); replace_register(out->regs_write, out->regs_write_count, X86_REG_EDI, rdi); }
            }
            // (a rep, repe or repne prefix reads and writes the count register: X86_lockrep's add_cx)
            if (t.mnemonic.compare(0, 4, "rep ") == 0 || t.mnemonic.compare(0, 5, "repe ") == 0 || t.mnemonic.compare(0, 6, "repne ") == 0) {
                const unsigned cx = bits == 16 ? X86_REG_CX : bits == 32 ? X86_REG_ECX : X86_REG_RCX;
                if (out->regs_read_count < MAX_IMPL_R_REGS) out->regs_read[out->regs_read_count++] = static_cast<std::uint16_t>(cx);
                if (out->regs_write_count < MAX_IMPL_W_REGS) out->regs_write[out->regs_write_count++] = static_cast<std::uint16_t>(cx);
            }
            goto groups;
        }
    }
    {
    // (no form: what the description says the instruction reads and writes besides its register operands)
    std::vector<unsigned> named;
    for (unsigned i = 0; i < x.op_count; ++i)
        if (x.operands[i].type == X86_OP_REG) named.push_back(x.operands[i].reg);
    const auto named_has = [&](unsigned id) { return std::find(named.begin(), named.end(), id) != named.end(); };
    for (const RegisterUse& u : d.reads) {
        const unsigned id = capstone_register(u.name);
        if (id != 0 && !named_has(id)) add_unique(out->regs_read, out->regs_read_count, MAX_IMPL_R_REGS, id);
    }
    for (const RegisterUse& u : d.writes) {
        const unsigned id = capstone_register(u.name);
        if (id == X86_REG_IP || id == X86_REG_EIP || id == X86_REG_RIP) continue;   // (Capstone lists no write of the instruction pointer)
        if (id != 0 && !named_has(id)) add_unique(out->regs_write, out->regs_write_count, MAX_IMPL_W_REGS, id);
    }
    {
        std::string m = t.mnemonic;
        if (const std::size_t sp = m.rfind(' '); sp != std::string::npos) m = m.substr(sp + 1);
        const unsigned ip = bits == 64 ? X86_REG_RIP : bits == 32 ? X86_REG_EIP : X86_REG_IP;
        const unsigned sp_reg = bits == 64 ? X86_REG_RSP : bits == 32 ? X86_REG_ESP : X86_REG_SP;
        // Capstone's tables: a call reads the instruction pointer (it pushes it), leave reads the stack pointer it sets
        if ((m == "call" || m == "lcall") && (e.op == 0xe8 || e.op == 0x9a)) add_unique(out->regs_read, out->regs_read_count, MAX_IMPL_R_REGS, ip);
        if (m == "leave") add_unique(out->regs_read, out->regs_read_count, MAX_IMPL_R_REGS, sp_reg);
    }
    }

groups:
    std::string base = t.mnemonic;
    if (const std::size_t sp = base.rfind(' '); sp != std::string::npos) base = base.substr(sp + 1);
    const auto group = [&](unsigned g) { if (out->groups_count < MAX_NUM_GROUPS) out->groups[out->groups_count++] = static_cast<std::uint8_t>(g); };
    const Flow flow = d.instruction.flow;
    const bool relative = e.op == 0xe8 || e.op == 0xe9 || e.op == 0xeb || (e.op >= 0x70 && e.op <= 0x7f) || (e.op >= 0xe0 && e.op <= 0xe3) ||
                          (e.op == 0x0f && e.opcode + 1 < length && (bytes[e.opcode + 1] & 0xf0) == 0x80);
    if (base == "ret" || base == "retf" || base == "retn") group(CS_GRP_RET);
    else if (base.compare(0, 4, "iret") == 0) group(CS_GRP_IRET);
    else if (base == "int" || base == "int3" || base == "int1" || base == "into") group(CS_GRP_INT);
    else if (flow == Flow::Call || flow == Flow::CallIndirect || base == "call" || base == "lcall") group(CS_GRP_CALL);
    else if (base[0] == 'j' || base.compare(0, 4, "loop") == 0 || base == "ljmp") group(CS_GRP_JUMP);
    if (relative && (out->groups_count != 0)) group(CS_GRP_BRANCH_RELATIVE);
    static const char* const privileged[] = {"hlt", "lgdt", "lidt", "lldt", "ltr", "lmsw", "clts", "invd", "wbinvd", "wbnoinvd", "invlpg", "rdmsr",
                                             "wrmsr", "swapgs", "sysexit", "sysret", "in", "out", "insb", "insw", "insd", "outsb", "outsw", "outsd",
                                             "cli", "sti", "invpcid", "lar", "lsl"};
    for (const char* p : privileged) if (base == p) group(CS_GRP_PRIVILEGE);
}

void registers_accessed(const cs_detail& detail, std::uint16_t* read, std::uint8_t* read_count, std::uint16_t* written,
                        std::uint8_t* written_count) {
    *read_count = 0;
    *written_count = 0;
    // (Capstone's X86_reg_access: the implicit ones as they are, then the operands' not yet listed)
    for (unsigned i = 0; i < detail.regs_read_count && *read_count < 64; ++i) read[(*read_count)++] = detail.regs_read[i];
    for (unsigned i = 0; i < detail.regs_write_count && *written_count < 64; ++i) written[(*written_count)++] = detail.regs_write[i];
    const cs_x86& x = detail.x86;
    for (unsigned i = 0; i < x.op_count; ++i) {
        const cs_x86_op& op = x.operands[i];
        if (op.type == X86_OP_REG) {
            if (op.access & CS_AC_READ) add_unique(read, *read_count, 64, op.reg);
            if (op.access & CS_AC_WRITE) add_unique(written, *written_count, 64, op.reg);
        } else if (op.type == X86_OP_MEM) {
            if (op.mem.segment != X86_REG_INVALID && *read_count < 64) read[(*read_count)++] = static_cast<std::uint16_t>(op.mem.segment);
            add_unique(read, *read_count, 64, op.mem.base);
            add_unique(read, *read_count, 64, op.mem.index);
        }
    }
}

unsigned instruction_id(std::string_view name) {
    const auto& n = names();
    const auto it = n.insn_ids.find(std::string(name));
    return it == n.insn_ids.end() ? 0 : it->second;
}

const char* instruction_name(unsigned id) { return id < names().insn_names.size() ? names().insn_names[id] : nullptr; }

unsigned register_id(std::string_view name) {
    const auto& n = names();
    const auto it = n.reg_ids.find(std::string(name));
    return it == n.reg_ids.end() ? 0 : it->second;
}

const char* register_name(unsigned id) { return id < names().reg_names.size() ? names().reg_names[id] : nullptr; }

unsigned register_size(unsigned id, bool mode64) {
    const auto& n = names();
    if (id >= n.size32.size()) return 0;
    return mode64 ? n.size64[id] : n.size32[id];
}

}  // namespace cb::decompile::sleigh::capstone_x86
