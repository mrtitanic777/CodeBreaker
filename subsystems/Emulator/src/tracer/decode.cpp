// decode.cc -- Capstone, asked the questions the recorder needs (see decode.h).
#include "emulate/tracer/decode.hpp"
#include "emulate/tracer/run.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

namespace cb::emulate::tracer {

const char *const COMPARES[9] = {"cmp", "test", "sub", "and", "or", "dec", "inc", "add", "xor"};
// instructions that leave the flags alone: a compare before them still decides the jump after
static const char *const FLAGLESS[] = {"mov", "movzx", "movsx", "lea", "push", "pop", "nop", "xchg",
                                       "not", "cdq", "cwde", "cbw", "bswap"};

// One detailed decoder per thread (platforms.decoder(32, detail=True) is kept per thread too).
static csh decoder() {
    thread_local csh h = 0;
    thread_local bool opened = false;
    if (!opened) {
        csl().open(CS_ARCH_X86, CS_MODE_32, &h);
        csl().option(h, CS_OPT_DETAIL, CS_OPT_ON);
        opened = true;
    }
    return h;
}

static std::string text_of(const cs_insn &ins) {
    return std::string(cb::text::trim(std::string(ins.mnemonic) + " " + ins.op_str));
}

bool decode_one(const uint8_t *p, size_t n, uint64_t address, InsnInfo &out) {
    cs_insn *insn = nullptr;
    size_t got = csl().disasm(decoder(), p, n, address, 1, &insn);
    if (got == 0)
        return false;
    out.text = text_of(insn[0]);
    out.is_call = strcmp(insn[0].mnemonic, "call") == 0;
    out.has_target = false;
    out.target = 0;
    if (out.is_call && insn[0].detail) {
        const cs_x86 &x = insn[0].detail->x86;
        for (int i = 0; i < x.op_count; i++)
            if (x.operands[i].type == X86_OP_IMM) {
                out.has_target = true;
                out.target = uint64_t(x.operands[i].imm) & 0xFFFFFFFFull;
            }
    }
    csl().free(insn, got);
    return true;
}

void straight_run(const uint8_t *p, size_t n, uint64_t address, Straight &out) {
    out = Straight();
    cs_insn *insn = nullptr;
    size_t got = csl().disasm(decoder(), p, n, address, 0, &insn);
    size_t total = 0;
    for (size_t i = 0; i < got; i++) {
        out.addrs.push_back(insn[i].address);
        out.texts.push_back(text_of(insn[i]));
        total += insn[i].size;
        if (insn[i].size == 2 && insn[i].bytes[0] == 0 && insn[i].bytes[1] == 0)
            out.zero = true;
    }
    if (got)
        csl().free(insn, got);
    out.ok = total == n && got > 0;
}

static bool starts(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

// What the pushes before a call come to: all of them, those that save a register if a function begins `entry` bytes before the return address, and that (0: no
// function can). `replaced`: of them all, those of a register that gets another value before the call, so that the function gives it back later. `before`: what
// the function had put on the stack before them, its room for variables and the pushes above it.
struct Pushes {
    int64_t all = 0, saved = 0, replaced = 0, before = 0;
    uint64_t entry = 0;
};
static Pushes callee_pops_at(const uint8_t *before, uint64_t ret);

// What `made` says of `size` bytes of code, and of `with`: worked out once. Each run asks it again of the same calls, one in a loop at every turn, and it takes dozens of decodes.
template <class Made>
static auto once_for(const uint8_t *code, size_t size, int64_t with, Made made) -> const decltype(made()) & {
    constexpr size_t ENOUGH = 20000;
    thread_local std::unordered_map<std::string, decltype(made())> known;
    std::string key(reinterpret_cast<const char *>(code), size);
    key.append(reinterpret_cast<const char *>(&with), sizeof with);
    if (const auto it = known.find(key); it != known.end())
        return it->second;
    if (known.size() >= ENOUGH)
        known.clear();
    return known.emplace(std::move(key), made()).first->second;
}

// Whether the function that called with `pushed` bytes on the stack since it was entered began at `entry`: it is the one the run is of, or its own return
// address, above those bytes, is behind a call of it.
static bool entered(const Run *r, uint64_t entry, int64_t pushed) {
    if (entry == r->func_lo)
        return true;
    uint32_t back = 0, distance = 0;
    uint8_t call = 0;
    if (!read32(r->uc, reg(r->uc, UC_X86_REG_ESP) + 4 + uint64_t(pushed), back) || back < 5)
        return false;
    return ucl().mem_read(r->uc, back - 5, &call, 1) == UC_ERR_OK && call == 0xE8 && read32(r->uc, back - 4, distance) && uint32_t(back + distance) == uint32_t(entry);
}

// Whether what follows a call takes `given` bytes off the stack before anything else is done with it: pop ecx for four each, or add esp behind a few
// instructions that a compiler put between (lea eax,[esp+0Ch] / add esp,0Ch).
static bool removes_given(const uint8_t *after, size_t have, uint64_t ret, int64_t given) {
    cs_insn *insn = nullptr;
    const size_t got = csl().disasm(decoder(), after, have, ret, 16, &insn);
    int64_t popped = 0;
    bool removes = false;
    for (size_t k = 0; k < got && !removes; k++) {
        const char *mn = insn[k].mnemonic, *what = insn[k].op_str;
        if (!strcmp(mn, "pop") && !strcmp(what, "ecx")) {
            popped += 4;
            removes = popped == given;
        } else if (!strcmp(mn, "add") && starts(what, "esp, ")) {
            removes = strtoll(what + 5, nullptr, 0) == given - popped;
            break;
        } else if (!strcmp(mn, "push") || !strcmp(mn, "pop") || !strcmp(mn, "call") || !strcmp(mn, "leave") || starts(mn, "ret") || mn[0] == 'j' || starts(what, "esp"))
            break;
    }
    if (got)
        csl().free(insn, got);
    return removes;
}

static bool caller_removes(const Run *r, uint64_t ret, int64_t given) {
    uint8_t after[96];                         // (a compiler may put the stores that follow a call before its add esp)
    size_t have = sizeof after;
    while (have >= 24 && ucl().mem_read(r->uc, ret, after, have) != UC_ERR_OK)   // (the end of the code can be near)
        have /= 2;
    if (given == 0 || have < 24)
        return false;
    return once_for(after, have, given, [&] { return removes_given(after, have, ret, given); });
}

// What the pop ecx directly after a call take off, one for four bytes. 0: a return follows, and they may as well give up the function's own variables.
static int64_t popped_at_once(const Run *r, uint64_t ret) {
    uint8_t after[17];
    if (ucl().mem_read(r->uc, ret, after, sizeof after) != UC_ERR_OK)
        return 0;
    size_t n = 0;
    while (n < 16 && after[n] == 0x59)
        n++;
    return after[n] == 0xC3 || after[n] == 0xC2 ? 0 : 4 * int64_t(n);
}

int64_t callee_pops(const Run *r, uint64_t ret, bool removes_none) {
    uc_engine *uc = r->uc;
    uint8_t after[3], before[64];
    if (ucl().mem_read(uc, ret, after, 3) != UC_ERR_OK)
        return 0;
    if ((after[0] == 0x83 || after[0] == 0x81) && after[1] == 0xC4)   // add esp, imm: the caller's
        return 0;
    if (ret < 64)
        return 0;
    if (ucl().mem_read(uc, ret - 64, before, 64) != UC_ERR_OK) {   // the code begins behind there: no instruction is before it (int3 ends the look back)
        const uint64_t begin = (ret - 1) & ~(PAGE - 1), none = begin - (ret - 64);
        if (begin <= ret - 64 || ucl().mem_read(uc, begin, before + none, size_t(ret - begin)) != UC_ERR_OK)
            return 0;
        std::fill_n(before, size_t(none), uint8_t(0xCC));
    }
    const Pushes p = once_for(before, sizeof before, 0, [&] { return callee_pops_at(before, ret); });
    const int64_t given = p.saved && entered(r, ret - p.entry, p.all + p.before) ? p.all - p.saved : p.all;
    if (given > 64 || given == popped_at_once(r, ret) || (removes_none && (caller_removes(r, ret, given) || caller_removes(r, ret, p.all - p.replaced))))
        return 0;
    return given;
}

// A call found through a register has the register's number in `place` (Unicorn's).
static NextCall call_in(const uint8_t *code, size_t have, uint64_t from) {
    NextCall out;
    cs_insn *insn = nullptr;
    const size_t got = csl().disasm(decoder(), code, have, from, 10, &insn);
    for (size_t k = 0; k < got; k++) {
        const char *mn = insn[k].mnemonic, *what = insn[k].op_str;
        if (!strcmp(mn, "call")) {
            const uint8_t *const b = code + (insn[k].address - from);
            if (b[0] == 0xFF && b[1] == 0x15) {
                out.found = out.slot = true;
                out.place = uint32_t(little(b + 2, 4));
            } else if (b[0] == 0xFF && (b[1] == 0xD3 || b[1] == 0xD6 || b[1] == 0xD7)) {   // (call ebx, esi, edi: registers a call keeps)
                out.found = true;
                out.place = uint32_t(b[1] == 0xD3 ? UC_X86_REG_EBX : b[1] == 0xD6 ? UC_X86_REG_ESI : UC_X86_REG_EDI);
            }
            break;
        }
        if (!strcmp(mn, "push"))
            out.pushed += 4;
        else if ((strcmp(mn, "mov") != 0 && strcmp(mn, "lea") != 0) || starts(what, "esp"))
            break;
    }
    if (got)
        csl().free(insn, got);
    return out;
}

NextCall next_call(const Run *r, uint64_t from) {
    uint8_t code[48];
    size_t have = sizeof code;
    while (have >= 12 && ucl().mem_read(r->uc, from, code, have) != UC_ERR_OK)   // (the end of the code can be near)
        have /= 2;
    if (have < 12)
        return {};
    NextCall out = once_for(code, have, 0, [&] { return call_in(code, have, from); });
    if (out.found && !out.slot)
        out.place = uint32_t(reg(r->uc, int(out.place)));
    return out;
}

// The operands begin with this register, and not with a longer name (`es` is not `esi`) or an address in its segment.
static bool begins_with_register(const char *op_str, const char *name) {
    const size_t n = strlen(name);
    return strncmp(op_str, name, n) == 0 && (op_str[n] == 0 || op_str[n] == ',');
}

// What a call that ends at `ret` was given on the stack, by the 64 bytes before that.
static Pushes callee_pops_at(const uint8_t *before, uint64_t ret) {
    csh h = decoder();
    for (int start = 0; start < 60; start++) {
        cs_insn *insn = nullptr;
        size_t got = csl().disasm(h, before + start, 64 - start, ret - 64 + start, 0, &insn);
        if (!got)
            continue;
        const cs_insn &last = insn[got - 1];
        if (last.address + last.size != ret || strcmp(last.mnemonic, "call") != 0) {
            csl().free(insn, got);
            continue;
        }
        Pushes out;
        size_t entry = got;                    // where the function may begin (`entered` says)
        size_t first = 0;                      // the first instruction behind its room for variables
        for (size_t k = got - 1; k-- > 0;) {
            const char *mn = insn[k].mnemonic;
            if (strcmp(mn, "push") == 0) {
                (first == 0 ? out.all : out.before) += 4;
                continue;
            }
            // (push ebp / mov ebp,esp / sub esp,0Ch / push ebx: the function begins above its room)
            const int64_t room = first == 0 && !strcmp(mn, "sub") && starts(insn[k].op_str, "esp, ") ? strtoll(insn[k].op_str + 5, nullptr, 0) : 0;
            if (room > 0) {
                first = k + 1;
                out.before += room;
                entry = first;
                continue;
            }
            if (!strcmp(mn, "ret") || !strcmp(mn, "int3") || !strcmp(mn, "call") || !strcmp(mn, "pop") || !strcmp(mn, "leave") ||
                !strcmp(mn, "enter") || !strcmp(mn, "pushal") || !strcmp(mn, "popal") || mn[0] == 'j' ||
                starts(insn[k].op_str, "esp")) {
                entry = k + 1;
                break;
            }
        }
        // A register it keeps for its caller, pushed before it has a value of its own there, is saved, not given (LZ32's LZRead saves four; a segment
        // register is one of them, GDI32's BFF378E1 saves ES behind three).
        constexpr int KEPT = 8;
        bool own[KEPT] = {}, kept_here[KEPT] = {};
        static const char *const kept[KEPT] = {"ebx", "esi", "edi", "ebp", "ds", "es", "fs", "gs"};
        for (size_t k = entry < got ? entry : 0; k + 1 < got; k++) {
            const bool push = strcmp(insn[k].mnemonic, "push") == 0;
            for (int r = 0; r < KEPT; r++) {
                if (r < 4 ? !starts(insn[k].op_str, kept[r]) : !begins_with_register(insn[k].op_str, kept[r]))
                    continue;
                if (!push) {
                    const bool changes = strcmp(insn[k].mnemonic, "cmp") != 0 && strcmp(insn[k].mnemonic, "test") != 0;
                    if (changes && kept_here[r])
                        out.replaced += 4;
                    if (changes)
                        kept_here[r] = false;
                    own[r] = own[r] || changes;
                } else if (!own[r] && k >= first) {
                    if (entry < got)
                        out.saved += 4;
                    kept_here[r] = true;
                }
            }
        }
        if (entry < got)
            out.entry = ret - insn[entry].address;
        csl().free(insn, got);
        return out;
    }
    return {};
}

// ---- register names -------------------------------------------------------------------------

static std::mutex names_lock;
static std::unordered_map<std::string, int> uc_ids;      // "EAX" -> UC_X86_REG_EAX
static std::unordered_map<std::string, int> interned;

void register_reg(const char *upper_name, int id) {
    std::lock_guard<std::mutex> g(names_lock);
    uc_ids[upper_name] = id;
}

int intern(const std::string &s) {
    std::lock_guard<std::mutex> g(names_lock);
    auto it = interned.find(s);
    if (it != interned.end())
        return it->second;
    int id = int(interned.size());
    interned.emplace(s, id);
    return id;
}

// Unicorn's id for each register name as Capstone spells it, upper-cased (UC_X86_REG_<NAME> of Unicorn 2.1.4).
static const std::unordered_map<std::string, int> &builtin_registers() {
    static const std::unordered_map<std::string, int> table = {
#include "emulate/tracer/x86_registers.inc"
    };
    return table;
}

// The Unicorn register of a Capstone register name: what register_reg() was told, else Unicorn's own table.
static int uc_reg_of(const char *name) {
    if (!name)
        return -1;
    std::string up(name);
    for (char &c : up)
        c = char(toupper((unsigned char)c));
    std::lock_guard<std::mutex> g(names_lock);
    if (uc_ids.empty())
        uc_ids = builtin_registers();
    auto it = uc_ids.find(up);
    return it == uc_ids.end() ? -1 : it->second;
}

// _PARENT: capstone register name -> the 32-bit register it is part of
static const char *parent_of(const char *name) {
    static const char *const table[][2] = {
        {"al", "eax"}, {"ah", "eax"}, {"ax", "eax"}, {"eax", "eax"}, {"bl", "ebx"}, {"bh", "ebx"},
        {"bx", "ebx"}, {"ebx", "ebx"}, {"cl", "ecx"}, {"ch", "ecx"}, {"cx", "ecx"}, {"ecx", "ecx"},
        {"dl", "edx"}, {"dh", "edx"}, {"dx", "edx"}, {"edx", "edx"}, {"si", "esi"}, {"esi", "esi"},
        {"di", "edi"}, {"edi", "edi"}, {"bp", "ebp"}, {"ebp", "ebp"}, {"sp", "esp"}, {"esp", "esp"}};
    if (!name)
        return nullptr;
    for (auto &row : table)
        if (!strcmp(row[0], name))
            return row[1];
    return nullptr;
}

static int parent_id(const char *name) {         // _PARENT.get(name, name)
    const char *p = parent_of(name);
    return intern(p ? p : (name ? name : "\x01None"));
}

// operand(op) of _decode_branchy: false for a kind it does not follow (None)
static bool operand(csh h, const cs_x86_op &op, Operand &o) {
    o = Operand();
    o.size = op.size;
    if (op.type == X86_OP_REG) {
        const char *name = csl().reg_name(h, op.reg);
        o.kind = OP_REG;
        o.uc_reg = uc_reg_of(name);
        o.parent = parent_id(name);
        return true;
    }
    if (op.type == X86_OP_IMM) {
        o.kind = OP_IMM;
        o.imm = op.imm;
        return true;
    }
    if (op.type == X86_OP_MEM && op.mem.segment == X86_REG_INVALID) {
        o.kind = OP_MEM;
        o.base = op.mem.base ? uc_reg_of(csl().reg_name(h, op.mem.base)) : -1;
        o.index = op.mem.index ? uc_reg_of(csl().reg_name(h, op.mem.index)) : -1;
        o.scale = op.mem.scale;
        o.disp = op.mem.disp;
        return true;
    }
    return false;
}

void decode_branchy(uc_engine *uc, uint64_t address, Branchy &out) {
    out = Branchy();                          // ("other", None, (), None): also what a failure gives
    uint8_t raw[16];
    if (ucl().mem_read(uc, address, raw, 16) != UC_ERR_OK)
        return;
    csh h = decoder();
    cs_insn *insn = nullptr;
    size_t got = csl().disasm(h, raw, 16, address, 1, &insn);
    if (!got)
        return;
    const cs_insn &ins = insn[0];
    const cs_x86 &x = ins.detail->x86;
    const char *mn = ins.mnemonic;
    std::vector<int> written;
    {
        cs_regs rr, rw;
        uint8_t nr = 0, nw = 0;
        if (csl().regs_access(h, &ins, rr, &nr, rw, &nw) == CS_ERR_OK)
            for (int i = 0; i < nw; i++)
                written.push_back(parent_id(csl().reg_name(h, rw[i])));
    }
    bool has_load = false;
    int load_parent = -1, load_size = 0;
    Operand load_src;
    if ((!strcmp(mn, "mov") || !strcmp(mn, "movzx") || !strcmp(mn, "movsx")) && x.op_count == 2 &&
        x.operands[0].type == X86_OP_REG && x.operands[1].type == X86_OP_MEM) {
        Operand src;
        if (operand(h, x.operands[1], src)) {
            const char *p = parent_of(csl().reg_name(h, x.operands[0].reg));
            has_load = true;                   // (None as the register: kept, and never used)
            load_parent = p ? intern(p) : -1;
            load_src = src;
            load_size = x.operands[1].size;
        }
    }
    bool flagless = starts(mn, "cmov") || starts(mn, "set");
    for (const char *f : FLAGLESS)
        flagless = flagless || !strcmp(mn, f);
    int cmp = -1;
    for (int i = 0; i < 9; i++)
        if (!strcmp(mn, COMPARES[i]))
            cmp = i;
    if (flagless) {
        out.kind = B_KEEP;
        out.written = written;
        out.has_load = has_load;
        out.load_parent = load_parent;
        out.load_src = load_src;
        out.load_size = load_size;
    } else if (mn[0] == 'j' && strcmp(mn, "jmp") != 0 && x.op_count > 0 && x.operands[0].type == X86_OP_IMM) {
        out.kind = B_JCC;
        out.target = uint64_t(x.operands[0].imm) & 0xFFFFFFFFull;
        out.next = address + ins.size;
    } else if (cmp >= 0 && (x.op_count == 1 || x.op_count == 2)) {
        Operand ops[2];
        bool all = true;
        for (int i = 0; i < x.op_count; i++) {
            if (!operand(h, x.operands[i], ops[i]) || (ops[i].kind == OP_REG && ops[i].uc_reg < 0))
                all = false;
        }
        if (all) {
            int n = x.op_count;
            if (n == 1) {                      // dec/inc: compared with what it becomes
                ops[1] = Operand();
                ops[1].kind = OP_IMM;
                ops[1].imm = !strcmp(mn, "dec") ? 1 : -1;
                ops[1].size = ops[0].size;
                n = 2;
            }
            out.kind = B_CMP;
            out.mn = cmp;
            out.nops = n;
            out.ops[0] = ops[0];
            out.ops[1] = ops[1];
            out.cmp_size = ops[0].size;
            out.written = written;
        } else {
            out.kind = B_OTHER;
            out.written = written;
        }
    } else {
        out.kind = B_OTHER;
        out.written = written;
    }
    csl().free(insn, got);
}

}  // namespace cb::emulate::tracer
