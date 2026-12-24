// decompile/origin.cpp -- see origin.hpp.
//
// One piece of assembly evidence makes a function assembly; the evidence is kept with the verdict. The tests are the instruction
// repertoire of the period's C compilers: what they never emit, a person writing assembly does.
// cb-unity: alone
#include "decompile/origin.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "core/capstone_api.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "formats/ne.hpp"

namespace cb::decompile::origin {

namespace dsc = decompile::describe;
using dsc::Code16;
using dsc::Insn;
using dsc::OperandKind;

namespace {

const std::unordered_set<std::string_view> kStringOps = {"lodsb", "lodsw", "lodsd", "stosb", "stosw", "stosd", "scasb", "scasw", "scasd", "cmpsb", "cmpsw", "cmpsd", "movsb", "movsw", "movsd"};
// instructions of the machine itself, by the name the evidence gives them
const std::unordered_map<std::string_view, std::string_view> kMachineOps = {{"pushf", "PUSHF"}, {"popf", "POPF"}, {"cli", "CLI"},   {"sti", "STI"},   {"in", "IN"},     {"out", "OUT"},
                                                                            {"lgdt", "LGDT"},   {"lidt", "LIDT"}, {"lmsw", "LMSW"}, {"smsw", "SMSW"}, {"arpl", "ARPL"}, {"lsl", "LSL"},
                                                                            {"lar", "LAR"},     {"verr", "VERR"}, {"verw", "VERW"}, {"hlt", "HLT"}};
const std::unordered_set<std::uint32_t> kRegs32 = {X86_REG_EAX, X86_REG_EBX, X86_REG_ECX, X86_REG_EDX, X86_REG_ESI, X86_REG_EDI, X86_REG_EBP, X86_REG_ESP};
const std::set<std::string, std::less<>> kFastcallRegs = {"AX", "AL", "DX", "DL", "BX", "BL"};   // what _fastcall passes in
// evidence that an _asm block, not a person, left (C 7/8's inline assembler)
constexpr std::string_view kInlineEvidence[] = {"INT 0x", "PUSHF", "POPF", "CLI", "STI", "IN (", "OUT (", "STC:", "CLC:", "CMC:", "argument in the flags",
                                                // (what the compiler makes itself of a counted loop: NETDI's 17:06CE, `mov cx, 4 / .. / add bx, 6 / loop`)
                                                "LOOP (", "JCXZ (",
                                                // (`rep stosw / jae / stosb`, its memset: SETUPX's 2:9BCC)
                                                "STOSB without REP (", "STOSW without REP (",
                                                // (constants kept beside the code, `static .. _based(_segname("_CODE"))`: SYSDETMG's 2:0D62 and twenty more walk such tables)
                                                "reads its code segment (",
                                                // (a structure copied from a local through a far pointer, `mov ax, ss / mov ds, ax / rep movsw / pop ds`: SETUPX's 25:04AA; and
                                                // a long shifted by 12, `rcr .. / xchg dx, ax`: its 28:0542)
                                                "loads DS with SS (", "swaps AX and DX ("};
constexpr std::string_view kArgumentIn = "argument in ";
constexpr std::string_view kKeepsDs = "keeps DS in its frame";   // (o.compiler)
constexpr std::string_view kLoadsDs = "loads DS ";

bool origin_inline_evidence(std::string_view e) {
    return std::any_of(std::begin(kInlineEvidence), std::end(kInlineEvidence), [&](std::string_view p) { return e.starts_with(p); });
}

// The kind of a piece of evidence: the text before its " (" detail.
std::string_view origin_kind_of(std::string_view e) {
    const std::size_t at = e.find(" (");
    return at == std::string_view::npos ? e : e.substr(0, at);
}

bool origin_one_of(std::string_view s, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), s) != list.end(); }

std::string origin_upper(std::string_view s) { return text::upper(s); }

struct Regs {
    std::span<const std::uint16_t> read, written;
    bool has_read(std::uint32_t r) const { return std::find(read.begin(), read.end(), r) != read.end(); }
    bool has_written(std::uint32_t r) const { return std::find(written.begin(), written.end(), r) != written.end(); }
};
// What an instruction reads and writes, or nothing where Capstone cannot say.
Regs origin_regs_of(const Insn& i) { return i.regs_ok ? Regs{i.regs_read, i.regs_write} : Regs{}; }

bool origin_has_rep(const Insn& ins) {
    // a REP / REPNE prefix among the instruction's leading prefix bytes
    for (const std::uint8_t b : ins.bytes) {
        if (b == 0xF2 || b == 0xF3) return true;
        const bool prefix = b == 0x66 || b == 0x67 || b == 0xF0 || b == 0x2E || b == 0x36 || b == 0x3E || b == 0x26 || b == 0x64 || b == 0x65;
        if (!prefix) return false;
    }
    return false;
}

// Whether a register pushed just before `from` is popped back into itself and not read again before a return, on the way the code runs from
// there (on through conditional jumps, along unconditional short ones): a register kept for the caller, not an argument taken from it. (The return
// may be some way on: SETUPX's 5:0000 saves BX round an `int 2Fh`, and jumps back to load its result -- 16 functions that call it "passed it BX".)
bool origin_restored_before_return(const Code16& code, std::int64_t from, const std::string& reg) {
    std::int64_t at = from;
    std::set<std::int64_t> seen;
    bool popped = false;
    for (int steps = 0; steps < 120 && at < code.size() && seen.insert(at).second;) {
        const std::vector<Insn> run = code.decode(at, std::min<std::int64_t>(code.size(), at + 0x100), true);
        if (run.empty()) return false;
        bool jumped = false;
        for (std::size_t k = 0; k < run.size() && steps < 120; ++k, ++steps) {
            const Insn& i = run[k];
            if (popped) {
                if (i.mn == "ret" || i.mn == "retf") return true;
                if (i.op_str.find(reg) != std::string::npos || i.op_str.find(reg.substr(0, 1) + "l") != std::string::npos || i.op_str.find(reg.substr(0, 1) + "h") != std::string::npos ||
                    i.in_group(dsc::kGroupCall))
                    return false;
            } else if (i.mn == "pop" && i.op_str == reg) {
                popped = true;
                continue;
            }
            if (origin_one_of(i.mn, {"ret", "retf", "iret", "ljmp"})) return false;
            if (i.mn == "jmp") {
                if (i.operands.empty() || i.operands[0].kind != dsc::OperandKind::Immediate) return false;
                at = i.operands[0].imm & 0xFFFF;
                jumped = true;
                break;
            }
        }
        if (!jumped) return false;
    }
    return false;
}

// Whether the function at `start` puts AX away before it does anything with it and gives it back before it returns.
bool origin_keeps_ax(const Code16& code, std::int64_t start) {
    for (const Insn& i : code.decode(start, start + 0x20, true)) {
        if (i.mn == "push" && (i.op_str == "ax" || i.op_str == "eax")) return origin_restored_before_return(code, i.end(), i.op_str);
        if (!i.regs_ok || i.in_group(dsc::kGroupCall) || i.in_group(dsc::kGroupJump) || origin_one_of(i.mn, {"int", "ret", "retf"})) return false;
        if (i.op_str.find("ax") != std::string::npos || i.op_str.starts_with("al") || i.op_str.starts_with("ah")) return false;
    }
    return false;
}

// The registers a call may leave something in besides AX and DX: the bits of the two functions below.
constexpr std::array<std::string_view, 5> kLeft = {"bx", "cx", "es", "si", "di"};

bool origin_touches(std::span<const std::uint16_t> regs, std::string_view name) {
    return std::any_of(regs.begin(), regs.end(), [&](std::uint16_t reg) {
        const std::string n = dsc::register_name16(reg);
        return n == name || (n.size() == 3 && n[0] == 'e' && n.substr(1) == name) || ((name == "bx" || name == "cx") && n.size() == 2 && n[0] == name[0] && (n[1] == 'l' || n[1] == 'h'));
    });
}

// Which of them (bits of kLeft) a function with this body changes and never puts away.
unsigned registers_changed(const std::vector<Insn>& body) {
    unsigned changed = 0, saved = 0, pushed = 0;   // (pushed and never popped: an argument. GDI's 1:36A2 hands BX on so, and gives a result in BL)
    for (const Insn& i : body) {
        for (std::size_t b = 0; b < kLeft.size(); ++b) {
            const bool names = i.op_str == kLeft[b] || i.op_str == "e" + std::string(kLeft[b]);
            if (i.mn.starts_with("pusha") || (i.mn == "push" && names)) pushed |= 1u << b;
            // (SI and DI every compiler keeps, and the pop may be in the end two functions share: USER's 6:18D0 jumps into 18FC's)
            if (b >= 3 || i.mn.starts_with("popa") || (i.mn == "pop" && names)) saved |= pushed & 1u << b;
            if (i.regs_ok && !origin_one_of(i.mn, {"int", "call", "lcall", "pop"}) && (origin_touches(origin_regs_of(i).written, kLeft[b]) || (i.mn == "les" && kLeft[b] == "es"))) changed |= 1u << b;
            // (put away in another register, and taken back from it: SETRECTEMPTY's `xchg bx, di / .. / stosd / mov di, bx`)
            if (!origin_one_of(i.mn, {"mov", "xchg"}) || i.operands.size() != 2 || !i.op_str.ends_with(", " + std::string(kLeft[b]))) continue;
            const std::string back = std::string(kLeft[b]) + ", " + i.op_str.substr(0, i.op_str.find(','));
            if (std::any_of(body.begin(), body.end(), [&](const Insn& later) { return later.address > i.address && later.mn == "mov" && later.op_str == back; })) saved |= 1u << b;
        }
    }
    return changed & ~saved;
}

// The first instruction after the call body[call], on some way from it, that reads one of `regs` (bits of kLeft) as the function called left it.
std::optional<std::pair<std::string_view, const Insn*>> read_as_left(const std::vector<Insn>& body, std::size_t call, unsigned regs) {
    std::set<std::pair<std::size_t, unsigned>> seen;   // (instruction, the registers still as left)
    std::vector<std::pair<std::size_t, unsigned>> work{{call + 1, regs}};
    while (!work.empty() && seen.size() < 200) {
        auto [q, left] = work.back();
        work.pop_back();
        if (q >= body.size() || !seen.insert({q, left}).second) continue;
        const Insn& i = body[q];
        if (!i.regs_ok || origin_one_of(i.mn, {"call", "lcall", "ljmp", "int", "ret", "retf", "iret"}) || i.mn.starts_with("pusha")) continue;
        Regs r = origin_regs_of(i);
        if (origin_one_of(i.mn, {"xor", "sub", "sbb"}) && i.operands.size() == 2 && i.operands[0].kind == OperandKind::Register && i.operands[1].kind == OperandKind::Register &&
            i.operands[0].reg == i.operands[1].reg)
            r.read = {};   // (made zero, or all the carry)
        if (i.mn == "xchg" && (i.op_str == "ax, bx" || i.op_str == "bx, ax")) r.read = {};   // (a C switch's `xchg ax, bx / jmp cs:[bx+..]`: what BX held is not used)
        const bool loads_es = i.mn == "les";   // (its registers name ES as read, never as written)
        for (std::size_t b = 0; b < kLeft.size(); ++b) {
            if (!(left >> b & 1)) continue;
            const bool memory = kLeft[b] == "es" && std::any_of(i.operands.begin(), i.operands.end(), [](const dsc::Operand& op) { return op.kind == OperandKind::Memory && op.segment == X86_REG_ES; });
            // (`push cx` makes room as often as it reads)
            if (((origin_touches(r.read, kLeft[b]) && !(loads_es && kLeft[b] == "es")) || memory) && (i.mn != "push" || b >= 3)) return std::pair{kLeft[b], &i};
            if (origin_touches(r.written, kLeft[b]) || (loads_es && kLeft[b] == "es")) left &= ~(1u << b);
        }
        if (left == 0) continue;
        if (i.in_group(X86_GRP_JUMP) && !i.operands.empty() && i.operands[0].kind == OperandKind::Immediate) {
            const std::int64_t target = i.operands[0].imm & 0xFFFF;
            const auto there = std::lower_bound(body.begin(), body.end(), target, [](const Insn& x, std::int64_t at) { return x.address < at; });
            if (there != body.end() && there->address == target) work.push_back({static_cast<std::size_t>(there - body.begin()), left});
        }
        if (i.mn != "jmp") work.push_back({q + 1, left});
    }
    return std::nullopt;
}

// Which of `regs` (bits of kLeft) hold what the call body[call] left there at a return of this function, on some way to it.
unsigned returned_as_left(const std::vector<Insn>& body, std::size_t call, unsigned regs) {
    unsigned out = 0;
    std::set<std::pair<std::size_t, unsigned>> seen;
    std::vector<std::pair<std::size_t, unsigned>> work{{call + 1, regs}};
    while (!work.empty() && seen.size() < 200) {
        auto [q, left] = work.back();
        work.pop_back();
        if (q >= body.size() || !seen.insert({q, left}).second) continue;
        const Insn& i = body[q];
        if (origin_one_of(i.mn, {"ret", "retf"})) out |= left;
        if (!i.regs_ok || origin_one_of(i.mn, {"call", "lcall", "ljmp", "int", "ret", "retf", "iret"})) continue;
        const Regs r = origin_regs_of(i);
        for (std::size_t b = 0; b < kLeft.size(); ++b)
            if (origin_touches(r.written, kLeft[b]) || (kLeft[b] == "es" && i.mn == "les") || (i.mn == "pop" && i.op_str == kLeft[b])) left &= ~(1u << b);
        if (left == 0) continue;
        if (i.in_group(X86_GRP_JUMP) && !i.operands.empty() && i.operands[0].kind == OperandKind::Immediate) {
            const std::int64_t target = i.operands[0].imm & 0xFFFF;
            const auto there = std::lower_bound(body.begin(), body.end(), target, [](const Insn& x, std::int64_t at) { return x.address < at; });
            if (there != body.end() && there->address == target) work.push_back({static_cast<std::size_t>(there - body.begin()), left});
        }
        if (i.mn != "jmp") work.push_back({q + 1, left});
    }
    return out;
}

// Whether the number `to` that body[k] pushes is a place to come back to: an instruction of the function, pushed just before a jump that leaves the
// function or that `to` comes right after. Not what a call takes: NETDI pushes a text's offset, 0114h, for GetPrivateProfileString, and a number
// for the push that two ways share (`push 0D6Ah / jmp` to it).
bool origin_return_address(const std::vector<Insn>& body, std::size_t k, std::int64_t to, std::int64_t start, std::int64_t end) {
    if (std::none_of(body.begin(), body.end(), [&](const Insn& i) { return i.address == to; })) return false;
    for (std::size_t q = k + 1; q < body.size(); ++q) {
        const Insn& i = body[q];
        if (i.mn == "ret" || i.mn == "retf") return true;
        if (i.mn == "jmp" || i.mn == "ljmp") {
            if (i.end() == to || i.mn == "ljmp" || i.operands.empty() || i.operands[0].kind != OperandKind::Immediate) return true;
            const std::int64_t target = i.operands[0].imm & 0xFFFF;
            return target < start || target >= end;
        }
        if (i.in_group(dsc::kGroupCall) || i.in_group(dsc::kGroupJump)) return false;
    }
    return false;
}

// The names of the C compiler's own helpers: a call to one is noted (o.compiler)
bool origin_is_compiler_helper(std::string_view target) {
    static const char* const kHelpers[] = {"chkstk",   "__aFlmul",  "__aFldiv",  "__aFuldiv", "__aFlrem",   "__aFulrem",   "__aFlshl",   "__aFlshr",    "__aFulshr", "__aNlmul",
                                           "__aNldiv", "__aNuldiv", "__aNlrem",  "__aNulrem", "__aFNalmul", "__aFNauldiv", "__aFahdiff", "__aFahincr", "__fac"};
    const std::string low = text::lower(target);
    return std::any_of(std::begin(kHelpers), std::end(kHelpers), [&](const char* h) { return low.find(text::lower(h)) != std::string::npos; });
}

// A function judged assembly whose only evidence is what C 7/8 make for _fastcall or an _asm block: C, with what is said of it beside it
// (o.compiler).
void origin_c8_forms(Origin& o, const Code16& code, std::int64_t start, std::int64_t end) {
    std::set<std::string> regs;   // the registers it takes arguments in (sorted: they are named in that order)
    for (const std::string& e : o.evidence) {
        const std::string_view k = origin_kind_of(e);
        if (k.starts_with(kArgumentIn) && k != "argument in the flags") regs.insert(std::string(k.substr(kArgumentIn.size())));
    }
    std::vector<std::string> inl, rest;
    for (const std::string& e : o.evidence) {
        if (origin_inline_evidence(e)) inl.push_back(e);
        else if (!(e.starts_with(kArgumentIn) && kFastcallRegs.contains(std::string(origin_kind_of(e).substr(kArgumentIn.size()))))) rest.push_back(e);
    }
    // (and an _asm block saves what it uses: SETUPX's 5:0000, `push bx / push es / push di .. int 2Fh .. pop di / pop es / pop bx` in a C frame)
    // (`push ds / push si / push di / .. int 21h` in one whose prologue saved both: 5:93BA's; `push bx / push cx / .. out dx, al`: SYSDETMG's 6:18DA)
    if (!inl.empty()) {
        const auto saved = std::stable_partition(rest.begin(), rest.end(), [](const std::string& e) {
            const bool kept = e.starts_with("keeps ") && e.find(" for its caller (") != std::string::npos && e.ends_with(" push)");
            const bool put_away = e.starts_with(kArgumentIn) && (e.ends_with(" push after a segment)") || (e.starts_with("argument in CX (") && e.ends_with(" push)")));
            if (e.starts_with("takes back a pushed word as a value (")) return false;   // (`push bx / push cx / .. lcall DMSINP / pop dx / pop cx / pop bx` beside it: SYSDETMG's 6:1B9E)
            return !kept && !put_away;
        });
        inl.insert(inl.end(), saved, rest.end());
        rest.erase(saved, rest.end());
    }
    if (!rest.empty()) return;
    const std::vector<Insn> ins = code.decode(start, std::min(end, start + 8), true);
    const bool framed = !ins.empty() && (ins[0].mn == "enter" || (ins.size() > 1 && ins[0].mn == "push" && ins[0].op_str == "bp" && ins[1].mn == "mov" && ins[1].op_str == "bp, sp"));
    if (!inl.empty() && !framed) return;
    // (any of the three alone: the first near pointer is BX's, whatever AX has -- NETDI's 27:0452, `push si / mov si, bx` -- and one that never reads
    // its first number takes DX: 35:0174, `enter 26h, 0 / push dx / push ax`)
    if (!regs.empty()) o.compiler.push_back("_fastcall (arguments in " + text::join(std::vector<std::string>(regs.begin(), regs.end()), ", ") + ")");
    if (!inl.empty()) {
        inl.resize(std::min<std::size_t>(inl.size(), 3));
        o.compiler.push_back("an _asm block (" + text::join(inl, "; ") + ")");
    }
    o.evidence.clear();
    o.language = Language::C;
}

// The table of a switch, `cmp ax, n / ja .. / jmp word ptr cs:[bx + table]`, that the jump at `k` goes through: [from, to) in the code.
std::optional<std::pair<std::int64_t, std::int64_t>> origin_switch_table(const std::vector<Insn>& body, std::size_t k) {
    const Insn& j = body[k];
    if (j.mn != "jmp" || j.operands.empty() || j.operands[0].kind != OperandKind::Memory || j.operands[0].segment != X86_REG_CS ||
        j.operands[0].base != X86_REG_BX || j.operands[0].index != X86_REG_INVALID)
        return std::nullopt;
    for (std::size_t q = k; q-- > (k >= 6 ? k - 6 : 0);) {
        const Insn& c = body[q];
        if (c.mn == "cmp" && c.operands.size() == 2 && c.operands[0].kind == OperandKind::Register && c.operands[0].reg == X86_REG_AX &&
            c.operands[1].kind == OperandKind::Immediate && c.operands[1].imm >= 0 && c.operands[1].imm < 0x400) {
            const std::int64_t table = j.operands[0].disp & 0xFFFF;
            return std::pair(table, table + 2 * (c.operands[1].imm + 1));
        }
    }
    return std::nullopt;
}

// A function's instructions, each one a way through it reaches, by address. What only lies between them is data: the tables its switches jump through (read
// as code, one put the reading out of step for what follows it -- NETDI's 13:0776, "argument in CL" at 07A9, inside the instruction at 07A8 -- and one at
// the function's end had it "run on into the next"), and the strings a compiler puts after a function's code (SYSDETMG's: "ARPL" is a `c`). One that jumps
// where it cannot be told is read from end to end.
std::vector<Insn> origin_body(const Code16& code, std::int64_t start, std::int64_t end) {
    const ByteView image = code.bytes();
    std::map<std::int64_t, Insn> found;
    std::vector<std::int64_t> todo{start};
    // The table of the jump that ends `run`. Its bound is on the way there, or before it by address: `cmp ax, 9 / jbe L / jmp default / L: shl ax, 1 /
    // mov bx, ax / jmp cs:[bx + table]` takes the jump to L as a way of its own (SUWIN's 1:24BA, read to the next function known for want of it).
    auto bounded = [&](const std::vector<Insn>& run) {
        auto table = origin_switch_table(run, run.size() - 1);
        if (table) return table;
        std::vector<Insn> before;
        for (auto i = found.find(run.back().address); before.size() < 8; --i) {
            before.insert(before.begin(), i->second);
            if (i == found.begin()) break;
        }
        return origin_switch_table(before, before.size() - 1);
    };
    while (!todo.empty()) {
        std::int64_t at = todo.back();
        todo.pop_back();
        std::vector<Insn> run;   // (this way's own instructions, for the switch's bound)
        while (start <= at && at < end && !found.contains(at)) {
            const std::vector<Insn> one = code.decode(at, std::min(end, at + 16), true, 1);
            if (one.empty()) break;
            const Insn& i = one[0];
            found.emplace(at, i);
            run.push_back(i);
            at = i.end();
            const bool leaves = origin_one_of(i.mn, {"ret", "retf", "ljmp"}) ||
                                (i.mn == "jmp" && !i.operands.empty() && i.operands[0].kind == OperandKind::Immediate &&
                                 ((i.operands[0].imm & 0xFFFF) < start || (i.operands[0].imm & 0xFFFF) >= end));
            for (std::size_t q = run.size() - 1; (leaves || i.mn == "jmp") && q-- > 0 && !run[q].in_group(dsc::kGroupCall) && !run[q].in_group(dsc::kGroupJump);) {
                const Insn& pushed = run[q];   // (a place pushed to come back to: origin_return_address)
                if (pushed.mn != "push" || pushed.operands.empty() || pushed.operands[0].kind != OperandKind::Immediate) continue;
                if (const std::int64_t to = pushed.operands[0].imm; pushed.address < to && to < end && (leaves || to == at)) todo.push_back(to);
            }
            if (origin_one_of(i.mn, {"ret", "retf", "iret", "iretd", "ljmp", "hlt"})) break;
            const bool jumps = i.mn == "jmp" || i.mn[0] == 'j' || i.mn.starts_with("loop");
            if (!jumps) continue;
            if (!i.operands.empty() && i.operands[0].kind == OperandKind::Immediate) {
                todo.push_back(i.operands[0].imm & 0xFFFF);
            } else if (const auto table = bounded(run)) {
                for (std::int64_t e = table->first; e < table->second && e + 1 < static_cast<std::int64_t>(image.size()); e += 2)
                    todo.push_back(image[static_cast<std::size_t>(e)] | (image[static_cast<std::size_t>(e) + 1] << 8));
            } else {
                return code.decode(start, end, true);
            }
            if (i.mn == "jmp") break;
        }
    }
    std::vector<Insn> body;
    for (auto& [at, i] : found)
        if (body.empty() || at >= body.back().end()) body.push_back(std::move(i));   // (not one read out of step inside another)
    return body;
}

// Whether what `word` (ax, bx, cx, dx, si or di) held when the function was entered may still be in it at `to`: some way through the instructions gets there
// without one that writes it. (In the order of their addresses a loop whose test comes last reads what is set after it: `jmp L2 / L1: cmp es:[si], 0 / .. /
// L2: mov si, .. / jmp L1`, SETUPX's 24:080A.) A way that cannot be followed counts as one.
bool origin_reaches(const Code16& code, const std::vector<Insn>& body, std::int64_t start, const std::string& word, std::int64_t to) {
    const ByteView image = code.bytes();
    auto writes = [&](const Insn& i) {
        const bool scratch = word != "si" && word != "di";
        if (i.mn == "int" || (scratch && i.in_group(dsc::kGroupCall))) return true;
        for (const std::uint16_t r : origin_regs_of(i).written) {
            const std::string nm = dsc::register_name16(r);
            if (nm == word || nm == "e" + word || (scratch && nm.size() == 2 && nm[0] == word[0] && (nm[1] == 'l' || nm[1] == 'h'))) return true;
        }
        return false;
    };
    std::vector<std::int64_t> todo{start};
    std::set<std::int64_t> seen;
    while (!todo.empty()) {
        std::int64_t at = todo.back();
        todo.pop_back();
        for (;;) {
            if (at == to) return true;
            const auto here = std::lower_bound(body.begin(), body.end(), at, [](const Insn& i, std::int64_t a) { return i.address < a; });
            if (here == body.end() || here->address != at || !seen.insert(at).second) break;
            const Insn& i = *here;
            if (writes(i) || origin_one_of(i.mn, {"ret", "retf", "iret", "iretd", "ljmp", "hlt"})) break;
            at = i.end();
            if (i.mn[0] != 'j' && !i.mn.starts_with("loop")) continue;
            if (!i.operands.empty() && i.operands[0].kind == OperandKind::Immediate) {
                todo.push_back(i.operands[0].imm & 0xFFFF);
            } else if (const auto table = origin_switch_table(body, static_cast<std::size_t>(here - body.begin()))) {
                for (std::int64_t e = table->first; e < table->second && e + 1 < static_cast<std::int64_t>(image.size()); e += 2)
                    todo.push_back(image[static_cast<std::size_t>(e)] | (image[static_cast<std::size_t>(e) + 1] << 8));
            } else {
                return true;
            }
            if (i.mn == "jmp") break;
        }
    }
    return false;
}

// The offset one past a function: the next function's start in its segment, else the segment's end.
std::int64_t origin_end_of(const std::vector<std::int64_t>& starts, std::int64_t off, std::int64_t segment_size) {
    const auto next = std::upper_bound(starts.begin(), starts.end(), off);
    return next != starts.end() ? *next : segment_size;
}

}  // namespace

void compiler_forms(Origin& o, const Code16& code, std::int64_t start, std::int64_t end) {
    if (o.language == Language::Assembly) origin_c8_forms(o, code, start, end);
}

std::string_view to_text(Language language) { return language == Language::Assembly ? "assembly" : "c"; }

std::string Origin::describe() const {
    const std::vector<std::string>& src = !evidence.empty() ? evidence : compiler;
    const std::string ev = src.empty() ? "nothing either way" : text::join(src, "; ");
    return std::format("<{} {}: {}>", name, to_text(language), ev);
}

Summary Result::summary() const {
    Summary s;
    std::vector<std::pair<std::string, std::size_t>> reasons;   // in the order first met
    for (const auto& [va, o] : functions) {
        (o.language == Language::Assembly ? s.assembly : s.c) += 1;
        if (o.evidence.empty()) continue;
        const std::string kind(origin_kind_of(o.evidence[0]));
        const auto found = std::find_if(reasons.begin(), reasons.end(), [&](const auto& r) { return r.first == kind; });
        if (found != reasons.end()) ++found->second;
        else reasons.emplace_back(kind, 1);
    }
    std::stable_sort(reasons.begin(), reasons.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    s.reasons = std::move(reasons);
    return s;
}

void judge(Origin& o, const Code16& code, std::int64_t start, std::int64_t end, const std::set<std::int64_t>& starts, bool g3,
           const std::map<std::int64_t, std::string>& names, std::int64_t base) {
    std::set<std::string> written;   // the registers written so far, by name (a byte register also names its word)
    bool prologue_ax = false, frame = false, last_push_seg = false, flags_set = false, ax_from_ss = false, prev_call = false;
    struct Pending {
        std::string reg;
        std::int64_t at;
        int left;
    };
    std::optional<Pending> pending;
    std::map<std::string, std::int64_t> code_in;   // register -> the code address put in it
    std::vector<std::string> evidence = o.evidence;
    auto add = [&](std::string e) { evidence.push_back(std::move(e)); };
    auto assembly_now = [&] {
        o.evidence = evidence;
        o.language = Language::Assembly;
    };

    const std::vector<Insn> body0 = origin_body(code, start, end);   // (the first instruction is the head of the body)
    const Insn* first_ins = body0.empty() ? nullptr : &body0[0];
    if (first_ins != nullptr && first_ins->mn == "pop") {
        // it takes its own return address off the stack (to take its arguments off by hand, or to return elsewhere) -- C never does
        add("pops its own return address (" + text::hex(start, 4) + " pop " + first_ins->op_str + ")");
    }
    if (first_ins != nullptr && (first_ins->mn == "ret" || first_ins->mn == "retf")) {
        // nothing but its return: every register as it came -- compiled C would load its own in a prologue
        add("does nothing but return (" + text::hex(start, 4) + " " + first_ins->mn + ")");
        assembly_now();
        return;
    }
    for (const dsc::Distance kind : {dsc::Distance::Far, dsc::Distance::Near}) {
        const auto taken = dsc::popped_by_hand(code, start, kind);
        if (taken && *taken != 0) {
            // it takes its own return address and its arguments off the stack by hand -- a place in the first few instructions, not only the first; C cannot
            add("takes its return address and " + std::to_string(*taken) + " bytes of arguments off by hand");
            assembly_now();
            return;
        }
    }
    {
        const std::vector<Insn> all2 = code.decode(start, std::min(end, start + 12), true);
        if (all2.size() >= 2 && (all2[0].mn == "call" || all2[0].mn == "lcall") && (all2[1].mn == "ret" || all2[1].mn == "retf") && all2[1].op_str.empty()) {
            // a call and a return, nothing else: whatever the callee leaves goes back to the caller as it came. C hands back AX and DX only.
            add("a call passed on (" + text::hex(start, 4) + " " + all2[0].mn + " " + all2[0].op_str + "; " + all2[1].mn + ")");
            assembly_now();
            return;
        }
    }
    if (first_ins != nullptr && (first_ins->mn == "jmp" || first_ins->mn == "ljmp") && end - start <= first_ins->size + 2) {
        add("a jump stub (" + text::hex(start, 4) + " " + first_ins->mn + " " + first_ins->op_str + ")");
        assembly_now();
        return;
    }
    bool first = true;
    // the function's own bytes -- and, when they end without a return or a jump (the next entry lies inside its code: overlapping entry points),
    // on until the code does leave
    std::vector<Insn> body = body0;
    const std::int64_t at = !body.empty() ? body.back().address + body.back().size : start;
    const std::vector<Insn> straddle = code.decode(at, at + 16, true);
    const Insn* straddles = straddle.empty() ? nullptr : &straddle[0];
    std::vector<const Insn*> real;   // the instructions that are not padding
    for (const Insn& i : body) {
        if (!(i.mn == "nop" || i.mn == "int3")) real.push_back(&i);
    }
    if (real.empty()) {
        for (const Insn& i : body) real.push_back(&i);
    }
    auto leaves = [](std::string_view m) { return origin_one_of(m, {"ret", "retf", "iret", "jmp", "ljmp"}); };
    const bool runs_on = !body.empty() && at == end && starts.contains(end) && !origin_one_of(real.back()->mn, {"ret", "retf", "iret", "jmp", "ljmp", "int", "hlt"});
    if (runs_on) {
        // it ends where the next function starts, without returning: it runs on into it -- C functions do not
        add("runs on into the next function (" + text::hex(end, 4) + ")");
    }
    if (((at < end && straddles != nullptr && at + straddles->size > end) || runs_on) && (body.empty() || !leaves(body.back().mn))) {
        for (const Insn& ins : code.decode(at, at + 0x400, true)) {
            body.push_back(ins);
            if (leaves(ins.mn) || body.size() > 400) break;
        }
        end = std::max<std::int64_t>(end, body.back().address + body.back().size);
    }
    // It keeps DS for its caller round a call -- `push ds` in its prologue, `pop ds` before its return -- and never loads DS itself: C makes
    // no such promise.
    {
        std::vector<const Insn*> pushes;
        for (std::size_t k = 0; k < body.size() && k < 6; ++k) {
            if (body[k].mn == "push" && body[k].op_str == "ds") pushes.push_back(&body[k]);
        }
        const bool any_call = std::any_of(body.begin(), body.end(), [](const Insn& i) { return i.mn == "call" || i.mn == "lcall"; });
        bool loads_ds = false;
        for (std::size_t k = 0; k < body.size(); ++k) {
            const Insn& i = body[k];
            if (!(i.mn == "mov" || i.mn == "lds" || i.mn == "pop") || !i.op_str.starts_with("ds")) continue;
            bool ret_follows = false;
            if (i.mn == "pop") {
                for (std::size_t q = k + 1; q < body.size() && q < k + 4; ++q) {
                    if (body[q].address > i.address && (body[q].mn == "ret" || body[q].mn == "retf")) ret_follows = true;
                }
            }
            if (!(i.mn == "pop" && ret_follows)) loads_ds = true;
        }
        // (but a compiler's far prologue has it: `inc bp / push bp / mov bp, sp / push ds` ... `pop ds / pop bp / dec bp / retf`, NETDI's fprintf, whose C is
        // the C runtime's. What C may not do is count on it: see the callees that leave DS changed, below)
        const std::size_t f = !body.empty() && body[0].mn == "inc" && body[0].op_str == "bp" ? 1 : 0;
        bool framed = body.size() > f + 2 && body[f].mn == "push" && body[f].op_str == "bp" && body[f + 1].mn == "mov" && body[f + 1].op_str == "bp, sp" && body[f + 2].mn == "push" &&
                      body[f + 2].op_str == "ds";
        for (std::size_t k = 0; k < body.size(); ++k)
            if (body[k].mn == "pop" && body[k].op_str == "ds") framed = framed && k + 1 < body.size() && body[k + 1].mn == "pop" && body[k + 1].op_str == "bp";
        if (!pushes.empty() && any_call && !loads_ds && framed) o.compiler.push_back(std::string(kKeepsDs));
        if (!pushes.empty() && any_call && !loads_ds && !framed) {
            const Insn* last_pop = nullptr;
            for (const Insn& i : body) {
                if (i.mn == "pop" && i.op_str == "ds") last_pop = &i;
            }
            if (last_pop != nullptr) {
                add("keeps DS for its caller round a call (" + text::hex(pushes[0]->address, 4) + " push ds .. " + text::hex(last_pop->address, 4) + " pop ds)");
                assembly_now();
                return;
            }
        }
    }
    // AX put away first and given back last: no C compiler keeps it, and its caller goes back with what it had there. GDI's 1:4BF8, `push ax / call / .. / pop ax / ret`,
    // called right before one's return with a driver's answer in AX: its C gave back 0.
    if (origin_keeps_ax(code, start)) add("keeps AX for its caller (" + text::hex(static_cast<std::uint64_t>(start), 4) + " push)");
    // A register's other half: a caller's ESI or EDI saved whole where nothing here uses it (KRNL386's 1:7346, round a call that goes on to 32-bit code), a
    // result put together in EAX (1:743E, `ror eax, 10h / mov ax, dx / ror eax, 10h`), and a result left in the flags: a comparison that nothing reads
    // before the return (1:5112, `cmp ebx, eax / pop ebx / pop eax / leave / ret 4`). Compilers of 16-bit C do none of them, and their C lost them.
    for (std::size_t k = 0; k < body.size(); ++k) {
        const Insn& i = body[k];
        const std::string at4 = text::hex(static_cast<std::uint64_t>(i.address), 4);
        if (i.mn == "push" && (i.op_str == "esi" || i.op_str == "edi")) {
            const std::string half = i.op_str.substr(1);
            const bool used = std::any_of(body.begin(), body.end(), [&](const Insn& u) { return u.mn != "push" && u.mn != "pop" && u.op_str.find(half) != std::string::npos; });
            const bool given_back = std::any_of(body.begin(), body.end(), [&](const Insn& u) { return u.mn == "pop" && u.op_str == i.op_str; });
            if (!used && given_back) add("keeps the whole of " + origin_upper(i.op_str) + " for its caller (" + at4 + " push)");
        }
        // (what is after it, straight on to the return: the frame's end, and what puts registers back)
        const auto then_returns = [&](std::size_t from) {
            for (std::size_t q = from; q < body.size(); ++q) {
                if (body[q].mn == "ret" || body[q].mn == "retf") return true;
                if (!origin_one_of(body[q].mn, {"pop", "leave", "nop"})) return false;
            }
            return false;
        };
        const bool turned = origin_one_of(i.mn, {"ror", "rol"}) && i.op_str == "eax, 0x10" && then_returns(k + 1);
        const bool joined = i.mn == "mov" && i.op_str.starts_with("ax, ") && k > 0 && body[k - 1].mn == "shl" && body[k - 1].op_str == "eax, 0x10" && then_returns(k + 1);
        const bool widened = i.mn == "movzx" && i.op_str == "eax, ax" && then_returns(k + 1);
        if (turned || joined || widened) add("gives its result in the whole of EAX (" + at4 + " " + i.mn + " " + i.op_str + ")");
        if (origin_one_of(i.mn, {"cmp", "test"}) && then_returns(k + 1)) add("leaves its result in the flags (" + at4 + " " + i.mn + " " + i.op_str + ")");
    }
    // Microsoft C's switch: `cmp ax, n / ja default / add ax, ax / xchg bx, ax / jmp cs:[bx + table]`, its table of n + 1 offsets in the
    // code -- read as instructions, data (TERMINAL's sub_2_2827: "argument in SI" at 29CF, inside its table at 29CD); and the XCHG reads no
    // BX of the caller's, only puts the index there.
    std::set<std::int64_t> switch_xchg;              // the XCHG of a switch
    std::vector<std::pair<std::int64_t, std::int64_t>> switch_tables;   // [from, to) in the code
    for (std::size_t k = 1; k < body.size(); ++k) {
        const Insn& j = body[k];
        if (j.mn != "jmp" || j.operands.empty() || j.operands[0].kind != OperandKind::Memory || j.operands[0].segment != X86_REG_CS ||
            j.operands[0].base != X86_REG_BX || j.operands[0].index != X86_REG_INVALID)
            continue;
        const Insn& x = body[k - 1];
        if (x.mn == "xchg" && (x.op_str == "bx, ax" || x.op_str == "ax, bx")) switch_xchg.insert(x.address);
        for (std::size_t q = k >= 6 ? k - 6 : 0; q < k; ++q) {
            const Insn& c = body[q];
            if (c.mn == "cmp" && c.operands.size() == 2 && c.operands[0].kind == OperandKind::Register && c.operands[0].reg == X86_REG_AX &&
                c.operands[1].kind == OperandKind::Immediate && c.operands[1].imm >= 0 && c.operands[1].imm < 0x400) {
                const std::int64_t table = j.operands[0].disp & 0xFFFF;
                switch_tables.emplace_back(table, table + 2 * (c.operands[1].imm + 1));
            }
        }
    }
    auto in_switch_table = [&](std::int64_t a) {
        return std::any_of(switch_tables.begin(), switch_tables.end(), [&](const auto& t) { return t.first <= a && a < t.second; });
    };
    const Insn* before = nullptr;   // the instruction before this one
    bool es_loaded = false;         // (with anything but what DS holds)
    for (const Insn& ins : body) {
        if (in_switch_table(ins.address)) continue;
        const std::string& mn = ins.mn;
        const std::vector<dsc::Operand>& ops = ins.operands;
        const Regs rg = switch_xchg.contains(ins.address) ? Regs{{}, origin_regs_of(ins).written} : origin_regs_of(ins);
        auto names_of = [](std::span<const std::uint16_t> regs) {
            std::set<std::string> s;
            for (const std::uint16_t r : regs) s.insert(dsc::register_name16(r));
            return s;
        };
        const std::set<std::string> read_names = names_of(rg.read), written_names = names_of(rg.written);
        if (first && ins.bytes.size() >= 2 && ins.bytes[0] == 0x8C && ins.bytes[1] == 0xD8) prologue_ax = true;   // mov ax, ds (Windows far prologue)
        first = false;
        const std::string at4 = text::hex(static_cast<std::uint64_t>(ins.address), 4);
        if (origin_one_of(mn, {"loop", "loope", "loopne", "jcxz", "jecxz"})) {
            add(origin_upper(mn) + " (" + at4 + ")");
        } else if (const std::size_t k = static_cast<std::size_t>(&ins - body.data()); origin_one_of(mn, {"stosb", "stosw"}) && k > 0 && body[k - 1].mn.find("stos") != std::string::npos) {
            // the odd bytes after a REP STOSW: how C clears the rest of an array it sets up (`char text[256] = "";`, NETDI's 29:0406)
        } else if (kStringOps.contains(mn) && !origin_has_rep(ins) && !origin_one_of(mn, {"movsb", "movsw", "movsd"})) {
            add(origin_upper(mn) + " without REP (" + at4 + ")");
        } else if (mn == "int") {
            // (DOS's reads and writes of a disk's sectors return with the caller's flags still on the stack, for it to take off: no C does, not even around an
            // _asm block. Read as C, WINFILE's 3:0B90 took back the wrong words after it, and its locals were reached through another segment)
            if (origin_one_of(ins.op_str, {"0x25", "0x26"})) add("leaves a word on the stack: INT " + ins.op_str + " (" + at4 + ")");
            else add("INT " + ins.op_str + " (" + at4 + ")");
        } else if (mn == "mov" && ops.size() == 2 && ops[1].kind == OperandKind::Register && ops[1].reg == X86_REG_SP &&
                   !(ops[0].kind == OperandKind::Register && ops[0].reg == X86_REG_BP)) {
            // SP copied to reach the stack through another register (no frame): hand-written
            add("reaches the stack through SP (" + at4 + " " + mn + " " + ins.op_str + ")");
        } else if (mn == "mov" && ins.op_str == "ds, ax" && ax_from_ss) {
            // DS made the stack segment (`mov ax, ss / mov ds, ax`): switched by hand, around a call
            add("loads DS with SS (" + at4 + ")");
        } else if (mn == "mov" && ins.op_str.starts_with("ds, word ptr [")) {
            // DS loaded from a variable (a segment it keeps, switched to): compiled code loads DS from a register
            add("loads DS from " + ins.op_str.substr(4) + " (" + at4 + ")");
        } else if (mn == "ljmp") {
            add("a far jump (" + at4 + " " + ins.op_str + ")");
        } else if (mn == "pop" && prev_call && origin_one_of(ins.op_str, {"ax", "bx", "cx", "dx"})) {
            // a word pushed before a call taken back after it as a value (pop, then used)
            pending = Pending{ins.op_str, ins.address, 3};
        } else if (mn == "call" && !ops.empty() && ops[0].kind == OperandKind::Immediate && start < (ops[0].imm & 0xFFFF) && (ops[0].imm & 0xFFFF) < end) {
            // a call into its own body (a far entry that calls the near routine after it)
            add("calls into its own body (" + at4 + " -> " + text::hex(static_cast<std::uint64_t>(ops[0].imm & 0xFFFF), 4) + ")");
        } else if (origin_one_of(mn, {"stc", "clc", "cmc"})) {
            // the carry flag set as a result (callers test it): C has no word for it
            add(origin_upper(mn) + ": a result in the carry flag (" + at4 + ")");
        } else if (const auto machine = kMachineOps.find(mn); machine != kMachineOps.end()) {
            add(std::string(machine->second) + " (" + at4 + ")");
        }
        // Microsoft C 7 and 8 under /G3 move and compute longs in 32-bit registers, and Windows 95's own compiler addresses memory with them too
        // (USER's window structures, past 64 KB of its data segment: `mov eax, [bp+8] / mov ax, [eax+54h]`; our C's __near32). In a module
        // their linker made neither says assembly, but the stack addressed through ESP still does.
        {
            bool any32 = false;
            for (const dsc::Operand& op : ops) {
                if (op.kind == OperandKind::Register && !g3 && kRegs32.contains(op.reg)) any32 = true;
                if (op.kind == OperandKind::Memory && (kRegs32.contains(op.base) || kRegs32.contains(op.index)) && (!g3 || op.base == X86_REG_ESP)) any32 = true;
            }
            if (any32) add("32-bit register (" + at4 + " " + mn + " " + ins.op_str + ")");   // (not the stack pointer push and call imply)
        }
        for (const dsc::Operand& op : ops) {
            // (a JMP through a table in the code segment is how the compiler makes a switch)
            if (op.kind == OperandKind::Memory && op.segment == X86_REG_CS && mn != "jmp") add("reads its code segment (" + at4 + ")");
        }
        if ((rg.has_written(X86_REG_SS) && mn != "pop") || (mn == "pop" && ins.op_str == "ss")) add("loads SS (" + at4 + ")");
        if (rg.has_written(X86_REG_SP) && mn == "mov" && ins.op_str != "sp, bp") add("moves SP (" + at4 + ")");
        if (mn == "enter") frame = true;
        // a place through BP before the function makes its own frame: its caller's frame
        if (!frame && !origin_one_of(mn, {"push", "pop", "inc", "dec", "leave"})) {
            const bool through_bp = std::any_of(ops.begin(), ops.end(), [](const dsc::Operand& op) { return op.kind == OperandKind::Memory && op.base == X86_REG_BP; });
            if (through_bp) add("works in its caller's frame (" + at4 + " " + mn + " " + ins.op_str + ")");
        }
        if (mn == "mov" && ins.op_str == "bp, sp") {
            frame = true;
        } else if (rg.has_written(X86_REG_BP) && !origin_one_of(mn, {"push", "pop", "inc", "dec", "leave", "enter"}) && !frame) {
            add("BP as a plain register (" + at4 + ")");
        }
        // a flag read before anything sets one (a jump on the carry its caller left): an argument in the flags
        // (a string instruction reads only the direction flag, which every C function finds clear)
        const bool string_op = mn.find("movs") != std::string::npos || mn.find("stos") != std::string::npos || mn.find("lods") != std::string::npos ||
                               mn.find("scas") != std::string::npos || mn.find("cmps") != std::string::npos;
        if (rg.has_read(X86_REG_EFLAGS) && !flags_set && !string_op && !origin_one_of(mn, {"pushf", "pushfd"})) add("argument in the flags (" + at4 + " " + mn + ")");
        if (rg.has_written(X86_REG_EFLAGS)) flags_set = true;
        // AX and DX swapped: a 32-bit result's halves put the other way round
        if (mn == "xchg") {
            std::string squeezed;
            for (const char c : ins.op_str) {
                if (c != ' ') squeezed += c;
            }
            const std::size_t comma = squeezed.find(',');
            if (comma != std::string::npos && squeezed.find(',', comma + 1) == std::string::npos) {
                std::string a = squeezed.substr(0, comma), b = squeezed.substr(comma + 1);
                if (a > b) std::swap(a, b);
                if (a == "ax" && b == "dx") add("swaps AX and DX (" + at4 + ")");
                // (a register swapped with memory: `mov ax, [bp+0Ch] / xchg [bp+6], ax / mov [bp+0Ch], ax`, GDI's CREATERECTRGN; the C compiler swaps through
                // two registers, and writes this only where it lends one, a local's place kept for it: `xchg [bp-2], bx` and back, GDI's 24:0989)
                if (squeezed.find('[') != std::string::npos && squeezed.find("[bp-") == std::string::npos) add("swaps a register with memory (" + at4 + ")");
            }
        }
        // AX given back as it came with a bit set, right before the return (`or ax, 1 / retf 2`: USER's VALIDATEWINDOW says "not zero"): a
        // result made of whatever the caller left, not an argument it passes -- the gate judges whether its callers' C gives the same answer
        const std::size_t here = static_cast<std::size_t>(&ins - body.data());
        const bool or_result = mn == "or" && ops.size() == 2 && ops[0].kind == OperandKind::Register && ops[0].reg == X86_REG_AX &&
                               ops[1].kind == OperandKind::Immediate && ops[1].imm != 0 && here + 1 < body.size() &&
                               origin_one_of(body[here + 1].mn, {"ret", "retf"}) && !written.contains("ax");
        if (or_result) add("gives back its caller's AX with bits set (" + at4 + " or ax, " + ins.op_str.substr(ins.op_str.find(',') + 2) + ")");
        // registers read before written (arguments in registers)
        // (SI and DI swapped, both saved and neither used again: SETUPX's 22:36C0 before an `int 21h` that may change them, no argument of its callers)
        const bool idle_swap = mn == "xchg" && (ins.op_str == "di, si" || ins.op_str == "si, di") &&
                               std::all_of(body.begin(), body.end(), [&](const Insn& i) {
                                   return &i == &ins || origin_one_of(i.mn, {"push", "pop"}) || (i.op_str.find("si") == std::string::npos && i.op_str.find("di") == std::string::npos);
                               });
        for (const std::uint16_t r : or_result || idle_swap ? std::span<const std::uint16_t>{} : rg.read) {
            const std::string nm = dsc::register_name16(r);
            if (origin_one_of(nm, {"ax", "bx", "cx", "dx", "si", "di", "al", "ah", "bl", "bh", "cl", "ch", "dl", "dh", "es"}) && !written.contains(nm.substr(0, 1) + "x") &&
                !written.contains(nm) && !origin_one_of(mn, {"push", "xor", "sub"}) && !(mn == "sbb" && ops.size() == 2 && ops[0].reg == ops[1].reg && ops[1].kind == OperandKind::Register) && !(prologue_ax && nm == "ax") && nm != "es" &&
                origin_reaches(code, body, start, nm == "si" || nm == "di" ? nm : nm.substr(0, 1) + "x", ins.address)) {
                add("argument in " + origin_upper(nm) + " (" + at4 + ")");
            }
        }
        // BX, CX or DX pushed before the function set it: what its caller put there, kept (a C prologue saves SI, DI, DS). Popped back right
        // before a return, it is kept for the caller, not taken from it (USER's VALIDATEWINDOW: `push cx / push bx .. pop bx / pop cx / retf 2`):
        // hand-written still, but its callers pass it nothing in a register.
        if (mn == "push" && origin_one_of(ins.op_str, {"bx", "cx", "dx"})) {
            const std::string& r = ins.op_str;
            if (!written.contains(r) && !written.contains("e" + r) && !written.contains(r.substr(0, 1) + "l") && !written.contains(r.substr(0, 1) + "h") &&
                origin_reaches(code, body, start, r, ins.address)) {
                if (origin_restored_before_return(code, ins.address + ins.size, r)) add("keeps " + origin_upper(r) + " for its caller (" + at4 + " push)");
                else add("argument in " + origin_upper(r) + " (" + at4 + " push)");
            }
        }
        // The whole of a 32-bit register read as it came, but by a push or a SHLD (`shld edx, eax, 10h` takes a long apart): an argument in 32 bits, where a 16-bit compiler passes words (KRNL386's 1:528E,
        // `mov eax, [eax + 8]`, called with a pointer in EAX: its C took AX and read nothing)
        if (ins.regs_ok && !origin_one_of(mn, {"push", "shld", "shrd"}) && !(origin_one_of(mn, {"xor", "sub"}) && ops.size() == 2 && ops[0].kind == OperandKind::Register && ops[1].kind == OperandKind::Register && ops[0].reg == ops[1].reg)) {
            for (const char* r : {"eax", "ebx", "ecx", "edx", "esi", "edi"}) {
                const std::string whole = r, half = whole.substr(1);
                const bool set = written.contains(whole) || written.contains(half) || written.contains(half.substr(0, 1) + "l") || written.contains(half.substr(0, 1) + "h");
                const bool reads = std::any_of(ins.regs_read.begin(), ins.regs_read.end(), [&](std::uint16_t x) { return dsc::register_name16(x) == whole; });
                if (!set && reads && ins.op_str.find(whole) != std::string::npos && origin_reaches(code, body, start, half, ins.address))
                    add("argument in the whole of " + origin_upper(whole) + " (" + at4 + " " + mn + " " + ins.op_str + ")");
            }
        }
        // SI or DI pushed, as it came, right after a segment register: a far pointer made of it to pass on
        if (mn == "push" && origin_one_of(ins.op_str, {"si", "di"}) && !written.contains(ins.op_str) && last_push_seg && origin_reaches(code, body, start, ins.op_str, ins.address)) {
            add("argument in " + origin_upper(ins.op_str) + " (" + at4 + " push after a segment)");
        }
        last_push_seg = mn == "push" && origin_one_of(ins.op_str, {"ss", "ds", "es", "cs"});
        // a number put in AX, BX, CX or DX as the last thing before a call through a pointer: the function called takes it there (KRNL386's registry functions,
        // 2:6AB8 and on, `mov ax, 106h / call far [12A8h]`: their C called it with no number, and Windows ended). No C compiler sets one for nothing: a
        // call does not keep them.
        if ((mn == "call" || mn == "lcall") && !ops.empty() && ops[0].kind != OperandKind::Immediate && before != nullptr && before->mn == "mov" &&
            before->operands.size() == 2 && before->operands[0].kind == OperandKind::Register && before->operands[1].kind == OperandKind::Immediate) {
            const std::string given = dsc::register_name16(before->operands[0].reg);
            if (origin_one_of(given, {"ax", "bx", "cx", "dx"}) && !read_names.contains(given))
                add("calls through a pointer with an argument in " + origin_upper(given) + " (" + at4 + " call " + ins.op_str + ")");
        }
        if (mn == "les" || (mn == "mov" && ins.op_str.starts_with("es,"))) es_loaded = true;
        else if (mn == "pop" && ins.op_str == "es") es_loaded = !(before != nullptr && before->mn == "push" && before->op_str == "ds");
        before = &ins;
        // memory reached by a 32-bit offset in ES, FS or GS: no pointer of 16-bit C says it (KRNL386's 3:06CA, `cmp es:[eax], ecx` with ES the flat selector:
        // its C read at DS). A string instruction does so without saying ES (GDI's 8:0976, `les di, [bp+0Eh] / rep movsb` by 32-bit offsets, copies a font's
        // characters: its C wrote them into GDI's own data segment); not where ES is DS.
        for (const dsc::Operand& op : ops) {
            if (op.kind == OperandKind::Memory && (op.segment == X86_REG_ES || op.segment == X86_REG_FS || op.segment == X86_REG_GS) && (!string_op || es_loaded || op.segment != X86_REG_ES) &&
                (kRegs32.contains(op.base) || kRegs32.contains(op.index)))
                add("reaches memory by a 32-bit offset in another segment (" + at4 + " " + mn + " " + ins.op_str + ")");
        }
        // a code address put in a register and called through it (with arguments in others)
        if (mn == "mov" && ops.size() == 2 && ops[0].kind == OperandKind::Register && ops[1].kind == OperandKind::Immediate && starts.contains(ops[1].imm)) {
            code_in[dsc::register_name16(ops[0].reg)] = ops[1].imm;
        } else if (mn == "call" && !ops.empty() && ops[0].kind == OperandKind::Register && code_in.contains(dsc::register_name16(ops[0].reg))) {
            add("calls a code address it put in " + ins.op_str + " (" + at4 + " call " + ins.op_str + ")");
        }
        if (pending && ins.address != pending->at) {
            const std::string& reg = pending->reg;
            const std::set<std::string> alias = {reg, reg.substr(0, 1) + "l", reg.substr(0, 1) + "h"};
            const bool hit_read = std::any_of(read_names.begin(), read_names.end(), [&](const std::string& n) { return alias.contains(n); });
            const bool hit_write = std::any_of(written_names.begin(), written_names.end(), [&](const std::string& n) { return alias.contains(n); });
            if (hit_read) {
                add("takes back a pushed word as a value (" + text::hex(static_cast<std::uint64_t>(pending->at), 4) + " pop " + reg + ")");
                pending.reset();
            } else if (hit_write || pending->left <= 1) {
                pending.reset();
            } else {
                pending->left -= 1;
            }
        }
        prev_call = mn == "call" || mn == "lcall" || (prev_call && mn == "pop");
        if (written_names.contains("ax") || written_names.contains("eax")) ax_from_ss = mn == "mov" && ins.op_str == "ax, ss";
        for (const std::uint16_t r : rg.written) {
            const std::string nm = dsc::register_name16(r);
            written.insert(nm);
            if (nm.size() == 2 && (nm[1] == 'l' || nm[1] == 'h')) written.insert(nm.substr(0, 1) + "x");
            else if (nm.size() == 3 && nm[0] == 'e') written.insert(nm.substr(1));   // (cdq, movsx eax ...: its 16-bit half too)
        }
        if (mn == "call" || mn == "lcall") {   // what a call leaves: its result in DX:AX, and the registers it may use
            for (const char* r : {"ax", "bx", "cx", "dx", "es"}) written.insert(r);
        } else if (mn == "int") {
            for (const char* r : {"ax", "bx", "cx", "dx", "si", "di", "es"}) written.insert(r);
        }
        if ((mn == "call" || mn == "lcall") && !ops.empty() && ops[0].kind == OperandKind::Immediate) {   // (a call to one of the compiler's helpers, linked in and named)
            std::optional<std::int64_t> va;
            if (mn == "call") va = base + (ops[0].imm & 0xFFFF);
            else if (ops.size() == 2) va = (ops[0].imm << 16) + ops[1].imm;
            if (va) {
                const auto named = names.find(*va);
                if (named != names.end() && origin_is_compiler_helper(named->second)) o.compiler.push_back("calls " + named->second);
            }
        }
        // a jump out of the function: into the middle of other code (entry points sharing a body) or to another function (a tail jump): the C
        // compilers of the time do neither
        if (!mn.empty() && mn[0] == 'j' && !ops.empty() && ops[0].kind == OperandKind::Immediate && !(start <= (ops[0].imm & 0xFFFF) && (ops[0].imm & 0xFFFF) < end) && !starts.empty()) {
            add(std::string("jumps ") + (starts.contains(ops[0].imm & 0xFFFF) ? "to another function" : "into the middle of other code") + " (" + at4 + " -> " +
                text::hex(static_cast<std::uint64_t>(ops[0].imm & 0xFFFF), 4) + ")");
        }
        // a return address of its own pushed (push the place to come back to, then jump): hand-made calling
        if (mn == "push" && !ops.empty() && ops[0].kind == OperandKind::Immediate && ins.address < ops[0].imm && ops[0].imm < end &&
            origin_return_address(body, static_cast<std::size_t>(&ins - body.data()), ops[0].imm, start, end)) {
            add("pushes a return address of its own (" + at4 + " push " + text::hex(static_cast<std::uint64_t>(ops[0].imm), 4) + ")");
        }
        if (mn == "iret") add("IRET (" + at4 + ")");
    }
    // The error exit of Windows' parameter validation: `push bp / mov bp, sp / push X`, X the place past the function's own return, where KERNEL's
    // HandleParamError goes, by what is at [bp-2], when a check the function calls finds a parameter wrong (USER's CloseWindow: push 15E0h, its `retf 2` at
    // 15DDh). C has no such word in its frame, and the checks went to whatever was there.
    if (body.size() > 3 && body[0].mn == "push" && body[0].op_str == "bp" && body[1].mn == "mov" && body[1].op_str == "bp, sp" && body[2].mn == "push" &&
        body[2].operands.size() == 1 && body[2].operands[0].kind == OperandKind::Immediate) {
        const std::int64_t exit = body[2].operands[0].imm & 0xFFFF;
        for (const Insn& i : body) {
            if ((i.mn != "ret" && i.mn != "retf") || i.end() != exit) continue;
            add("pushes its error exit (" + text::hex(static_cast<std::uint64_t>(body[2].address), 4) + " push " + text::hex(static_cast<std::uint64_t>(exit), 4) + ")");
            break;
        }
    }
    // A call made while DS is another segment's: KERNEL's LocalInit and InitAtomTable work on the heap of whatever DS says (GDI's 2:045F makes a
    // block, `mov ds, dx`, and its atom table there; its C made the table in GDI's own segment, and GDI did not load). C calls with its own DS.
    // (its own put there on the way in is `_loadds`: AX from DS or a segment's number, then DS from AX)
    {
        bool other = false;
        for (std::size_t k = 0; k < body.size(); ++k) {
            const Insn& i = body[k];
            if ((i.mn == "mov" && i.op_str.starts_with("ds, ")) || i.mn == "lds") {
                bool own = false;
                if (i.op_str == "ds, ax") {
                    for (std::size_t q = k; q-- > 0;) {
                        const std::vector<dsc::Operand>& p = body[q].operands;
                        if (p.empty() || p[0].kind != OperandKind::Register || p[0].reg != X86_REG_AX || body[q].mn == "push") continue;
                        own = body[q].op_str == "ax, ds" || (body[q].mn == "mov" && p.size() == 2 && p[1].kind == OperandKind::Immediate);
                        break;
                    }
                    own = own || (k < 8 && std::none_of(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(k), [](const Insn& b) {
                                      return b.operands.size() == 2 && b.operands[0].kind == OperandKind::Register && b.operands[0].reg == X86_REG_AX;
                                  }));   // (KERNEL's loader writes the segment's number in AX for an entry point)
                }
                other = !own;
            } else if ((i.mn == "pop" && i.op_str == "ds") || leaves(i.mn)) {
                other = false;
            } else if (other && (i.mn == "call" || i.mn == "lcall")) {
                add("calls with another segment in DS (" + text::hex(static_cast<std::uint64_t>(i.address), 4) + ")");
                break;
            }
        }
    }
    // SI or DI changed and never saved: given back changed -- a result, or a pointer moved on for the caller. The C compilers keep both (a
    // register variable is pushed first).
    std::set<std::string> changed, saved;
    for (const Insn& ins : body) {
        if (origin_one_of(ins.mn, {"int", "call", "lcall", "pop"}) || !ins.regs_ok) continue;
        for (const std::uint16_t r : ins.regs_write) {
            const std::string nm = dsc::register_name16(r);
            if (origin_one_of(nm, {"si", "di", "esi", "edi"})) changed.insert(nm);
        }
    }
    for (const Insn& ins : body) {
        if (ins.mn == "push") saved.insert(ins.op_str);
        if (ins.mn.starts_with("pusha")) saved.insert({"si", "di"});   // (SYSDETMG's 5:0378, round its `int 15h`)
    }
    for (const std::string& reg : changed) {
        const std::string tail = reg.substr(reg.size() - 2);
        if (!saved.contains(tail) && !saved.contains("e" + tail)) add("gives " + origin_upper(tail) + " back changed (never saved)");
    }
    // ES read as it came in, on the way straight from the start: an argument in a register no C passes one in (KRNL386's 1:51F2, `mov di, dx / mov dx,
    // es:[di]`; its caller 1:848E is `mov es, [bp+4] / mov bx, 226h / mov dx, 0 / call`, and the C of that call left the block out: Windows hung)
    for (const Insn& ins : body) {
        if (ins.op_str.find("es:[") != std::string::npos || (ins.mn == "mov" && ins.op_str.ends_with(", es"))) {
            add("argument in ES (" + text::hex(static_cast<std::uint64_t>(ins.address), 4) + ")");
            break;
        }
        if (ins.mn == "les" || ((ins.mn == "mov" || ins.mn == "pop") && (ins.op_str == "es" || ins.op_str.starts_with("es,")))) break;
        if (origin_one_of(ins.mn, {"call", "lcall", "int", "jmp", "ljmp", "ret", "retf", "iret"})) break;
    }
    // de-duplicate, keep the first of each kind
    std::set<std::string_view> seen;
    o.evidence.clear();
    for (const std::string& e : evidence) {
        if (seen.insert(origin_kind_of(e)).second) o.evidence.push_back(e);
    }
    o.language = o.evidence.empty() ? Language::C : Language::Assembly;
}

std::int64_t origin_rest(const Code16& code, std::int64_t start, std::int64_t end) {
    const std::vector<Insn> body = origin_body(code, start, end);
    if (body.empty()) return 0;
    std::int64_t own = start;
    for (std::size_t k = 0; k < body.size(); ++k) {
        own = std::max(own, body[k].end());
        if (const auto table = origin_switch_table(body, k); table && table->second <= end) own = std::max(own, table->second);
    }
    const ByteView image = code.bytes();
    end = std::min<std::int64_t>(end, static_cast<std::int64_t>(image.size()));
    for (std::int64_t at = own; at < end; ++at) {   // (0, NOP and INT 3 are what lies between functions)
        const std::uint8_t b = image[static_cast<std::size_t>(at)];
        if (b != 0 && b != 0x90 && b != 0xCC) return own;
    }
    return 0;
}

std::optional<std::int64_t> eax_read_whole_after(const std::vector<dsc::Insn>& body, std::size_t call) {
    const auto among = [](const auto& regs, std::string_view name) {
        return std::any_of(regs.begin(), regs.end(), [&](std::uint16_t r) { return dsc::register_name16(r) == name; });
    };
    for (std::size_t q = call + 1; q < body.size() && q < call + 9; ++q) {
        const Insn& i = body[q];
        if (!i.regs_ok || origin_one_of(i.mn, {"call", "lcall", "jmp", "ljmp", "int", "ret", "retf", "iret"})) return std::nullopt;
        const bool turned = origin_one_of(i.mn, {"ror", "rol"}) && i.op_str == "eax, 0x10";
        if (turned) {   // (mov ax, dx next: DX:AX put together)
            if (q + 1 < body.size() && body[q + 1].op_str.starts_with("ax, ")) return std::nullopt;
            return i.address;
        }
        if (i.op_str == "eax, 0x10" && i.mn == "shl") return std::nullopt;               // (the high half lost)
        if (i.op_str == "eax, eax" && origin_one_of(i.mn, {"xor", "sub"})) return std::nullopt;
        const Regs r = origin_regs_of(i);
        const bool named = i.op_str.find("eax") != std::string::npos;
        const bool only_written = i.op_str.starts_with("eax, ") && i.op_str.find("eax", 5) == std::string::npos && origin_one_of(i.mn, {"mov", "movzx", "movsx", "lea", "pop"});
        if (named && !only_written && i.mn != "pop" && (among(r.read, "eax") || i.mn == "push")) return i.address;
        if (among(r.written, "eax") || among(r.written, "ax") || (named && only_written) || i.mn == "pop" && i.op_str == "eax") return std::nullopt;
    }
    return std::nullopt;
}

std::optional<std::pair<std::string, std::int64_t>> register_given_back(const std::vector<dsc::Insn>& body, std::size_t call, const std::vector<dsc::Insn>& callee) {
    const unsigned changed = registers_changed(callee);
    const auto left = changed != 0 ? read_as_left(body, call, changed) : std::nullopt;
    if (!left) return std::nullopt;
    return std::pair{std::string(left->first), left->second->address};
}

std::optional<std::string> register_handed_on(const std::vector<dsc::Insn>& body, std::size_t call, const std::vector<dsc::Insn>& callee, std::string_view wanted) {
    for (std::size_t b = 0; b < kLeft.size(); ++b)
        if (kLeft[b] == wanted && (registers_changed(callee) >> b & 1) && returned_as_left(body, call, 1u << b) != 0) return std::string(kLeft[b]);
    return std::nullopt;
}

std::optional<std::int64_t> ax_kept_by_callee(const std::vector<dsc::Insn>& body, std::size_t call, const Code16& callee, std::int64_t start) {
    if (!origin_keeps_ax(callee, start)) return std::nullopt;
    const auto is_ax = [](std::uint16_t reg) { return origin_one_of(dsc::register_name16(reg), {"ax", "al", "ah", "eax"}); };
    for (std::size_t q = call; q-- > 0;) {
        const Insn& i = body[q];
        if (!i.regs_ok || i.in_group(dsc::kGroupCall) || i.in_group(dsc::kGroupJump) || origin_one_of(i.mn, {"int", "ret", "retf"})) break;
        const Regs r = origin_regs_of(i);
        if (std::any_of(r.read.begin(), r.read.end(), is_ax)) break;
        if (std::any_of(r.written.begin(), r.written.end(), is_ax)) return i.mn == "mov" ? std::optional(i.address) : std::nullopt;
    }
    return std::nullopt;
}

Result module16(const formats::ne::Module& module, const std::filesystem::path& workdir, dsc::Knowledge& knowledge, const std::map<std::int64_t, std::string>* more,
                const dsc::Policy& policy) {
    dsc::NeDescription d = dsc::describe16(module, workdir, knowledge, policy);
    std::map<std::int64_t, std::string> names;   // the module's functions, by address
    for (const auto& [va, name] : d.names) {
        if (d.where_map.contains(va)) names.emplace(va, name);
    }
    if (more != nullptr) {
        for (const auto& [va, name] : *more) {
            if (names.emplace(va, name).second) d.where_map[va] = dsc::where(va);
        }
    }
    std::map<std::int64_t, std::vector<std::int64_t>> starts;   // segment -> its functions' offsets, ascending
    for (const auto& [va, name] : names) starts[d.where_map.at(va).seg].push_back(d.where_map.at(va).off);
    for (auto& [seg, offsets] : starts) std::sort(offsets.begin(), offsets.end());
    std::map<std::int64_t, Code16> codes;   // each segment's bytes, decoded once
    for (const auto& [seg, image] : d.images) codes.emplace(seg, Code16(image));
    static const Code16 kNoSegment{Bytes{}};
    auto code_of = [&](std::int64_t seg) -> const Code16& {
        const auto it = codes.find(seg);
        return it != codes.end() ? it->second : kNoSegment;
    };
    const bool g3 = std::make_pair(module.header().linker_version, module.header().linker_revision) >= std::make_pair<std::uint8_t, std::uint8_t>(5, 30);   // (C 7 and 8: /G3 makes 32-bit registers)

    Result res;
    for (const auto& [va, name] : names) {
        const dsc::SegOff place = d.where_map.at(va);
        const Code16& code = code_of(place.seg);
        const std::vector<std::int64_t>& offsets = starts.at(place.seg);
        const std::int64_t end = origin_end_of(offsets, place.off, code.size());
        Origin o;
        o.va = va;
        o.name = name;
        judge(o, code, place.off, end, std::set<std::int64_t>(offsets.begin(), offsets.end()), g3, names, dsc::address(place.seg, 0));
        o.rest = origin_rest(code, place.off, end);
        if (g3) compiler_forms(o, code, place.off, end);
        res.functions.emplace(va, std::move(o));
    }
    // A function whose inner addresses a table names (KRNL386's fault chain: a start and an end of the instructions that may fault, with where
    // to go on if they do) was written in assembly: its instructions have to be where the table says, which C's cannot be. Three words side by
    // side -- a start, an end and where to go on -- all instructions of the same function and none its start.
    for (const auto& [seg, offsets] : starts) {
        const Code16& code = code_of(seg);
        const ByteView image = code.bytes();
        const std::int64_t size = code.size();
        std::map<std::int64_t, std::int64_t> inner;   // an instruction that is not a function's first -> that function
        std::vector<char> covered(static_cast<std::size_t>(size), 0);   // the bytes of instructions
        for (std::size_t k = 0; k < offsets.size(); ++k) {
            const std::int64_t off = offsets[k], end = k + 1 < offsets.size() ? offsets[k + 1] : size;
            for (const Insn& ins : code.decode(off, end, true)) {
                if (ins.address != off) inner[ins.address] = off;
                for (std::int64_t q = ins.address; q < ins.address + ins.size && q < size; ++q) covered[static_cast<std::size_t>(q)] = 1;
            }
        }
        std::map<std::int64_t, std::set<std::array<std::int64_t, 4>>> named;   // function -> (segment, table, start, end)
        auto word = [&](std::int64_t o) { return static_cast<std::int64_t>(image[static_cast<std::size_t>(o)]) | (static_cast<std::int64_t>(image[static_cast<std::size_t>(o) + 1]) << 8); };
        for (std::int64_t at = 0; at < size - 5; at += 2) {   // (a table of its own segment, not code)
            bool any_covered = false;
            for (std::int64_t q = at; q < at + 6 && q < size; ++q) any_covered = any_covered || covered[static_cast<std::size_t>(q)] != 0;
            if (any_covered) continue;
            const std::int64_t a = word(at), b = word(at + 2), c = word(at + 4);
            const auto ia = inner.find(a);
            if (a < b && ia != inner.end()) {
                const auto ib = inner.find(b), ic = inner.find(c);
                if (ib != inner.end() && ib->second == ia->second && ic != inner.end() && ic->second == ia->second) named[ia->second].insert({seg, at, a, b});
            }
        }
        for (auto& [va, o] : res.functions) {
            const dsc::SegOff place = d.where_map.at(va);
            const auto hit = named.find(place.off);
            if (place.seg == seg && hit != named.end() && o.language != Language::Assembly) {
                const auto& first = *hit->second.begin();
                o.evidence.push_back(std::format("its instructions {:04x}-{:04x} are named by a table ({}:{:04x})", first[2], first[3], first[0], first[1]));
                o.language = Language::Assembly;
            }
        }
    }
    // A function that calls one taking its arguments in registers, having put them there itself, was written in assembly as well (C passes
    // arguments on the stack)
    std::map<std::pair<std::int64_t, std::int64_t>, const Origin*> by_place;   // (segment, offset) -> its verdict
    for (const auto& [va, o] : res.functions) {
        const dsc::SegOff place = d.where_map.at(va);
        by_place[{place.seg, place.off}] = &o;
    }
    std::set<std::pair<std::int64_t, std::int64_t>> takes_registers;
    for (const auto& [place, o] : by_place) {
        // (not what _fastcall passes: C calls that by its description, whatever the callee is built from; nor what one with a C frame only puts away)
        const Code16& code = code_of(place.first);
        const dsc::RegisterArguments taken = dsc::register_argument_bits(code, place.second);
        const std::vector<Insn> head = code.decode(place.second, place.second + 8, true);
        const bool framed = !head.empty() && (head[0].mn == "enter" || (head.size() > 1 && head[0].op_str == "bp" && head[1].op_str == "bp, sp"));
        const bool arg = std::any_of(o->evidence.begin(), o->evidence.end(), [&](const std::string& e) {
            if (!e.starts_with(kArgumentIn)) return false;
            const std::string_view reg = origin_kind_of(e).substr(kArgumentIn.size());
            if ((reg.starts_with("A") && taken.ax != 0) || (reg.starts_with("B") && taken.bx != 0) || (reg.starts_with("D") && reg != "DI" && taken.dx != 0)) return false;
            return !(framed && (e.ends_with(" push)") || e.ends_with(" push after a segment)")));
        });
        if (arg && o->language == Language::Assembly) takes_registers.insert(place);
    }
    // One that calls such a function, of its segment, with a register C passes nothing in (ES, SI, DI, CX) as it came in takes it itself: KEYBOARD's 9:0B73
    // saves ES, reads the BIOS's data through it, takes it back and has 9:0BAA write at ES:DI, which ENABLE loaded; its C loaded nothing.
    std::map<std::pair<std::int64_t, std::int64_t>, std::set<std::string>> handed;   // what each takes in those
    for (const auto& place : takes_registers) {
        for (const std::string& e : by_place.at(place)->evidence) {
            for (const std::string_view r : {"es", "si", "di", "cx"})
                if (e.starts_with(kArgumentIn) && origin_kind_of(e).substr(kArgumentIn.size()) == origin_upper(std::string(r))) handed[place].insert(std::string(r));
        }
    }
    std::vector<std::pair<std::int64_t, std::string>> found;   // the verdicts to add (made after the walk: the walk reads the table above)
    for (bool again = true; again;) {
        again = false;
        for (const auto& [va, verdict] : res.functions) {
            const std::pair<std::int64_t, std::int64_t> place{d.where_map.at(va).seg, d.where_map.at(va).off};
            const Origin* const o = &verdict;
            if (o->language != Language::Assembly || takes_registers.contains(place)) continue;
            const Code16& code = code_of(place.first);
            std::set<std::string> written;
            std::vector<bool> pushed_es;   // the ES pushed, as it came in or not
            for (const Insn& ins : code.decode(place.second, origin_end_of(starts.at(place.first), place.second, code.size()), true)) {
                if (!ins.regs_ok || origin_one_of(ins.mn, {"jmp", "ljmp", "ret", "retf", "iret", "int", "lcall", "popa", "popaw"})) break;
                if (ins.mn == "call") {
                    if (ins.operands.empty() || ins.operands[0].kind != OperandKind::Immediate) break;
                    const auto callee = by_place.find({place.first, ins.operands[0].imm & 0xFFFF});
                    if (callee == by_place.end() || !takes_registers.contains(callee->first)) break;
                    for (const std::string& r : handed[callee->first]) {
                        if (written.contains(r)) continue;
                        found.emplace_back(va, "argument in " + origin_upper(r) + " (" + text::hex(static_cast<std::uint64_t>(ins.address), 4) + " for " + callee->second->name + ")");
                        takes_registers.insert(place);
                        handed[place].insert(r);
                        again = true;
                    }
                    break;
                }
                if (ins.mn == "push" && ins.op_str == "es") pushed_es.push_back(!written.contains("es"));
                if (ins.mn == "pop" && ins.op_str == "es") {
                    const bool as_it_came = !pushed_es.empty() && pushed_es.back();
                    if (!pushed_es.empty()) pushed_es.pop_back();
                    if (as_it_came) written.erase("es");
                    else written.insert("es");
                    continue;
                }
                for (const std::uint16_t r : origin_regs_of(ins).written) written.insert(dsc::register_name16(r));
            }
        }
    }
    // A result in the flags: the caller jumps on them right after the call (`call 03E4 / je`, GDI's start: the C of 2:03E4 gave the right AX and
    // whatever flags its last instruction left, and GDI did not load). Neither side is C, which has no word for it.
    std::map<std::int64_t, std::int64_t> va_at;   // segment * 0x10000 + offset -> the function there
    for (const auto& [va, o] : res.functions) va_at[d.where_map.at(va).seg * 0x10000 + d.where_map.at(va).off] = va;
    struct HandedOn {
        std::int64_t caller, callee;   // the caller returns with registers as the callee left them
        std::int64_t at;               // the call
        unsigned regs;                 // bits of kLeft
    };
    std::vector<HandedOn> handed_on;
    std::map<std::int64_t, unsigned> read_later;   // function -> the registers some caller reads as it left them
    for (const auto& [va, o] : res.functions) {
        const dsc::SegOff place = d.where_map.at(va);
        const Code16& code = code_of(place.seg);
        const std::vector<Insn> body = code.decode(place.off, origin_end_of(starts.at(place.seg), place.off, code.size()), true);
        for (std::size_t k = 0; k < body.size(); ++k) {
            const Insn& call = body[k];
            const std::vector<dsc::Operand>& ops = call.operands;
            std::int64_t to = -1;
            if (call.mn == "call" && !ops.empty() && ops[0].kind == OperandKind::Immediate) {
                to = place.seg * 0x10000 + (ops[0].imm & 0xFFFF);
            } else if (call.mn == "lcall" && ops.size() == 2 && ops[0].kind == OperandKind::Immediate && ops[1].kind == OperandKind::Immediate) {
                const auto there = d.where_map.find((ops[0].imm << 16) | (ops[1].imm & 0xFFFF));
                if (there != d.where_map.end()) to = there->second.seg * 0x10000 + there->second.off;
            }
            const auto callee = va_at.find(to);
            if (callee == va_at.end() || origin_is_compiler_helper(res.functions.at(callee->second).name)) continue;
            for (std::size_t q = k + 1; q < body.size() && q < k + 6; ++q) {
                const Insn& i = body[q];
                if (!i.regs_ok || origin_one_of(i.mn, {"call", "lcall", "jmp", "ljmp", "int", "pushf", "loop", "jcxz", "ret", "retf", "iret"})) break;
                const auto has = [](const auto& regs) { return std::find(regs.begin(), regs.end(), X86_REG_EFLAGS) != regs.end(); };
                if (has(i.regs_read) && !origin_has_rep(i) && !kStringOps.contains(i.mn)) {
                    const std::string at = text::hex(static_cast<std::uint64_t>(call.address), 4);
                    found.emplace_back(callee->second, "gives its result in the flags (" + o.name + " " + at + ", then " + i.mn + ")");
                    found.emplace_back(va, "reads the flags " + res.functions.at(callee->second).name + " left (" + at + ")");
                    break;
                }
                if (has(i.regs_write)) break;
            }
            // AX given a value that nothing reads before the call, and read after it or handed back as the result: the callee keeps it (KRNL386's 3:143C,
            // `mov ax, es:[si+2] / .. / call 1:7FA4 / .. / ret`, 7FA4 pushing AX and popping it before its return). In C a call takes AX with it: its C
            // gave back what 7FA4 left there for a result.
            if (o.language != Language::Assembly && k > 0) {
                const dsc::SegOff callee_place = d.where_map.at(callee->second);
                if (const auto set_at = ax_kept_by_callee(body, k, code_of(callee_place.seg), callee_place.off)) {
                    found.emplace_back(va, "counts on " + res.functions.at(callee->second).name + " to keep AX (" + text::hex(static_cast<std::uint64_t>(*set_at), 4) + ", then " +
                                               text::hex(static_cast<std::uint64_t>(call.address), 4) + ")");
                }
            }
            if (const auto read = eax_read_whole_after(body, k))
                found.emplace_back(callee->second, "gives its result in the whole of EAX (" + o.name + " " + text::hex(static_cast<std::uint64_t>(call.address), 4) + ", then " +
                                                       text::hex(static_cast<std::uint64_t>(*read), 4) + " reads it)");
            // The other side of it: a register the function gives back changed, read after the call. GDI's 11:233D, `call 006C / test di, di`, 006C giving
            // the place it made in DI: the C called it and went on with its own DI, and GDI wrote through it to a segment's end as Windows started.
            if (o.language != Language::Assembly) {
                const dsc::SegOff there = d.where_map.at(callee->second);
                const Code16& its = code_of(there.seg);
                const std::vector<Insn> callee_body = origin_body(its, there.off, origin_end_of(starts.at(there.seg), there.off, its.size()));
                const unsigned changed = registers_changed(callee_body);
                for (std::size_t b = 0; b < kLeft.size(); ++b)
                    if ((changed >> b & 1) && read_as_left(body, k, 1u << b)) read_later[callee->second] |= 1u << b;
                if (const auto left = register_given_back(body, k, callee_body))
                    found.emplace_back(va, "reads the " + origin_upper(left->first) + " that " + res.functions.at(callee->second).name + " gives back (" +
                                               text::hex(static_cast<std::uint64_t>(call.address), 4) + ", then " + text::hex(static_cast<std::uint64_t>(left->second), 4) + ")");
            }
            if (const unsigned regs = returned_as_left(body, k, (1u << kLeft.size()) - 1)) handed_on.push_back({va, callee->second, call.address, regs});
            // BX, CX or ES read after the call, on some way from it, as the function left it: no C function promises to keep them, nor gives a result there,
            // and hand-written code reads them (KRNL386's callers of its own functions; no C compiler's code reads one after a call before it sets it)
            if (o.language != Language::Assembly) continue;
            for (std::size_t b = 0; b < 3; ++b)
                if (read_as_left(body, k, 1u << b)) read_later[callee->second] |= 1u << b;
            if (const auto left = read_as_left(body, k, 7))
                found.emplace_back(callee->second, "its caller reads what it left in " + origin_upper(std::string(left->first)) + " (" + o.name + " " +
                                                       text::hex(static_cast<std::uint64_t>(call.address), 4) + ", then " + text::hex(static_cast<std::uint64_t>(left->second->address), 4) + " " +
                                                       left->second->mn + " " + left->second->op_str + ")");
        }
    }
    // ... and one a caller reads that only calls another function and returns: what that one left there. GDI's 1:36A2 gives a font's flags in BL to
    // 3C02, which goes back with them to 22AA's `or cl, bl`: its C left anything there, and the first thing drawn called through a null pointer.
    for (bool again = true; again;) {
        again = false;
        for (const HandedOn& h : handed_on) {
            const auto wanted = read_later.find(h.caller);
            if (wanted == read_later.end()) continue;
            const unsigned regs = wanted->second & h.regs & ~read_later[h.callee];
            if (regs == 0) continue;
            const dsc::SegOff there = d.where_map.at(h.callee);
            const Code16& its = code_of(there.seg);
            const unsigned given = regs & registers_changed(origin_body(its, there.off, origin_end_of(starts.at(there.seg), there.off, its.size())));
            if (given == 0) continue;   // (it does not touch them, or puts them away)
            read_later[h.callee] |= given;
            again = true;
            for (std::size_t b = 0; b < kLeft.size(); ++b)
                if (given >> b & 1)
                    found.emplace_back(h.callee, "a caller of its caller reads what it left in " + origin_upper(std::string(kLeft[b])) + " (" + res.functions.at(h.caller).name + " " +
                                                     text::hex(static_cast<std::uint64_t>(h.at), 4) + " returns with it)");
        }
    }
    for (auto& [va, o] : res.functions) {
        if (o.language == Language::Assembly) continue;
        const dsc::SegOff place = d.where_map.at(va);
        const Code16& code = code_of(place.seg);
        const std::int64_t end = origin_end_of(starts.at(place.seg), place.off, code.size());
        const std::vector<Insn> body = code.decode(place.off, end, true);
        for (std::size_t k = 0; k < body.size(); ++k) {
            const Insn& ins = body[k];
            const Insn* const before = k > 0 ? &body[k - 1] : nullptr;
            if (ins.mn == "call" && !ins.operands.empty() && ins.operands[0].kind == OperandKind::Immediate) {
                const std::int64_t to = ins.operands[0].imm & 0xFFFF;   // (a call back down wraps round)
                const auto callee = by_place.find({place.seg, to});
                // (or a number put in a register right before: no C compiler sets one for nothing. KRNL386's 1:9A81, `mov ax, 0Eh / call 9B0D`)
                if (before != nullptr && callee != by_place.end() && !origin_is_compiler_helper(callee->second->name) && before->mn == "mov" && before->operands.size() == 2 &&
                    before->operands[0].kind == OperandKind::Register && before->operands[1].kind == OperandKind::Immediate) {
                    const std::string given = dsc::register_name16(before->operands[0].reg);
                    const dsc::RegisterArguments taken = dsc::register_argument_bits(code, to);
                    if ((given == "ax" && taken.ax == 0) || (given == "bx" && taken.bx == 0) || (given == "dx" && taken.dx == 0) || given == "cx") {
                        found.emplace_back(va, "calls " + callee->second->name + " with an argument in " + origin_upper(given) + " (" + text::hex(static_cast<std::uint64_t>(ins.address), 4) + ")");
                        break;
                    }
                }
                if (takes_registers.contains({place.seg, to}) && callee != by_place.end()) {
                    // (whether it put them there or passes its own caller's on: C can do neither)
                    found.emplace_back(va, "calls " + callee->second->name + " with arguments in registers (" + text::hex(static_cast<std::uint64_t>(ins.address), 4) + ")");
                    break;
                }
                // (one that keeps DS in its frame round a call of assembly that leaves DS changed needs it kept: C makes no such promise)
                if (callee != by_place.end() && callee->second->language == Language::Assembly && std::find(o.compiler.begin(), o.compiler.end(), kKeepsDs) != o.compiler.end() &&
                    std::any_of(callee->second->evidence.begin(), callee->second->evidence.end(), [](const std::string& e) { return e.starts_with(kLoadsDs); })) {
                    found.emplace_back(va, "keeps DS for its caller round a call of " + callee->second->name + ", which loads it (" + text::hex(static_cast<std::uint64_t>(ins.address), 4) + ")");
                    break;
                }
            }
        }
    }
    for (const auto& [va, evidence] : found) {
        Origin& o = res.functions.at(va);
        o.evidence.push_back(evidence);
        o.language = Language::Assembly;
    }
    return res;
}

std::string report(std::string_view module_name, const Result& result, bool list) {
    const Summary s = result.summary();
    std::string out = std::format("{}: {} functions -- {} C, {} assembly\n", module_name, result.functions.size(), s.c, s.assembly);
    for (std::size_t i = 0; i < s.reasons.size() && i < 12; ++i) out += std::format("  {:4}  {}\n", s.reasons[i].second, s.reasons[i].first);
    if (list) {
        for (const auto& [va, o] : result.functions) {
            const std::vector<std::string>& src = !o.evidence.empty() ? o.evidence : o.compiler;
            std::string ev;
            const std::size_t shown = std::min<std::size_t>(src.size(), o.evidence.empty() ? 2 : 3);
            for (std::size_t i = 0; i < shown; ++i) ev += (i != 0 ? "; " : "") + src[i];
            out += std::format("  {:<28} {:<9} {}\n", o.name, to_text(o.language), ev);
        }
    }
    return out;
}

cli::Command command(const Environment& environment) {
    cli::Command c;
    c.name = "origin";
    c.summary = "which functions of a 16-bit module were written in assembly";
    c.params = {
        cli::Positional{"module", "a corpus name or a file"},
        cli::Option{"--list", "", "a line for each function: its language and why", cli::Arg::Flag},
    };
    c.handler = [environment](const cli::Args& a) {
        const std::string module = a.required("module");
        std::error_code ec;
        std::optional<std::filesystem::path> path;
        if (std::filesystem::is_regular_file(fs::from_text(module), ec)) path = fs::from_text(module);
        else if (environment.retail) path = environment.retail(module);
        if (!path || path->empty()) {
            out("no module '{}'\n", module);
            return kExitUsage;
        }
        const std::string name = fs::to_text(path->filename());
        dsc::NoKnowledge none;
        const std::filesystem::path work = environment.scratch / "origin" / text::lower(name);
        fs::make_dirs(work);
        const Result r = module16(formats::ne::Module::open_file(*path), work, environment.knowledge != nullptr ? *environment.knowledge : none);
        out_text(report(name, r, a.flag("list")));
        return kExitOk;
    };
    return c;
}

}  // namespace cb::decompile::origin
