// decompile/engine/capstone_ppc.cc -- PowerPC (32 and 64-bit, big-endian) read by the SLEIGH reader, printed as Capstone 5.0.7 prints it
// (capstone_risc.hh).
//
// The description says which instruction a word is; the text is Capstone's. Where Capstone writes an instruction its own way (its
// simplified mnemonics: mr, li, slwi, the trap and branch names, the SPR moves) the text is made from the word's fields as Capstone's
// printer (arch/PowerPC/PPCInstPrinter.c and its generated alias table) makes it; every other instruction keeps the description's
// mnemonic and operands, written with Capstone's numbers (decimal up to 9, hex above) and register names. Capstone's own oddities are
// kept, as a caller comparing with Capstone expects them: a conditional branch with a zero displacement prints no target, a bclr or bcctr
// with a nonzero BH field prints BH as a target, a negative branch target in 32-bit mode is printed as a 64-bit number.
#include "decompile/engine/capstone_risc_parts.hh"

#include <capstone/capstone.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cb::decompile::sleigh::capstone_risc::ppc {

namespace {

#include "decompile/engine/capstone_ppc_tables.inc"

// ---- Capstone's numbers -----------------------------------------------------------------------------------------------------

std::string hex_or_decimal(std::uint64_t v) {
    char b[24];
    std::snprintf(b, sizeof b, v > 9 ? "0x%llx" : "%llu", static_cast<unsigned long long>(v));
    return b;
}

// printInt32: a signed value, its magnitude in hex above 9
std::string int32_text(std::int32_t v) {
    if (v >= 0) return hex_or_decimal(static_cast<std::uint32_t>(v));
    const std::uint32_t magnitude = v == INT32_MIN ? 0x80000000u : static_cast<std::uint32_t>(-v);
    return "-" + hex_or_decimal(magnitude);
}

// ---- the word's fields ------------------------------------------------------------------------------------------------------

struct Word {
    std::uint32_t w;
    unsigned primary() const { return w >> 26; }
    unsigned rt() const { return (w >> 21) & 31; }   // RT, RS, BO, TO, BF<<2|L
    unsigned ra() const { return (w >> 16) & 31; }   // RA, BI
    unsigned rb() const { return (w >> 11) & 31; }   // RB, SH, BH
    unsigned mb() const { return (w >> 6) & 31; }
    unsigned me() const { return (w >> 1) & 31; }
    unsigned xo10() const { return (w >> 1) & 0x3ff; }
    bool rc() const { return (w & 1) != 0; }
    std::int32_t si() const { return static_cast<std::int16_t>(w & 0xffff); }
    std::uint32_t ui() const { return w & 0xffff; }
};

std::string gpr(unsigned n) { return "r" + std::to_string(n); }

const char* const kConditions[4] = {"lt", "gt", "eq", "so"};
const char* const kNegated[4] = {"ge", "le", "ne", "ns"};

// A condition register bit as a decrementing branch names it: "eq" in cr0, "4*cr3+eq" in another field.
std::string cr_bit(unsigned bi) {
    if (bi < 4) return kConditions[bi];
    return "4*cr" + std::to_string(bi >> 2) + "+" + kConditions[bi & 3];
}

// ---- detail, kept as the text is made ---------------------------------------------------------------------------------------

struct Built {
    Printed text;
    std::vector<cs_ppc_op> operands;
    ppc_bc bc = PPC_BC_INVALID;
    bool printed = false;
    // Capstone's internal instruction (kOpcodes): its registers and groups, and its number unless the text is one of Capstone's aliases
    // (then the number is the alias's name's). Empty: the mnemonic is the internal instruction's name.
    std::string opcode;
    bool alias = false;
    bool own_detail = false;   // the registers and groups below, not the internal instruction's
    std::vector<std::uint16_t> reads, writes;
    std::vector<std::uint8_t> groups;
};

unsigned register_number(std::string_view name) {
    static const std::unordered_map<std::string_view, unsigned> by_name = [] {
        std::unordered_map<std::string_view, unsigned> m;
        for (const Named& r : kRegisterNames) m.emplace(r.name, r.id);
        return m;
    }();
    const auto it = by_name.find(name);
    return it == by_name.end() ? 0 : it->second;
}

unsigned instruction_number(std::string_view name) {
    static const std::unordered_map<std::string_view, unsigned> by_name = [] {
        std::unordered_map<std::string_view, unsigned> m;
        for (unsigned i = 1; i < std::size(kInstructionNames); ++i) m.emplace(kInstructionNames[i], i);
        return m;
    }();
    const auto it = by_name.find(name);
    return it == by_name.end() ? 0 : it->second;
}

// The internal instruction by name: as written, else the 32-bit variant LLVM numbers (add4, add4.), else the 64-bit one.
const Opcode* opcode_of(std::string_view name) {
    static const std::unordered_map<std::string_view, const Opcode*> by_name = [] {
        std::unordered_map<std::string_view, const Opcode*> m;
        for (const Opcode& o : kOpcodes) m.emplace(o.name, &o);
        return m;
    }();
    if (const auto it = by_name.find(name); it != by_name.end()) return it->second;
    const bool dot = !name.empty() && name.back() == '.';
    const std::string_view stem = dot ? name.substr(0, name.size() - 1) : name;
    for (const char* width : {"4", "8"}) {
        const std::string candidate = std::string(stem) + width + (dot ? "." : "");
        if (const auto it = by_name.find(candidate); it != by_name.end()) return it->second;
    }
    return nullptr;
}

void add_reg(Built& b, std::string_view name) {
    cs_ppc_op o{};
    o.type = PPC_OP_REG;
    o.reg = static_cast<ppc_reg>(register_number(name));
    b.operands.push_back(o);
}

void add_imm(Built& b, std::int64_t v) {
    cs_ppc_op o{};
    o.type = PPC_OP_IMM;
    o.imm = v;
    b.operands.push_back(o);
}

void add_mem(Built& b, std::string_view base, std::int32_t disp) {
    cs_ppc_op o{};
    o.type = PPC_OP_MEM;
    o.mem.base = static_cast<ppc_reg>(base.empty() ? 0 : register_number(base));
    o.mem.disp = disp;
    b.operands.push_back(o);
}

void set(Built& b, std::string mnemonic, std::string op_str, std::string opcode = {}, bool alias = false) {
    b.text.mnemonic = std::move(mnemonic);
    b.text.op_str = std::move(op_str);
    b.opcode = std::move(opcode);
    b.alias = alias;
    b.printed = true;
}

// ---- branches ----------------------------------------------------------------------------------------------------------------

// The target of a branch whose displacement field (in words) is `field` of `bits` bits, as Capstone prints it: 32-bit arithmetic, then
// the address added as a 64-bit number (so a target below zero prints as 0xffffffff...).
std::uint64_t branch_target(std::uint32_t field, unsigned bits, bool absolute, std::uint64_t address) {
    const std::int64_t words = static_cast<std::int64_t>(static_cast<std::int64_t>(field) << (64 - bits)) >> (64 - bits);
    std::int64_t imm = static_cast<std::int32_t>(static_cast<std::uint32_t>(words * 4));
    if (!absolute) imm += static_cast<std::int64_t>(address);
    return static_cast<std::uint64_t>(imm);
}

// b, ba, bl, bla
void unconditional_branch(Built& b, Word w, std::uint64_t address) {
    const bool aa = (w.w >> 1) & 1, lk = w.w & 1;
    const std::uint64_t target = branch_target((w.w >> 2) & 0xffffff, 24, aa, address);
    set(b, std::string("b") + (lk ? "l" : "") + (aa ? "a" : ""), hex_or_decimal(target));
    add_imm(b, static_cast<std::int64_t>(target));
}

// bc, bclr, bcctr and their simplified forms, as printAliasBcc and the BCC aliases write them. `suffix` is "" (bc), "lr" or "ctr";
// `target` is what Capstone prints as the target (bc's displacement; bclr's and bcctr's BH field), absent when it is zero.
void conditional_branch(Built& b, Word w, std::string_view suffix, bool absolute, std::optional<std::uint64_t> target) {
    const unsigned bo = w.rt(), bi = w.ra();
    const bool lk = w.w & 1;
    // Capstone decodes bc with BO 16, 18 or 24-27 and BI 0 as its own bdnz and bdz instructions: no RM read, and bclrl's link not written
    const bool dedicated = bi == 0 && (bo == 16 || bo == 18 || (bo >= 24 && bo <= 27));
    b.own_detail = true;
    b.groups = {PPC_GRP_JUMP};
    if (suffix.empty()) {
        b.reads = dedicated ? std::vector<std::uint16_t>{PPC_REG_CTR} : std::vector<std::uint16_t>{PPC_REG_CTR, PPC_REG_RM};
        if (dedicated && lk) b.reads = {PPC_REG_CTR, PPC_REG_RM};
        b.writes = lk && !dedicated ? std::vector<std::uint16_t>{PPC_REG_LR, PPC_REG_CTR} : std::vector<std::uint16_t>{PPC_REG_CTR};
    } else {
        b.reads = {PPC_REG_CTR, PPC_REG_LR, PPC_REG_RM};
        b.writes = lk && !(dedicated && suffix == "lr") ? std::vector<std::uint16_t>{PPC_REG_LR, PPC_REG_CTR} : std::vector<std::uint16_t>{PPC_REG_CTR};
    }
    const std::string tail = std::string(suffix) + (lk ? "l" : "") + (absolute ? "a" : "");
    std::string mnemonic = "b", ops;
    bool crbit_operand = false, field_operand = false;
    unsigned hint = 0;   // 1: '+', 2: '-'
    if (bo <= 3 || (bo >= 8 && bo <= 11)) {
        mnemonic += (bo & 8) ? ((bo & 2) ? "dzt" : "dnzt") : ((bo & 2) ? "dzf" : "dnzf");
        crbit_operand = true;
    } else if (bo <= 7 || (bo >= 12 && bo <= 15)) {
        mnemonic += (bo & 8) ? kConditions[bi & 3] : kNegated[bi & 3];
        hint = (bo & 3) == 2 ? 2 : (bo & 3) == 3 ? 1 : 0;
        field_operand = bi >= 4;
    } else {
        mnemonic += (bo & 2) ? "dz" : "dnz";
        hint = (bo == 24 || bo == 26) ? 2 : (bo == 25 || bo == 27) ? 1 : 0;
    }
    mnemonic += tail;
    if (hint == 1) mnemonic += '+';
    if (hint == 2) mnemonic += '-';
    static constexpr ppc_bc kBc[4] = {PPC_BC_LT, PPC_BC_GT, PPC_BC_EQ, PPC_BC_UN};
    static constexpr ppc_bc kBcNegated[4] = {PPC_BC_GE, PPC_BC_LE, PPC_BC_NE, PPC_BC_NU};
    if (crbit_operand) {
        ops = cr_bit(bi);
        // the CR bit register: cr0's by its own number, another field's as the decoder gave it (Capstone's crNcc)
        static const char* const kBitNames[4] = {"lt", "gt", "eq", "un"};
        add_reg(b, "cr" + std::to_string(bi >> 2) + kBitNames[bi & 3]);
        b.bc = kBc[bi & 3];
    } else if (field_operand) {
        ops = "cr" + std::to_string(bi >> 2);
        add_reg(b, ops);
    }
    if (!crbit_operand && bo >= 4 && bo <= 15 && !(bo >= 8 && bo <= 11)) b.bc = (bo & 8) ? kBc[bi & 3] : kBcNegated[bi & 3];
    if (target) {
        ops += (ops.empty() ? "" : ", ") + hex_or_decimal(*target);
        add_imm(b, static_cast<std::int64_t>(*target));
    }
    const std::string op = suffix.empty() ? std::string("gbc") + (lk ? "l" : "") + (absolute ? "a" : "") : "gbc" + std::string(suffix) + (lk ? "l" : "");
    set(b, mnemonic, ops, op, true);
}

// ---- traps -------------------------------------------------------------------------------------------------------------------

const char* trap_condition(unsigned to) {
    switch (to) {
        case 16: return "lt";
        case 4: return "eq";
        case 8: return "gt";
        case 24: return "ne";
        case 2: return "llt";
        case 1: return "lgt";
        case 31: return "u";
    }
    return nullptr;
}

// ---- rotates ----------------------------------------------------------------------------------------------------------------

void rotate_word(Built& b, Word w) {
    const std::string dot = w.rc() ? "." : "";
    const std::string ra = gpr(w.ra()), rs = gpr(w.rt());
    const unsigned sh = w.rb(), mb = w.mb(), me = w.me();
    auto three = [&](const char* m, unsigned n) {
        set(b, m + dot, ra + ", " + rs + ", " + hex_or_decimal(n), "rlwinm" + dot, true);
        add_reg(b, ra), add_reg(b, rs), add_imm(b, n);
    };
    if (w.primary() == 21) {   // rlwinm
        if (!w.rc() && mb == 0 && me == 31 - sh) return three("slwi", sh);   // (Capstone: slwi and srwi for rlwinm only, not rlwinm.)
        if (!w.rc() && mb == 32 - sh && me == 31) return three("srwi", 32 - sh);
        if (mb == 0 && me == 31) return three("rotlwi", sh);
        if (sh == 0 && me == 31) return three("clrlwi", mb);
        set(b, "rlwinm" + dot, ra + ", " + rs + ", " + hex_or_decimal(sh) + ", " + hex_or_decimal(mb) + ", " + hex_or_decimal(me));
        add_reg(b, ra), add_reg(b, rs), add_imm(b, sh), add_imm(b, mb), add_imm(b, me);
        return;
    }
    if (w.primary() == 23) {   // rlwnm
        const std::string rb = gpr(w.rb());
        if (mb == 0 && me == 31) {
            set(b, "rotlw" + dot, ra + ", " + rs + ", " + rb, "rlwnm" + dot, true);
            add_reg(b, ra), add_reg(b, rs), add_reg(b, rb);
            return;
        }
        set(b, "rlwnm" + dot, ra + ", " + rs + ", " + rb + ", " + hex_or_decimal(mb) + ", " + hex_or_decimal(me));
        add_reg(b, ra), add_reg(b, rs), add_reg(b, rb), add_imm(b, mb), add_imm(b, me);
        return;
    }
    // rlwimi
    set(b, "rlwimi" + dot, ra + ", " + rs + ", " + hex_or_decimal(sh) + ", " + hex_or_decimal(mb) + ", " + hex_or_decimal(me));
    add_reg(b, ra), add_reg(b, rs), add_imm(b, sh), add_imm(b, mb), add_imm(b, me);
}

// rldicl, rldicr, rldic, rldimi (MD form) and rldcl, rldcr (MDS form)
bool rotate_doubleword(Built& b, Word w) {
    const std::string dot = w.rc() ? "." : "";
    const std::string ra = gpr(w.ra()), rs = gpr(w.rt());
    const unsigned sh = w.rb() | ((w.w >> 1) & 1) << 5;
    const unsigned m6 = ((w.w >> 6) & 31) | ((w.w >> 5) & 1) << 5;   // mb or me, its high bit stored last
    const unsigned form = (w.w >> 2) & 7;
    static const char* const kForms[4] = {"rldicl", "rldicr", "rldic", "rldimi"};
    const std::string opcode = form < 4 ? kForms[form] + dot : std::string();
    auto three = [&](const char* m, unsigned n) {
        set(b, m + dot, ra + ", " + rs + ", " + hex_or_decimal(n), opcode, true);
        add_reg(b, ra), add_reg(b, rs), add_imm(b, n);
    };
    auto four = [&](const char* m) {
        set(b, m + dot, ra + ", " + rs + ", " + hex_or_decimal(sh) + ", " + hex_or_decimal(m6));
        add_reg(b, ra), add_reg(b, rs), add_imm(b, sh), add_imm(b, m6);
    };
    switch (form) {
        case 0:   // rldicl
            if (m6 == 0) return three("rotldi", sh), true;
            if (sh == 0) return three("clrldi", m6), true;
            return four("rldicl"), true;
        case 1:   // rldicr
            if (63 - sh == m6 && dot.empty()) return three("sldi", sh), true;   // (Capstone: sldi for rldicr only, not rldicr.)
            return four("rldicr"), true;
        case 2: return four("rldic"), true;
        case 3: return four("rldimi"), true;
        case 4:
        case 5: {
            if (((w.w >> 1) & 15) != 8 && ((w.w >> 1) & 15) != 9) return false;
            const std::string rb = gpr(w.rb());
            const bool right = (w.w >> 1) & 1;
            if (!right && m6 == 0) {
                set(b, "rotld" + dot, ra + ", " + rs + ", " + rb, "rldcl" + dot, true);
                add_reg(b, ra), add_reg(b, rs), add_reg(b, rb);
                return true;
            }
            set(b, std::string(right ? "rldcr" : "rldcl") + dot, ra + ", " + rs + ", " + rb + ", " + hex_or_decimal(m6));
            add_reg(b, ra), add_reg(b, rs), add_reg(b, rb), add_imm(b, m6);
            return true;
        }
    }
    return false;
}

// ---- special purpose registers -----------------------------------------------------------------------------------------------

// Capstone's names for a special purpose register moved to (mt) or from (mf): its alias table's, and the link and count registers its decoder
// reads as instructions of their own. The BATs are named with their number as an operand ("mtdbatu 2, r3"): `bat` gets it.
const char* spr_name(unsigned spr, bool to, int& bat) {
    bat = -1;
    if (spr >= 528 && spr <= 543) {
        bat = static_cast<int>((spr - 528) / 2 % 4);
        static const char* const kBats[4] = {"ibatu", "ibatl", "dbatu", "dbatl"};
        return kBats[(spr - 528) / 8 * 2 + (spr & 1)];
    }
    switch (spr) {
        case 1: return "xer";
        case 4: return to ? nullptr : "rtcu";
        case 5: return to ? nullptr : "rtcl";
        case 8: return "lr";
        case 9: return "ctr";
        case 17: return "dscr";
        case 18: return "dsisr";
        case 19: return "dar";
        case 28: return "cfar";
        case 29: return "amr";
        case 48: return "pid";
        case 256: return "vrsave";
        case 280: return to ? nullptr : "asr";
        case 284: return to ? "tbl" : nullptr;
        case 285: return to ? "tbu" : nullptr;
        case 287: return to ? nullptr : "pvr";
        case 512: return "spefscr";
        case 980: return "esr";
        case 981: return "dear";
        case 986: return "tcr";
        case 988: return "tbhi";
        case 989: return "tblo";
        case 990: return "srr2";
        case 991: return "srr3";
        case 1018: return "dccr";
        case 1019: return "iccr";
    }
    return nullptr;
}

// A condition register bit as Capstone names it outside the branches: "cr1eq", with "un" for the summary-overflow bit.
std::string cr_bit_register(unsigned bit) {
    static const char* const kNames[4] = {"lt", "gt", "eq", "un"};
    return "cr" + std::to_string(bit >> 2) + kNames[bit & 3];
}

// ---- the description's text, in Capstone's spelling --------------------------------------------------------------------------

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> split_operands(std::string_view s) {
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    for (char c : s) {
        if (c == '(') ++depth;
        if (c == ')') --depth;
        if (c == ',' && depth == 0) {
            parts.push_back(cur);
            cur.clear();
            continue;
        }
        if (c != ' ') cur += c;
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

bool parse_number(std::string_view s, std::int64_t& v) {
    bool negative = false;
    if (!s.empty() && s[0] == '-') negative = true, s.remove_prefix(1);
    if (s.empty()) return false;
    std::uint64_t value = 0;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        for (char c : s.substr(2)) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
            value = value * 16 + static_cast<unsigned>(std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : std::tolower(c) - 'a' + 10);
        }
    } else {
        for (char c : s) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
            value = value * 10 + static_cast<unsigned>(c - '0');
        }
    }
    v = negative ? -static_cast<std::int64_t>(value) : static_cast<std::int64_t>(value);
    return true;
}

std::string number_text(std::int64_t v) {
    if (v < 0 && v >= INT32_MIN) return int32_text(static_cast<std::int32_t>(v));
    return hex_or_decimal(static_cast<std::uint64_t>(v));
}

// A register as Capstone names it: a VSX register above 31 is the vector register it overlaps; the description's name of a vector
// register's doubleword ("vr7_64_0") is the vector register.
std::string register_text(const std::string& r) {
    if (r.size() > 2 && r[0] == 'v' && r[1] == 'r' && r.find('_') != std::string::npos) return "v" + r.substr(2, r.find('_') - 2);
    if (r.size() > 2 && r[0] == 'v' && r[1] == 's') {
        const int n = std::atoi(r.c_str() + 2);
        if (n >= 32) return "v" + std::to_string(n - 32);
    }
    return r;
}

// The operands whose register Capstone names otherwise than by the rule in generic() (scalar VSX "xs*" and the indexed "lxs*x"/"stxs*x"
// name vs0-31 f0-31, the rest vs0-31): its decoder reads them as another register class. Read from Capstone 5.0.7 on random words.
struct PrefixException {
    const char* mnemonic;
    unsigned position;
    const char* ours;
    const char* capstone;
};
constexpr PrefixException kPrefixExceptions[] = {
    {"mfvsrld", 1, "f", "vs"},   {"mtvsrdd", 0, "f", "vs"},  {"mtvsrws", 0, "f", "vs"},   {"xscmpeqdp", 0, "f", "vs"},
    {"xscmpgedp", 0, "f", "vs"}, {"xscmpgtdp", 0, "f", "vs"}, {"xscvdpspn", 0, "f", "vs"}, {"xscvspdpn", 1, "f", "vs"},
    {"xsiexpdp", 0, "f", "vs"},  {"xsiexpqp", 2, "v", "f"},  {"xsmaxcdp", 0, "f", "vs"},  {"xsmaxjdp", 0, "f", "vs"},
    {"xsmincdp", 0, "f", "vs"},  {"xsminjdp", 0, "f", "vs"}, {"xxextractuw", 0, "vs", "f"},
};

bool is_register(const std::string& t) {
    if (t.empty() || !std::isalpha(static_cast<unsigned char>(t[0]))) return false;
    return register_number(register_text(t)) != 0;
}

// `field_displacement`: the displacement as the word holds it, for the forms whose scaled field the description prints unscaled.
void generic(Built& b, const Detail& d, std::optional<std::int32_t> field_displacement) {
    std::string mnemonic = lower(d.instruction.mnemonic);
    // A scalar VSX instruction names its registers as the floating point registers and vector registers they overlap (LLVM's vsfrc and
    // vssrc classes): vs0-vs31 are f0-f31 (and vs32-vs63 v0-v31, as for every VSX register).
    const bool scalar = mnemonic.rfind("xs", 0) == 0 || ((mnemonic.rfind("lxs", 0) == 0 || mnemonic.rfind("stxs", 0) == 0) && mnemonic.back() == 'x');
    std::string ops;
    unsigned position = 0;
    const std::vector<std::string> parts = split_operands(lower(d.instruction.operands));
    const std::size_t count = parts.size();
    // a condition register field the description writes as a number
    const bool field_first = mnemonic.rfind("xststdc", 0) == 0 || mnemonic.rfind("xscmpexp", 0) == 0;
    for (const std::string& raw : parts) {
        std::string piece;
        std::int64_t v = 0;
        const std::size_t open = raw.find('(');
        if (open != std::string::npos && raw.back() == ')') {   // d(rA)
            std::string base = raw.substr(open + 1, raw.size() - open - 2);
            std::int64_t disp = 0;
            parse_number(raw.substr(0, open), disp);
            if (field_displacement) disp = *field_displacement;
            if (base == "r0") base = "0";
            piece = number_text(disp) + "(" + base + ")";
            add_mem(b, base == "0" ? "" : base, static_cast<std::int32_t>(disp));
        } else if (parse_number(raw, v) && field_first && position == 0) {
            piece = "cr" + std::to_string(v);
            add_reg(b, piece);
        } else if (parse_number(raw, v)) {
            piece = number_text(v);
            add_imm(b, v);
        } else {
            piece = register_text(raw);
            if (scalar && raw.size() > 2 && raw[0] == 'v' && raw[1] == 's' && piece[0] == 'v' && piece[1] == 's') piece = "f" + piece.substr(2);
            // an indexed vector or VSX load or store with rA 0 reads zero, written 0 (printMemRegReg)
            const bool indexed = mnemonic.rfind("lv", 0) == 0 || mnemonic.rfind("stv", 0) == 0 || mnemonic.rfind("lx", 0) == 0 ||
                                 mnemonic.rfind("stx", 0) == 0 || ((mnemonic[0] == 'l' || mnemonic.rfind("st", 0) == 0) && mnemonic.back() == 'x');
            if (indexed && raw == "r0" && position + 2 == count) piece = "0";
            const std::size_t digits = piece.find_first_of("0123456789");
            if (digits != std::string::npos)
                for (const PrefixException& e : kPrefixExceptions)
                    if (mnemonic == e.mnemonic && position == e.position && piece.compare(0, digits, e.ours) == 0 && std::strlen(e.ours) == digits)
                        piece = e.capstone + piece.substr(digits);
            if (is_register(raw)) add_reg(b, piece);
        }
        ops += (ops.empty() ? "" : ", ") + piece;
        ++position;
    }
    set(b, mnemonic, ops);
}

// ---- the instruction ---------------------------------------------------------------------------------------------------------

// A vector register that VSX reads as the vector registers' half of its 64 (vor's vA ... written v0-v31).
std::string vr(unsigned n) { return "v" + std::to_string(n); }

Built build(const Detail& d, const std::uint8_t* bytes, std::uint64_t address, bool is64) {
    Built b;
    if (d.instruction.length != 4) {
        b.text.ok = false;
        return b;
    }
    const Word w{static_cast<std::uint32_t>(bytes[0]) << 24 | bytes[1] << 16 | bytes[2] << 8 | bytes[3]};
    const unsigned op = w.primary();
    const std::string dot = w.rc() ? "." : "";
    switch (op) {
        case 18: unconditional_branch(b, w, address); break;
        case 16: {
            const bool aa = (w.w >> 1) & 1;
            const std::uint32_t bd = (w.w >> 2) & 0x3fff;
            std::optional<std::uint64_t> target;
            const bool dedicated = w.ra() == 0 && (w.rt() == 16 || w.rt() == 18 || (w.rt() >= 24 && w.rt() <= 27));
            if (bd != 0 || dedicated) target = branch_target(bd, 14, aa, address);   // (bdnz and bdz print a zero displacement too)
            conditional_branch(b, w, "", aa, target);
            break;
        }
        case 63:
            if (w.xo10() == 38 || w.xo10() == 70) {   // mtfsb1, mtfsb0: the FPSCR bit by number
                set(b, std::string(w.xo10() == 38 ? "mtfsb1" : "mtfsb0") + dot, hex_or_decimal(w.rt()));
                add_imm(b, w.rt());
            }
            break;
        case 60:
            if ((((w.w >> 3) & 0xff) == 0xd0 || ((w.w >> 3) & 0xff) == 0xf0) && w.ra() == w.rb() && ((w.w >> 2) & 1) == ((w.w >> 1) & 1)) {
                // xvcpsgnsp, xvcpsgndp with the same source twice: xvmovsp, xvmovdp
                auto vsx = [](unsigned n) { return n < 32 ? "vs" + std::to_string(n) : "v" + std::to_string(n - 32); };
                const std::string xt = vsx(w.rt() | (w.w & 1) << 5), xb = vsx(w.rb() | ((w.w >> 1) & 1) << 5);
                const bool dp = ((w.w >> 3) & 0xff) == 0xf0;
                set(b, dp ? "xvmovdp" : "xvmovsp", xt + ", " + xb, dp ? "xvcpsgndp" : "xvcpsgnsp", true);
                add_reg(b, xt), add_reg(b, xb);
                break;
            }
            if (lower(d.instruction.mnemonic) == "xxpermdi" || lower(d.instruction.mnemonic) == "xxsldwi") {   // XO bit 21 is reserved
                if ((w.w >> 10) & 1) {
                    b.text.ok = false;
                    return b;
                }
                if (((w.w >> 3) & 0x1f) == 10) {   // xxpermdi and its aliases
                    auto vsx = [](unsigned n) { return n < 32 ? "vs" + std::to_string(n) : "v" + std::to_string(n - 32); };
                    const unsigned t = w.rt() | (w.w & 1) << 5, a = w.ra() | ((w.w >> 2) & 1) << 5, c = w.rb() | ((w.w >> 1) & 1) << 5;
                    const unsigned dm = (w.w >> 8) & 3;
                    const std::string xt = vsx(t), xa = vsx(a), xb = vsx(c);
                    if (a == c && dm == 0) set(b, "xxspltd", xt + ", " + xa + ", 0", "xxpermdi", true), add_reg(b, xt), add_reg(b, xa), add_imm(b, 0);
                    else if (a == c && dm == 3) set(b, "xxspltd", xt + ", " + xa + ", 1", "xxpermdi", true), add_reg(b, xt), add_reg(b, xa), add_imm(b, 1);
                    else if (a == c && dm == 2) set(b, "xxswapd", xt + ", " + xa, "xxpermdi", true), add_reg(b, xt), add_reg(b, xa);
                    else if (dm == 0) set(b, "xxmrghd", xt + ", " + xa + ", " + xb, "xxpermdi", true), add_reg(b, xt), add_reg(b, xa), add_reg(b, xb);
                    else if (dm == 3) set(b, "xxmrgld", xt + ", " + xa + ", " + xb, "xxpermdi", true), add_reg(b, xt), add_reg(b, xa), add_reg(b, xb);
                }
            }
            break;
        case 17:   // sc LEV
            if ((w.w & 0x3) == 2) {
                const unsigned lev = (w.w >> 5) & 0x7f;
                if (lev == 0) set(b, "sc", "", "sc", true);
                else set(b, "sc", hex_or_decimal(lev)), add_imm(b, lev);
            }
            break;
        case 19:
            if (((w.w >> 1) & 31) == 2) {   // addpcis rD, D: D as its three fields hold it, unshifted
                const unsigned dv = ((w.w >> 6) & 0x3ff) << 6 | ((w.w >> 16) & 31) << 1 | (w.w & 1);
                if (dv == 0) set(b, "lnia", gpr(w.rt()), "addpcis", true), add_reg(b, gpr(w.rt()));
                else set(b, "addpcis", gpr(w.rt()) + ", " + hex_or_decimal(dv)), add_reg(b, gpr(w.rt())), add_imm(b, dv);
                break;
            }
            if (const char* logic = [&]() -> const char* {
                    switch (w.xo10()) {
                        case 257: return "crand";
                        case 129: return "crandc";
                        case 289: return "creqv";
                        case 225: return "crnand";
                        case 33: return "crnor";
                        case 449: return "cror";
                        case 417: return "crorc";
                        case 193: return "crxor";
                    }
                    return nullptr;
                }()) {
                const unsigned bt = w.rt(), ba = w.ra(), bb = w.rb();
                const std::string t = cr_bit_register(bt), a = cr_bit_register(ba), c = cr_bit_register(bb);
                const std::string name = logic;
                if (name == "crxor" && bt == ba && ba == bb) set(b, "crclr", t, name, true), add_reg(b, t);
                else if (name == "creqv" && bt == ba && ba == bb) set(b, "crset", t, name, true), add_reg(b, t);
                else if (name == "cror" && ba == bb) set(b, "crmove", t + ", " + a, name, true), add_reg(b, t), add_reg(b, a);
                else if (name == "crnor" && ba == bb) set(b, "crnot", t + ", " + a, name, true), add_reg(b, t), add_reg(b, a);
                else set(b, name, t + ", " + a + ", " + c), add_reg(b, t), add_reg(b, a), add_reg(b, c);
                break;
            }
            if (w.xo10() == 16 || w.xo10() == 528) {
                const bool lr = w.xo10() == 16;
                if (w.rt() == 20 && w.ra() == 0 && w.rb() == 0) {   // unconditional
                    const bool lk = w.w & 1;
                    set(b, std::string(lr ? "blr" : "bctr") + (lk ? "l" : ""), "");
                    b.own_detail = true;
                    if (lr) b.reads = {PPC_REG_LR, PPC_REG_RM};
                    else b.reads = lk ? std::vector<std::uint16_t>{PPC_REG_CTR, PPC_REG_RM} : std::vector<std::uint16_t>{PPC_REG_CTR};
                    if (lk) b.writes = {PPC_REG_LR};
                    b.groups = (lr && !lk) || (!lr && lk) ? std::vector<std::uint8_t>{PPC_GRP_MODE32, PPC_GRP_JUMP} : std::vector<std::uint8_t>{PPC_GRP_JUMP};
                    break;
                }
                std::optional<std::uint64_t> target;
                if ((w.rb() & 3) != 0) target = address + (w.rb() & 3) * 4;
                conditional_branch(b, w, lr ? "lr" : "ctr", false, target);
            }
            break;
        case 2:
        case 3: {   // tdi, twi
            const char* c = trap_condition(w.rt());
            const std::string name = op == 3 ? "tw" : "td";
            if (c != nullptr) {
                set(b, name + c + "i", gpr(w.ra()) + ", " + int32_text(w.si()), name + "i", true);
                add_reg(b, gpr(w.ra())), add_imm(b, w.si());
            } else {
                set(b, name + "i", hex_or_decimal(w.rt()) + ", " + gpr(w.ra()) + ", " + int32_text(w.si()));
                add_imm(b, w.rt()), add_reg(b, gpr(w.ra())), add_imm(b, w.si());
            }
            break;
        }
        case 14:
        case 15: {   // addi, addis
            const std::string rd = gpr(w.rt());
            if (w.ra() == 0) {
                set(b, op == 14 ? "li" : "lis", rd + ", " + int32_text(w.si()));
                add_reg(b, rd), add_imm(b, w.si());
            } else {
                set(b, op == 14 ? "addi" : "addis", rd + ", " + gpr(w.ra()) + ", " + int32_text(w.si()));
                add_reg(b, rd), add_reg(b, gpr(w.ra())), add_imm(b, w.si());
            }
            break;
        }
        case 12:
        case 13:   // addic, addic.
            set(b, op == 12 ? "addic" : "addic.", gpr(w.rt()) + ", " + gpr(w.ra()) + ", " + int32_text(w.si()));
            add_reg(b, gpr(w.rt())), add_reg(b, gpr(w.ra())), add_imm(b, w.si());
            break;
        case 24:
            if (w.w == 0x60000000) set(b, "nop", "");
            break;
        case 4:
            if ((w.w & 0x7ff) == 1156 && w.ra() == w.rb()) {   // vor vD, vA, vA
                set(b, "vmr", vr(w.rt()) + ", " + vr(w.ra()), "vor", true), add_reg(b, vr(w.rt())), add_reg(b, vr(w.ra()));
            } else if ((w.w & 0x7ff) == 1538 && w.ra() <= 1) {   // vclzlsbb, vctzlsbb rD, vB: the target is a general register
                set(b, w.ra() == 0 ? "vclzlsbb" : "vctzlsbb", gpr(w.rt()) + ", " + vr(w.rb()));
                add_reg(b, gpr(w.rt())), add_reg(b, vr(w.rb()));
            } else if ((w.w & 0x7ff) == 1284 && w.ra() == w.rb()) {   // vnor vD, vA, vA
                set(b, "vnot", vr(w.rt()) + ", " + vr(w.ra()), "vnor", true), add_reg(b, vr(w.rt())), add_reg(b, vr(w.ra()));
            }
            break;
        case 26:
            if (w.w == 0x68000000) set(b, "xnop", "", "xori", true);
            break;
        case 20:
        case 21:
        case 23: rotate_word(b, w); break;
        case 30: rotate_doubleword(b, w); break;
        case 31:
            switch (w.xo10()) {
                default:
                    if (((w.w >> 1) & 31) == 15) {   // isel rD, rA|0, rB, BC: the condition register bit by its name; no record form
                        if (w.rc()) {
                            b.text.ok = false;
                            return b;
                        }
                        const std::string bit = cr_bit_register(w.mb()), ra = w.ra() == 0 ? "0" : gpr(w.ra());
                        set(b, "isel", gpr(w.rt()) + ", " + ra + ", " + gpr(w.rb()) + ", " + bit);
                        add_reg(b, gpr(w.rt()));
                        if (w.ra() != 0) add_reg(b, ra);
                        add_reg(b, gpr(w.rb())), add_reg(b, bit);
                    }
                    break;
                case 20:
                case 52:
                case 84:
                case 116:   // lwarx, lbarx, ldarx, lharx: EH written only when set
                    if ((w.w & 1) == 0) {
                        static const char* const kNames[4] = {"lwarx", "lbarx", "ldarx", "lharx"};
                        const std::string ra = w.ra() == 0 ? "0" : gpr(w.ra());
                        set(b, kNames[(w.xo10() - 20) / 32], gpr(w.rt()) + ", " + ra + ", " + gpr(w.rb()));
                        add_reg(b, gpr(w.rt()));
                        if (w.ra() != 0) add_reg(b, ra);
                        add_reg(b, gpr(w.rb()));
                    }
                    break;
                case 246:
                case 278: {   // dcbtst, dcbt: TH last, and only when it is neither 0 nor 16 (dcbtt, dcbtstt)
                    const unsigned th = w.rt();
                    const bool st = w.xo10() == 246;
                    std::string m = st ? "dcbtst" : "dcbt";
                    if (th == 16) m += "t";
                    const std::string ra = w.ra() == 0 ? "0" : gpr(w.ra());
                    set(b, m, ra + ", " + gpr(w.rb()) + (th != 0 && th != 16 ? ", " + hex_or_decimal(th) : ""), st ? "dcbtst" : "dcbt", true);
                    if (w.ra() != 0) add_reg(b, ra);
                    add_reg(b, gpr(w.rb()));
                    if (th != 0 && th != 16) add_imm(b, th);
                    break;
                }
                case 597:
                case 725:   // lswi, stswi: rA by name even when it is r0
                    set(b, w.xo10() == 597 ? "lswi" : "stswi", gpr(w.rt()) + ", " + gpr(w.ra()) + ", " + hex_or_decimal(w.rb()));
                    add_reg(b, gpr(w.rt())), add_reg(b, gpr(w.ra())), add_imm(b, w.rb());
                    break;
                case 508:   // cmpb rA, rS, rB (the description writes rS first)
                    set(b, "cmpb", gpr(w.ra()) + ", " + gpr(w.rt()) + ", " + gpr(w.rb()));
                    add_reg(b, gpr(w.ra())), add_reg(b, gpr(w.rt())), add_reg(b, gpr(w.rb()));
                    break;
                case 22:   // icbt CT, rA, rB (CT is 4 bits)
                    set(b, "icbt", hex_or_decimal((w.w >> 21) & 15) + ", " + gpr(w.ra()) + ", " + gpr(w.rb()));
                    add_imm(b, (w.w >> 21) & 15), add_reg(b, gpr(w.ra())), add_reg(b, gpr(w.rb()));
                    break;
                case 255:
                case 319:   // dcbtstep, dcbtep: TH first
                    set(b, w.xo10() == 255 ? "dcbtstep" : "dcbtep", hex_or_decimal(w.rt()) + ", " + (w.ra() == 0 ? "0" : gpr(w.ra())) + ", " + gpr(w.rb()));
                    add_imm(b, w.rt());
                    if (w.ra() != 0) add_reg(b, gpr(w.ra()));
                    add_reg(b, gpr(w.rb()));
                    break;
                case 854:   // mbar MO: MO written only when set; the bare word is eieio (an internal instruction of its own)
                    if (w.w == 0x7c0006ac) set(b, "eieio", "");
                    else if (w.rt() == 0) set(b, "mbar", "", "mbar", true);
                    else set(b, "mbar", hex_or_decimal(w.rt())), add_imm(b, w.rt());
                    break;
                case 323:
                case 451: {   // mfdcr, mtdcr: the DCR's number (mfbr0-7, mtbr0-7 for 128-135)
                    const bool to = w.xo10() == 451;
                    const unsigned dcr = w.ra() | w.rb() << 5;
                    if (dcr >= 128 && dcr <= 135) {
                        set(b, std::string(to ? "mtbr" : "mfbr") + std::to_string(dcr - 128), gpr(w.rt()), to ? "mtdcr" : "mfdcr", true);
                        add_reg(b, gpr(w.rt()));
                    } else if (to) {
                        set(b, "mtdcr", hex_or_decimal(dcr) + ", " + gpr(w.rt())), add_imm(b, dcr), add_reg(b, gpr(w.rt()));
                    } else {
                        set(b, "mfdcr", gpr(w.rt()) + ", " + hex_or_decimal(dcr)), add_reg(b, gpr(w.rt())), add_imm(b, dcr);
                    }
                    break;
                }
                case 144:   // mtocrf: the one field FXM names, as Capstone's decoder finds it (its lowest set bit)
                    if ((w.w >> 20) & 1) {
                        const unsigned fxm = (w.w >> 12) & 0xff;
                        unsigned low = 0;
                        while (low < 8 && ((fxm >> low) & 1) == 0) ++low;
                        const unsigned field = fxm == 0 ? 0 : 7 - low;
                        set(b, "mtocrf", hex_or_decimal(0x80u >> field) + ", " + gpr(w.rt()));
                        add_imm(b, 0x80u >> field), add_reg(b, gpr(w.rt()));
                    }
                    break;
                case 1014: {   // dcbz, and dcbzl (L = 1: the 128-byte line, Xenon's); no other value of the field
                    if (w.rt() > 1) {
                        b.text.ok = false;
                        return b;
                    }
                    const std::string ra = w.ra() == 0 ? "0" : gpr(w.ra());
                    set(b, w.rt() == 1 ? "dcbzl" : "dcbz", ra + ", " + gpr(w.rb()));
                    if (w.ra() != 0) add_reg(b, ra);
                    add_reg(b, gpr(w.rb()));
                    break;
                }
                case 946:
                case 978: {   // tlbre, tlbwe: no operands, or rS, rA and WS (hi and lo for WS 0 and 1)
                    const bool we = w.xo10() == 978;
                    if (w.rt() == 0 && w.ra() == 0 && w.rb() == 0) {
                        set(b, we ? "tlbwe" : "tlbre", "");
                    } else {
                        const unsigned ws = w.rb();
                        const std::string base = we ? "tlbwe" : "tlbre";
                                // (Capstone's decoder keeps WS's low bit only: every WS is hi or lo)
                        set(b, base + ((ws & 1) == 0 ? "hi" : "lo"), gpr(w.rt()) + ", " + gpr(w.ra()), base + "2", true);
                        add_reg(b, gpr(w.rt())), add_reg(b, gpr(w.ra()));
                    }
                    break;
                }
                case 444:   // or (not or.: Capstone's mr. alias is of the 64-bit or. its decoder does not give)
                    if (w.rt() == w.rb() && !w.rc()) {
                        set(b, "mr" + dot, gpr(w.ra()) + ", " + gpr(w.rt()), "or", true);
                        add_reg(b, gpr(w.ra())), add_reg(b, gpr(w.rt()));
                    }
                    break;
                case 146:
                case 178:   // mtmsr, mtmsrd: L written only when set
                    set(b, w.xo10() == 146 ? "mtmsr" : "mtmsrd", gpr(w.rt()) + (((w.w >> 16) & 1) ? ", 1" : ""), w.xo10() == 146 ? "mtmsr" : "mtmsrd", ((w.w >> 16) & 1) == 0);
                    add_reg(b, gpr(w.rt()));
                    if ((w.w >> 16) & 1) add_imm(b, 1);
                    break;
                case 371: {   // mftb
                    const unsigned tbr = w.ra() | w.rb() << 5;
                    if (tbr == 269) set(b, "mftbu", gpr(w.rt()), "mftb", true), add_reg(b, gpr(w.rt()));
                    else set(b, "mftb", gpr(w.rt()) + ", " + hex_or_decimal(tbr)), add_reg(b, gpr(w.rt())), add_imm(b, tbr);
                    break;
                }
                case 4:
                case 68: {   // tw, td
                    const char* c = trap_condition(w.rt());
                    const std::string name = w.xo10() == 4 ? "tw" : "td";
                    if (name == "tw" && w.rt() == 31 && w.ra() == 0 && w.rb() == 0) {
                        set(b, "trap", "");   // (its own internal instruction)
                    } else if (c != nullptr) {
                        set(b, name + c, gpr(w.ra()) + ", " + gpr(w.rb()), name, true);
                        add_reg(b, gpr(w.ra())), add_reg(b, gpr(w.rb()));
                    } else {
                        set(b, name, hex_or_decimal(w.rt()) + ", " + gpr(w.ra()) + ", " + gpr(w.rb()));
                        add_imm(b, w.rt()), add_reg(b, gpr(w.ra())), add_reg(b, gpr(w.rb()));
                    }
                    break;
                }
                case 598: {   // sync L
                    const unsigned l = (w.w >> 21) & 3;
                    static const char* const kSyncs[3] = {"sync", "lwsync", "ptesync"};
                    if (l < 3) set(b, kSyncs[l], "", "sync", true);
                    else set(b, "sync", hex_or_decimal(l)), add_imm(b, l);
                    break;
                }
                case 210:   // mtsr SR, rS
                    set(b, "mtsr", hex_or_decimal((w.w >> 16) & 15) + ", " + gpr(w.rt()));
                    add_imm(b, (w.w >> 16) & 15), add_reg(b, gpr(w.rt()));
                    break;
                case 595:   // mfsr rD, SR
                    set(b, "mfsr", gpr(w.rt()) + ", " + hex_or_decimal((w.w >> 16) & 15));
                    add_reg(b, gpr(w.rt())), add_imm(b, (w.w >> 16) & 15);
                    break;
                case 339:
                case 467: {   // mfspr, mtspr
                    const bool to = w.xo10() == 467;
                    const unsigned spr = w.ra() | w.rb() << 5;
                    int bat = -1;
                    if (const char* name = spr_name(spr, to, bat)) {
                        const std::string m = std::string(to ? "mt" : "mf") + name;
                        // the link and count registers are internal instructions of their own (mflr ...), the rest aliases of mfspr/mtspr
                        const std::string internal = spr == 8 || spr == 9 ? m : std::string(to ? "mtspr" : "mfspr");
                        if (bat < 0) set(b, m, gpr(w.rt()), internal, true), add_reg(b, gpr(w.rt()));
                        else if (to) set(b, m, std::to_string(bat) + ", " + gpr(w.rt()), internal, true), add_imm(b, bat), add_reg(b, gpr(w.rt()));
                        else set(b, m, gpr(w.rt()) + ", " + std::to_string(bat), internal, true), add_reg(b, gpr(w.rt())), add_imm(b, bat);
                    } else {
                        if (to) set(b, "mtspr", hex_or_decimal(spr) + ", " + gpr(w.rt())), add_imm(b, spr), add_reg(b, gpr(w.rt()));
                        else set(b, "mfspr", gpr(w.rt()) + ", " + hex_or_decimal(spr)), add_reg(b, gpr(w.rt())), add_imm(b, spr);
                    }
                    break;
                }
            }
            break;
    }
    std::optional<std::int32_t> field_displacement;
    if ((op == 57 && (w.w & 3) >= 2) || (op == 61 && (w.w & 3) >= 2)) field_displacement = static_cast<std::int16_t>(w.w & 0xfffc);   // DS
    if (op == 61 && ((w.w & 7) == 1 || (w.w & 7) == 5)) field_displacement = static_cast<std::int16_t>(w.w & 0xfff0);              // DQ
    if (!b.printed) generic(b, d, field_displacement);
    std::string base = b.text.mnemonic;
    while (!base.empty() && (base.back() == '+' || base.back() == '-' || base.back() == '.')) base.pop_back();
    if (b.opcode.empty()) b.opcode = b.text.mnemonic;
    const Opcode* internal = opcode_of(b.opcode);
    b.text.id = b.alias ? instruction_number(base) : 0;
    if (b.text.id == 0 && internal != nullptr) b.text.id = internal->id;
    if (b.text.id == 0) b.text.id = instruction_number(base);
    // an instruction Capstone has no name for (lq, the decimal floating point, brinc ...) is not one of Capstone's: it reads nothing there
    if (internal == nullptr && b.text.id == 0) b.text.ok = false;
    // nor one of the units Capstone reads only in a mode of their own (CS_MODE_SPE, CS_MODE_QPX, CS_MODE_PS): the callers open none
    if (internal != nullptr)
        for (std::uint8_t g : internal->groups)
            if (g == PPC_GRP_SPE || g == PPC_GRP_QPX || g == PPC_GRP_PS) b.text.ok = false;
    (void)is64;
    return b;
}


}  // namespace

Printed print(const Detail& d, const std::uint8_t* bytes, std::uint64_t address, bool is64) {
    return build(d, bytes, address, is64).text;
}

void fill_detail(const Detail& d, const Printed& p, const std::uint8_t* bytes, std::uint64_t address, bool is64, cs_detail* out) {
    *out = cs_detail{};
    const Built b = build(d, bytes, address, is64);
    if (b.own_detail) {
        for (std::uint16_t r : b.reads) out->regs_read[out->regs_read_count++] = r;
        for (std::uint16_t r : b.writes) out->regs_write[out->regs_write_count++] = r;
        for (std::uint8_t g : b.groups) out->groups[out->groups_count++] = g;
    } else if (const Opcode* info = opcode_of(b.opcode)) {
        for (std::uint16_t r : info->reads)
            if (r != 0) out->regs_read[out->regs_read_count++] = r;
        for (std::uint16_t r : info->writes)
            if (r != 0) out->regs_write[out->regs_write_count++] = r;
        for (std::uint8_t g : info->groups)
            if (g != 0) out->groups[out->groups_count++] = g;
    }
    cs_ppc& ppc = out->ppc;
    ppc.bc = b.bc;
    for (const cs_ppc_op& o : b.operands)
        if (ppc.op_count < std::size(ppc.operands)) ppc.operands[ppc.op_count++] = o;
    const std::string all = p.mnemonic + " " + p.op_str;
    if (std::strchr(p.mnemonic.c_str(), '+') != nullptr || (all.find('+') != std::string::npos && all.find(".+") == std::string::npos)) ppc.bh = PPC_BH_PLUS;
    else if (std::strchr(p.mnemonic.c_str(), '-') != nullptr) ppc.bh = PPC_BH_MINUS;
    ppc.update_cr0 = std::strchr(p.mnemonic.c_str(), '.') != nullptr;
    if (!ppc.update_cr0)
        for (unsigned i = 0; i < out->regs_write_count; ++i)
            if (out->regs_write[i] == PPC_REG_CR0) ppc.update_cr0 = true;
}

const char* instruction_name(unsigned id) { return id < std::size(kInstructionNames) ? kInstructionNames[id] : nullptr; }

const char* register_name(unsigned id) {
    for (const Named& r : kRegisterNames)
        if (r.id == id) return r.name;
    return nullptr;
}

const char* group_name(unsigned id) {
    for (const Named& g : kGroupNames)
        if (g.id == id) return g.name;
    return nullptr;
}

}  // namespace cb::decompile::sleigh::capstone_risc::ppc
