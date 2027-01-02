// decompile/describe_ne_facts.cpp -- NE: how a function returns (its arguments, its result, jumps by return, forwards)
// and what the callers say (see describe.hpp).
// cb-unity: alone

#include <algorithm>
#include <deque>

#include "core/capstone_api.hpp"
#include "decompile/conventions.hpp"
#include "decompile/describe_internal.hpp"

namespace cb::decompile::describe {

using namespace detail;

namespace {

bool hits(const std::vector<std::uint16_t>& regs, std::initializer_list<int> set) {
    for (std::uint16_t r : regs)
        for (int s : set)
            if (r == s) return true;
    return false;
}
bool hits_ax(const std::vector<std::uint16_t>& regs) { return hits(regs, {X86_REG_AX, X86_REG_AL, X86_REG_AH, X86_REG_EAX}); }
bool hits_dx(const std::vector<std::uint16_t>& regs) { return hits(regs, {X86_REG_DX, X86_REG_DL, X86_REG_DH, X86_REG_EDX}); }
bool writes_sp(const Insn& i) {
    return std::find(i.regs_write.begin(), i.regs_write.end(), X86_REG_SP) != i.regs_write.end();
}
bool ends_flow(std::string_view m) { return eq_any(m, {"ret", "retf", "iret", "jmp", "ljmp"}); }

std::set<std::int64_t> jump_targets(const std::vector<Insn>& ins) {
    std::set<std::int64_t> t;
    for (const Insn& i : ins)
        if (i.in_group(kGroupJump) && i.imm_first()) t.insert(i.first_imm() & 0xFFFF);
    return t;
}

// A function's instructions decoded in a line, put right where one of its jumps lands inside a decoded instruction: data among the code -- a
// switch's table of offsets after its last case -- read as instructions swallows the start of what follows it. The code is decoded again from
// where the jump lands, and what lay between the last jump or return before it and there, reached by no jump, is left out: bytes nothing runs.
// WRITE's sub_70_0000 keeps its table at 70:00EF and its return at 70:00FD, which `add [bp+di+2EDh], al` at 00FC swallowed: no return was seen
// to carry its DX:AX, and its callers' C read one word of it.
std::vector<Insn> decode_resynced(const Code16& code, std::int64_t start, std::int64_t end) {
    std::vector<Insn> ins = function_code(code, start, end, true);
    for (int round = 0; round < 16; ++round) {
        std::set<std::int64_t> starts;
        for (const Insn& i : ins) starts.insert(i.address);
        std::optional<std::int64_t> inside;
        for (const std::int64_t t : jump_targets(ins))
            if (t > start && t < end && !starts.contains(t)) {
                for (const Insn& i : ins)
                    if (i.address < t && t < i.end()) {
                        inside = t;
                        break;
                    }
                if (inside) break;
            }
        if (!inside) break;
        const std::set<std::int64_t> targets = jump_targets(ins);
        std::vector<Insn> kept;
        for (const Insn& i : ins)
            if (i.end() <= *inside) kept.push_back(i);
        // (back to the last jump or return: what follows it up to here is reached by no jump, and is the data)
        while (!kept.empty() && !ends_flow(kept.back().mn) && !targets.contains(kept.back().address)) kept.pop_back();
        std::vector<Insn> tail = code.decode(*inside, end, true);
        kept.insert(kept.end(), std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
        ins = std::move(kept);
    }
    return ins;
}

// Where the table of a switch's jump lies, from its operand (`word ptr cs:[bx + 2322h]`). One from 8000h on is written as a distance below zero: DSKMAINT's
// 4:C164, `jmp word ptr cs:[bx - 3E97h]`, has its table at C169h.
std::optional<std::int64_t> switch_table(std::string_view operand) {
    if (!operand.starts_with("word ptr cs:[") || !operand.ends_with(']')) return std::nullopt;
    const bool high = contains(operand, " - 0x");
    const std::size_t sign = operand.find(high ? " - 0x" : " + 0x");
    if (sign == std::string_view::npos) return std::nullopt;
    const auto distance = number_of(operand.substr(sign + 3, operand.size() - sign - 4));
    if (!distance || *distance < 0 || *distance > 0xFFFF) return std::nullopt;
    return high ? (0x10000 - *distance) & 0xFFFF : *distance;
}

// The instructions of a function that lies from `from` to `end`. A switch's table of offsets is no code: read in one line, a function ended there, or at the
// first bytes of it that are no instruction. A table (`jmp word ptr cs:[bx + 2322h]`) is stepped over, up to the first place it sends to; past other bytes that
// decode to nothing, the reading goes on at the next place a jump of the function lands (a jump it can come to: SYSDETMG's 5:B05E has a table of numbers behind
// its return, and what looks like a jump in there led on to a "cli"). `cases`: the places its tables send to are added.
// `decode(a, b)`: those from a up to b, in a line.
template <class Decode>
std::vector<Insn> past_tables(const Decode& decode, ByteView code, std::int64_t from, std::int64_t end, std::set<std::int64_t>* cases) {
    const auto word = [&](std::int64_t at) -> std::int64_t { return code[static_cast<std::size_t>(at)] | code[static_cast<std::size_t>(at + 1)] << 8; };
    std::vector<Insn> out;
    std::set<std::int64_t> lands;   // (where its jumps and tables go)
    bool comes = true;              // (false behind a return or a jump, up to the next place something lands)
    for (std::int64_t pos = from; pos < end;) {
        std::vector<Insn> ins = decode(pos, end);
        std::int64_t next = end, cut = end;
        comes = true;
        for (const Insn& i : ins) {
            if (i.address >= cut) break;
            comes = comes || lands.contains(i.address);
            const bool here = comes;
            if (i.mn.starts_with("ret") || i.mn.starts_with("iret") || i.mn == "jmp" || i.mn == "ljmp") comes = false;
            const auto to = i.mn.starts_with('j') || i.mn.starts_with("loop") ? number_of(i.op_str) : std::nullopt;
            if (to && here && i.mn != "ljmp") lands.insert(*to & 0xFFFF);
            const std::int64_t table = i.mn == "jmp" ? switch_table(i.op_str).value_or(-1) : -1;
            if (table < i.end() || table + 1 >= cut) continue;
            std::int64_t stop = end;
            for (std::int64_t at = table; at + 1 < stop; at += 2) {
                const std::int64_t to_case = word(at);
                if (to_case < from || to_case >= end) {
                    stop = at;
                    break;
                }
                lands.insert(to_case);
                if (cases != nullptr) cases->insert(to_case);
                if (to_case > table) stop = std::min(stop, to_case);
            }
            if (stop <= table) continue;
            cut = table;
            next = stop;
        }
        std::erase_if(ins, [&](const Insn& i) { return i.end() > cut; });
        const std::int64_t reached = ins.empty() ? pos : ins.back().end();
        out.insert(out.end(), std::make_move_iterator(ins.begin()), std::make_move_iterator(ins.end()));
        if (cut == end) {   // (no table: read to its end, or to bytes that are no instruction)
            if (reached >= end) break;
            const auto on = lands.upper_bound(reached);
            next = on == lands.end() ? end : *on;
        }
        pos = std::max(next, pos + 1);
    }
    return out;
}

}  // namespace

std::vector<Insn> function_code(const Code16& code, std::int64_t from, std::int64_t end, bool detail, std::set<std::int64_t>* cases) {
    from = std::clamp<std::int64_t>(from, 0, code.size());
    return past_tables([&](std::int64_t a, std::int64_t b) { return code.decode(a, b, detail); }, code.bytes(), from, std::clamp<std::int64_t>(end, from, code.size()), cases);
}

std::vector<Insn> function_code(ByteView code, std::int64_t from, std::int64_t end, bool detail) {
    const auto size = static_cast<std::int64_t>(code.size());
    from = std::clamp<std::int64_t>(from, 0, size);
    return past_tables([&](std::int64_t a, std::int64_t b) { return decode16(code.subspan(static_cast<std::size_t>(a), static_cast<std::size_t>(b - a)), a, detail); }, code, from,
                       std::clamp<std::int64_t>(end, from, size), nullptr);
}

namespace {

// A code segment's instructions, function by function (function_code). Read in one line from its start, a segment ended at the first bytes that are no
// instruction: SETUPX's segment 22 was read to 2345h of its 789Ch, and what its callers say of a function (what they push, whether they read its AX or DX) was
// unknown for every call past there.
std::vector<Insn> segment_code(const NeDescription& d, std::int64_t seg, bool detail) {
    const Code16& code = d.relocated(seg);
    const std::int64_t size = code.size();
    std::set<std::int64_t> starts{0, size};
    for (const auto& [va, name] : d.names)
        if (const SegOff w = where(va); w.seg == seg && w.off < size) starts.insert(w.off);
    std::vector<Insn> out;
    for (auto it = starts.begin(); std::next(it) != starts.end(); ++it) {
        std::vector<Insn> ins = function_code(code, *it, *std::next(it), detail);
        out.insert(out.end(), std::make_move_iterator(ins.begin()), std::make_move_iterator(ins.end()));
    }
    return out;
}

// Bytes a push puts on the 16-bit stack (2, or 4 for a 32-bit one), 0 for anything else.
std::int64_t push_bytes(const Insn& i) {
    if (i.mn != "push") return 0;
    if (i.imm_first()) return !i.bytes.empty() && i.bytes[0] == 0x66 ? 4 : 2;   // (`push dword 0` reads "0": GDI's 42:084F lost four of its twelve bytes)
    return (i.op_str.starts_with("e") || i.op_str.starts_with("dword")) ? 4 : 2;
}
// Bytes a plain `ret` / `retf` takes off for the address it goes to (none when it also removes arguments: `retf 6` is a
// function's own return).
std::int64_t return_pops(const Insn& i) {
    if ((i.mn != "ret" && i.mn != "retf") || !i.op_str.empty()) return 0;
    return i.mn == "ret" ? 2 : 4;
}

// "ax, 0x1f" / "ax, 31"
bool ax_const(std::string_view os) { return os.starts_with("ax, ") && is_num_lit(os.substr(4)); }

// Does an operand begin with a number: a place in the code? (Below 10 the decoder writes it in decimal: `call 0` is the function at the start of its
// segment, and looked for as "0x" no caller of LZEXPAND's 10:0000 was seen, whose far pointer lost its segment.)
bool names_place(std::string_view op) { return !op.empty() && op.front() >= '0' && op.front() <= '9'; }

// The direct call at `i` by its target place ("call 0x.." near, "lcall 0x.., 0x.." far into the module), or none. A far
// call to an import (selector >= 0xE000) is none, as the callers write it.
std::optional<SegOff> direct_call_target(const Insn& i, std::int64_t seg) {
    if (i.mn == "call" && names_place(i.op_str) && !contains(i.op_str, ","))
        return SegOff{static_cast<std::uint32_t>(seg), static_cast<std::uint32_t>(number_of(i.op_str).value_or(0) & 0xFFFF)};
    if (i.mn == "lcall" && contains(i.op_str, ",") && names_place(i.op_str)) {
        const std::vector<std::string_view> parts = text::split(i.op_str, ", ");
        const std::int64_t s = number_of(parts[0]).value_or(0), o = number_of(parts.at(1)).value_or(0);
        if (s < kExternSelector) return where((s << 16) | o);
    }
    return std::nullopt;
}
// Where a far call of relocated code goes, an import's stand-in address too. (By its text: `Code16::one` decodes without operands, and what asked for
// them was told of no far call at all.)
std::optional<Va> far_call_goes(const Insn* i) {
    if (i == nullptr || i->mn != "lcall" || !contains(i->op_str, ",") || !names_place(i->op_str)) return std::nullopt;
    const std::vector<std::string_view> parts = text::split(i->op_str, ", ");
    return static_cast<Va>(number_of(parts[0]).value_or(0) << 16 | (number_of(parts.at(1)).value_or(0) & 0xFFFF));
}
// The import a far call goes to (relocated code: its stand-in address), or none.
const std::string* import_called(const NeDescription& d, const Insn& i) {
    if (i.mn != "lcall" || !contains(i.op_str, ",") || !names_place(i.op_str)) return nullptr;
    const std::vector<std::string_view> parts = text::split(i.op_str, ", ");
    const std::int64_t at = (number_of(parts[0]).value_or(0) << 16 | number_of(parts.at(1)).value_or(0)) - (static_cast<std::int64_t>(kExternSelector) << 16);
    if (at < 0 || at % 16 != 0 || static_cast<std::size_t>(at / 16) >= d.imports.size()) return nullptr;
    return &d.imports[static_cast<std::size_t>(at / 16)];
}
bool is_direct_call(const Insn& i) {
    return (i.mn == "call" && names_place(i.op_str) && !contains(i.op_str, ",")) ||
           (i.mn == "lcall" && contains(i.op_str, ",") && names_place(i.op_str));
}

}  // namespace

// Is ins[k] a return that is a jump -- the instructions straight before it push exactly what it takes off
// (`push dx / push ax / retf`, `push ax / ret`), none of them a place jumped to, and what they push is not a return
// address popped earlier? It goes to the address pushed, the stack as the function was entered: a tail call through a
// pointer. VER's sub_4_003E jumps so to the LZEXPAND function GetProcAddress gave it (`mov dx, [4] / mov ax, [2] ... push
// dx / push ax / retf`). USER's 1:81F5 is not one: `pop ax / pop dx / pop bx / pop cx ... push dx / push ax / retf` takes
// its arguments off by hand and returns to where it was called from -- what is pushed was last set by a pop, and is left
// a return (as is anything not found).
bool jump_by_return(const std::vector<Insn>& ins, std::size_t k, const std::set<std::int64_t>& targets) {
    const std::int64_t want = return_pops(ins[k]);
    if (!want || targets.count(ins[k].address)) return false;
    std::int64_t got = 0;
    std::ptrdiff_t j = static_cast<std::ptrdiff_t>(k) - 1;
    std::vector<std::string> regs;
    while (j >= 0 && got < want) {
        const Insn& pj = ins[static_cast<std::size_t>(j)];
        const std::int64_t n = push_bytes(pj);
        if (!n || pj.end() != ins[static_cast<std::size_t>(j) + 1].address) return false;
        got += n;
        if (got < want && targets.count(pj.address)) return false;
        regs.push_back(pj.op_str);
        --j;
    }
    if (got != want) return false;
    // (what set each pushed register last, straight back from the pushes: a constant pushed is an address of its own --
    // `push seg / push off / retf`)
    for (const std::string& reg : regs) {
        if (reg.starts_with("0x") || reg.starts_with("word ptr") || reg.starts_with("cs") || reg.starts_with("ss") ||
            reg.starts_with("ds") || reg.starts_with("es") || is_dec_lit(reg))
            continue;
        bool found = false;
        for (std::ptrdiff_t qi = j; qi >= 0; --qi) {
            const Insn& q = ins[static_cast<std::size_t>(qi)];
            if (ends_flow(q.mn)) break;   // (what is before is not on the way in)
            if (!q.regs_ok) return false;
            const bool wrote = std::any_of(q.regs_write.begin(), q.regs_write.end(), [&](std::uint16_t w) { return register_name16(w) == reg; });
            if (wrote) {
                if (q.mn == "pop") return false;   // (a return address given back)
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

// The addresses of returns that are jumps (jump_by_return), in every code segment.
std::vector<Va> return_jumps(const NeDescription& d) {
    std::vector<Va> out;
    for (const auto& [seg, image] : d.images) {   // (ascending segment order)
        if (!d.code.empty() && !d.code.contains(seg)) continue;
        const std::vector<Insn> ins = segment_code(d, seg, true);
        const std::set<std::int64_t> targets = jump_targets(ins);
        for (std::size_t k = 0; k < ins.size(); ++k) {
            const Insn& i = ins[k];
            if ((i.mn == "ret" || i.mn == "retf") && i.op_str.empty() && jump_by_return(ins, k, targets)) out.push_back(address(seg, i.address));
        }
    }
    return out;
}

// Bytes of arguments a function takes off the stack itself at its start: its return address popped (one word near, two
// far), then more words popped, then the return address pushed back. nullopt when it does not start so.
std::int64_t pushed_under_return(const Code16& code, std::int64_t off) {
    std::int64_t at = off;
    for (int k = 0; k < 3; ++k) {   // (the word loaded, and a jump to where its like goes on: GDI's 1:6B76, `mov cl, 80h / jmp 6B7Ch`)
        const Insn* i = code.one(at);
        if (i == nullptr) return 0;
        if (i->mn == "mov" && eq_any(before_comma(i->op_str), {"ax", "bx", "cx", "dx", "al", "bl", "cl", "dl"})) {
            at = i->end();
        } else if (const auto to = i->mn == "jmp" ? number_of(i->op_str) : std::nullopt) {
            at = *to & 0xFFFF;
        } else {
            break;
        }
    }
    const std::vector<Insn> ins = code.decode(at, at + 8, false, 3);
    if (ins.size() < 3 || ins[0].mn != "pop" || !eq_any(ins[0].op_str, {"eax", "ebx", "ecx", "edx"})) return 0;
    return ins[1].mn == "push" && eq_any(ins[1].op_str, {"ax", "bx", "cx", "dx"}) && ins[2].mn == "push" && ins[2].op_str == ins[0].op_str ? 2 : 0;
}

std::optional<std::int64_t> popped_by_hand(const Code16& code, std::int64_t off, Distance kind) {
    std::vector<Insn> ins = code.decode(off, off + 40, false);
    if (ins.size() > 20) ins.resize(20);
    const std::int64_t words = kind == Distance::Far ? 2 : 1;
    const auto in_regs = [](std::string_view s) { return eq_any(s, {"ax", "bx", "cx", "dx", "si", "di", "bp", "es"}); };
    const auto wide = [](std::string_view s) { return eq_any(s, {"eax", "ebx", "ecx", "edx", "esi", "edi"}); };
    // (leaves the stack and the flow alone)
    const auto quiet = [](const Insn& i) {
        return !eq_any(i.mn, {"push", "pop", "call", "lcall", "ret", "retf", "jmp", "ljmp", "int", "enter", "leave", "pushf", "popf",
                              "pusha", "popa"}) &&
               !i.mn.starts_with("j") && !contains(i.op_str, "sp");
    };
    std::size_t k = 0;
    while (k < ins.size() && k < 3 && quiet(ins[k])) ++k;   // (IsIconic: `mov cl, 20h / test ax, ...` first)
    if (k < ins.size() && ins[k].mn == "call" && names_place(ins[k].op_str) && !contains(ins[k].op_str, ",")) {
        // a helper does it for it (USER's PostQuitMessage, GetSysColor: `call 8128`, which pops its own return address, this
        // one's, and the arguments, pushes this one's back and `jmp bx` home): the helper's pops past its own return address
        // are this function's own
        const std::int64_t helper = number_of(ins[k].op_str).value_or(0) & 0xFFFF;
        if (helper != off) {
            std::vector<Insn> h = code.decode(helper, helper + 40, false);
            if (h.size() > 20) h.resize(20);
            if (kind == Distance::Far && h.size() > 3 && h[0].mn == "pop" && in_regs(h[0].op_str) && h[1].mn == "pop" && wide(h[1].op_str) &&
                h[1].op_str.substr(1) != h[0].op_str) {
                // both words of this function's return address at once (Windows 95 USER's GetSysColor: `pop bx / pop eax / pop cx / push eax / .. / jmp bx`;
                // without its argument the edit control's C asked for no colour, and a disabled one was drawn in black)
                std::int64_t taken = 0;
                std::size_t q = 2;
                while (q < h.size() && h[q].mn == "pop" && (in_regs(h[q].op_str) || wide(h[q].op_str))) taken += wide(h[q++].op_str) ? 4 : 2;
                if (taken == 0 || q >= h.size() || h[q].mn != "push" || h[q].op_str != h[1].op_str) return std::nullopt;
                for (++q; q < h.size() && quiet(h[q]) && before_comma(h[q].op_str) != h[0].op_str;) ++q;
                return q < h.size() && h[q].mn == "jmp" && h[q].op_str == h[0].op_str ? std::optional<std::int64_t>(taken) : std::nullopt;
            }
            std::vector<std::string> hp;
            std::size_t j = 0;
            while (j < h.size() && h[j].mn == "pop" && in_regs(h[j].op_str)) hp.push_back(h[j++].op_str);
            if (static_cast<std::int64_t>(hp.size()) > 1 + words) {
                while (j < h.size() && j < 14 && quiet(h[j])) ++j;
                std::vector<std::string> back;
                for (std::size_t q = j; q < std::min(h.size(), j + static_cast<std::size_t>(words)); ++q)
                    if (h[q].mn == "push") back.push_back(h[q].op_str);
                bool home = false;
                for (std::size_t q = j + static_cast<std::size_t>(words); q < std::min(h.size(), j + static_cast<std::size_t>(words) + 6); ++q)
                    if (h[q].mn == "jmp" && h[q].op_str == hp[0]) home = true;
                std::vector<std::string> want;   // the return address as it came: hp[1:1 + words], last popped first
                for (std::int64_t q = std::min<std::int64_t>(1 + words, static_cast<std::int64_t>(hp.size())) - 1; q >= 1; --q)
                    want.push_back(hp[static_cast<std::size_t>(q)]);
                if (back == want && home) return 2 * (static_cast<std::int64_t>(hp.size()) - 1 - words);
            }
        }
        return std::nullopt;
    }
    if (kind == Distance::Far && k < ins.size() && ins[k].mn == "pop" && wide(ins[k].op_str)) {
        // both words of its return address at once (Windows 95 USER's IsWindow: `pop ebx / xor eax, eax / pop ax / push ebx`)
        const std::string home = ins[k].op_str;
        std::int64_t taken = 0;
        for (std::size_t q = k + 1; q < std::min<std::size_t>(ins.size(), k + 12); ++q) {
            const Insn& i = ins[q];
            if (i.mn == "push" && i.op_str == home) return taken > 0 ? std::optional<std::int64_t>(taken) : std::nullopt;
            const std::string_view first = before_comma(i.op_str);
            if (contains(first, std::string_view(home).substr(1)) || (home.ends_with('x') && first.size() == 2 && first[0] == home[1] && eq_any(first.substr(1), {"l", "h"})))
                return std::nullopt;   // (its return address changed)
            if (i.mn == "pop" && (in_regs(i.op_str) || wide(i.op_str))) taken += wide(i.op_str) ? 4 : 2;
            else if (!quiet(i)) return std::nullopt;
        }
        return std::nullopt;
    }
    std::vector<std::string> pops;
    while (k < ins.size() && ins[k].mn == "pop" && in_regs(ins[k].op_str)) pops.push_back(ins[k++].op_str);
    if (static_cast<std::int64_t>(pops.size()) <= words) return std::nullopt;
    while (k < ins.size() && k < 12 && quiet(ins[k])) {   // (GetAsyncKeyState: `xor ah, ah` between)
        const std::string_view first = before_comma(ins[k].op_str);
        for (std::int64_t q = 0; q < std::min<std::int64_t>(words, static_cast<std::int64_t>(pops.size())); ++q)
            if (contains(first, pops[static_cast<std::size_t>(q)])) return std::nullopt;   // (its return address changed: not given back)
        ++k;
    }
    std::vector<std::string> back;
    for (std::size_t q = k; q < std::min(ins.size(), k + static_cast<std::size_t>(words)); ++q)
        if (ins[q].mn == "push") back.push_back(ins[q].op_str);
    // (the return address pushed back as it came: the last popped of it first)
    std::vector<std::string> want;
    for (std::int64_t q = std::min<std::int64_t>(words, static_cast<std::int64_t>(pops.size())) - 1; q >= 0; --q) want.push_back(pops[static_cast<std::size_t>(q)]);
    if (back != want) return std::nullopt;
    return 2 * (static_cast<std::int64_t>(pops.size()) - words);
}

// The prologue of a far function that Windows calls (exports, callbacks): `mov ax,ds` or `push ds; pop ax`, `nop`,
// `inc bp; push bp` -- the odd BP marking a far frame.
bool windows_far_prologue(ByteView code, std::int64_t off) {
    if (off < 0 || static_cast<std::size_t>(off) >= code.size()) return false;
    const ByteView head = code.subspan(static_cast<std::size_t>(off), std::min<std::size_t>(6, code.size() - static_cast<std::size_t>(off)));
    auto starts = [&](std::initializer_list<int> p) {
        return head.size() >= p.size() && std::equal(p.begin(), p.end(), head.begin());
    };
    // (with its `inc bp`, or, as GDI's and the drivers' assembly has it, without: the three bytes before are what Windows rewrites at load to take DS
    // from the module's own data. Its AX is that and no argument: GDI's GetDCState, taken for a _fastcall by the `push ax` that follows, ran on its
    // caller's data segment as C)
    return starts({0x8C, 0xD8, 0x90, 0x45}) || starts({0x1E, 0x58, 0x90, 0x45}) || starts({0x45, 0x55}) || starts({0x8C, 0xD8, 0x90, 0x55}) ||
           starts({0x1E, 0x58, 0x90, 0x55});
}

bool loader_gives_data(ByteView code, std::int64_t off) {
    if (off < 0 || static_cast<std::size_t>(off) + 3 > code.size()) return false;
    const ByteView head = code.subspan(static_cast<std::size_t>(off), 3);
    return head[2] == 0x90 && ((head[0] == 0x8C && head[1] == 0xD8) || (head[0] == 0x1E && head[1] == 0x58));
}

// The bytes of arguments a function reads -- through BP, after the prologue sets it (`enter`, or `push bp / mov bp, sp`)
// -- or nullopt when it keeps no such frame (its reads are not known here).
std::optional<std::int64_t> args_read(const Code16& code, std::int64_t start, std::int64_t end, Distance kind) {
    if (windows_far_prologue(code.bytes(), start)) return std::nullopt;
    const std::vector<Insn> ins = function_code(code, start, std::min(end, start + 0x4000), true);
    std::size_t k;
    if (!ins.empty() && ins[0].mn == "enter") {
        k = 1;
    } else if (ins.size() > 1 && ins[0].mn == "push" && ins[0].op_str == "bp" && ins[1].mn == "mov" && ins[1].op_str == "bp, sp") {
        k = 2;
    } else {
        return std::nullopt;
    }
    const std::int64_t first = kind == Distance::Far ? 6 : 4;   // (past the saved BP and the return address)
    std::int64_t most = 0;
    for (std::size_t q = k; q < ins.size(); ++q) {
        const Insn& i = ins[q];
        if (eq_any(i.mn, {"mov", "lea", "pop", "xchg"}) && i.op_str.starts_with("bp")) break;   // (BP made something else: no longer the frame)
        for (std::size_t o = 0; o < i.operands.size(); ++o) {
            const Operand& op = i.operands[o];
            if (op.kind == OperandKind::Memory && op.base == X86_REG_BP && op.index == 0 && (op.segment == 0 || op.segment == X86_REG_SS) &&
                op.disp >= first) {
                // (a far pointer loaded or called through is four bytes, whatever Capstone says)
                const std::int64_t size = i.mn == "lea" ? 2 : eq_any(i.mn, {"les", "lds", "lss", "lfs", "lgs", "lcall", "ljmp"}) ? 4 : op.size;
                most = std::max(most, op.disp + std::max<std::int64_t>(size, 2) - first);
            }
        }
    }
    return most + (most & 1);
}

// A function that takes its return address off first and goes back by a jump through the register it took it into -- `pop cx / .. / jmp cx`, with nothing
// put in it between -- returns there: its jump is made a `ret` (USER's 12:4E5A, a huge pointer's sum in DX:AX: no return seen, its callers' C
// took a word, and WINFILE's drive list read segment 0).
void jumps_back_as_returns(std::vector<Insn>& ins) {
    if (ins.empty() || ins[0].mn != "pop" || !eq_any(ins[0].op_str, {"ax", "bx", "cx", "dx", "si", "di"})) return;
    const std::string r = ins[0].op_str, wide = "e" + r, low = r.substr(0, 1) + "l", high = r.substr(0, 1) + "h";
    const bool halves = r.back() == 'x';
    for (std::size_t k = 1; k < ins.size(); ++k) {   // (up to the first thing put in it: what is read may run on into the next function)
        Insn& i = ins[k];
        for (const std::uint16_t w : i.regs_write)
            if (const std::string n = register_name16(w); n == r || n == wide || (halves && (n == low || n == high))) return;
        if (i.mn != "jmp" || i.op_str != r) continue;
        i.mn = "ret";
        i.op_str.clear();
        i.operands.clear();
        i.groups = 1u << kGroupRet;
    }
}

// What a function returns, by its instructions: 2 when on a way to one of its returns the last thing to set AX is its own
// (past the prologue's `mov ax, ds` / `push ds; pop ax` / `mov ax, DGROUP` ahead of `mov ds, ax`, and not a `pop ax` -- AX
// given back as it came) or a call (what the callee left there goes back as it came); 4 when DX is set there as well.
// 0 when no return is seen to carry anything. Walked back from each return through its straight run of instructions.
// 0 as well when a way to a return sets AX nowhere past that prologue: AX is then the data segment the prologue loaded -- a
// register as it came, not a result -- and a function that returns nothing on one way returns nothing at all (LZEXPAND's
// LZDONE: `dec word ptr [32h] / jne` straight to the return, the other way copying globals through AX) -- unless on
// another way AX is set and not read again before the return (LMOUSE31's CPLAPPLET: `mov ax, 0 / jmp` to the return; DS on
// its other way is a nonzero answer as well). `voided`, given a list, has what the other ways would have made it appended
// (results() keeps that where a caller reads AX after all), and `passes` is emptied.
std::int64_t result_bytes(const Code16& code, std::int64_t start, std::int64_t end, std::vector<PassOn>* passes,
                          std::vector<std::int64_t>* voided) {
    std::vector<Insn> ins = decode_resynced(code, start, end);
    jumps_back_as_returns(ins);
    const std::int64_t N = static_cast<std::int64_t>(ins.size());
    auto insn = [&](std::int64_t q) -> const Insn& { return ins[static_cast<std::size_t>(q)]; };
    // (Windows' own prologue loads DS seventh or eighth: `mov ax, ds` or `push ds; pop ax`, `nop`, `inc bp; push bp; mov bp,
    // sp; push ds; mov ds, ax`)
    const bool windows = windows_far_prologue(code.bytes(), start);
    std::int64_t headk = -1;
    for (std::int64_t q = 0; q < std::min<std::int64_t>(N, windows ? 8 : 6); ++q)
        if (insn(q).mn == "mov" && insn(q).op_str == "ds, ax") {
            headk = q;
            break;
        }
    const std::int64_t prologue = headk >= 0 ? insn(headk).end() : start;
    // (AX there is the data segment -- the caller's, which Windows makes the module's own, or DGROUP's `mov ax, seg` -- not
    // an argument loaded into DS)
    const std::int64_t k = headk >= 0 ? headk : 0;
    const bool ds_in_ax = headk >= 0 && (windows || (k > 0 && insn(k - 1).mn == "mov" && ax_const(insn(k - 1).op_str)));
    const std::set<std::int64_t> targets = jump_targets(ins);
    // every way into each instruction: the one before it (unless that one jumps away or returns) and every jump to it
    std::unordered_map<std::int64_t, std::int64_t> at;
    for (std::int64_t q = 0; q < N; ++q) at[insn(q).address] = q;
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> into;   // lookup only
    for (std::int64_t q = 0; q < N; ++q) {
        const Insn& i = insn(q);
        if (q + 1 < N && !ends_flow(i.mn)) into[insn(q + 1).address].push_back(i.address);
        if (i.in_group(kGroupJump) && i.imm_first()) into[i.first_imm() & 0xFFFF].push_back(i.address);
    }
    static const std::vector<std::int64_t> kNone;
    auto into_of = [&](std::int64_t a) -> const std::vector<std::int64_t>& {
        const auto it = into.find(a);
        return it == into.end() ? kNone : it->second;
    };
    // (a `pop dx` hands DX a value -- `push ax ... pop dx` -- unless the function saves DX itself, when it is DX given back)
    const bool saves_dx = std::any_of(ins.begin(), ins.end(), [](const Insn& i) { return i.mn == "push" && (i.op_str == "dx" || i.op_str == "edx"); });
    if (passes) {   // a jump on into another function's body: its result is that one's
        for (const Insn& i : ins)
            if (i.mn == "jmp" && i.imm_first() && !(start <= (i.first_imm() & 0xFFFF) && (i.first_imm() & 0xFFFF) < end))
                passes->push_back({PassOn::Kind::Into, i.first_imm() & 0xFFFF});
    }
    auto reads_dx = [](const Insn& p, const std::vector<std::uint16_t>& r) { return p.mn == "int" || hits_dx(r); };   // (an `int` reads what it is handed: DOS's DS:DX)

    auto read_after = [&](std::int64_t a) {
        // DX read from what sets AX on to the return, along the way it runs (a conditional jump's fall-through; a jump
        // followed): USER's 21:58E6 `mov ds, dx`, GDI's 4:168F `cmp dx, di` -- DX still in use there, not handed back
        for (int n = 0; n < 24; ++n) {
            const auto it = at.find(a);
            if (it == at.end()) return true;
            const Insn& p = insn(it->second);
            if (p.mn == "ret" || p.mn == "retf") return false;
            if (!p.regs_ok) return true;
            if (reads_dx(p, p.regs_read)) return true;
            if (p.in_group(kGroupCall)) return true;
            a = (p.mn == "jmp" && p.imm_first()) ? (p.first_imm() & 0xFFFF) : p.end();
        }
        return true;
    };

    auto segment_in_dx = [&](std::int64_t a) {
        // Before what sets AX, along the straight run into it: the first thing to set DX is a segment register put there
        // (`mov dx, es`) -- the selector of a far pointer that goes back in DX:AX (KRNL386's `mov es, sel / mov dx, es / mov
        // ax, es:[off]`) -- or an argument nothing reads again before the return (SUWIN's 3:319C `mov ax, [bp+6] / mov dx,
        // [bp+8] / ... sub ax, cx / add ax, 1FEh / leave / retf`: a pointer into the segment it was given; a compiler writes
        // no DX it will not use). A number or a sum there is as often scratch, and is left out.
        const auto pit = at.find(a);
        bool read;
        if (pit == at.end()) {
            read = true;
        } else {
            const Insn& p = insn(pit->second);
            read = !p.regs_ok || reads_dx(p, p.regs_read) || read_after(a);
        }
        for (int n = 0; n < 8; ++n) {
            const std::vector<std::int64_t>& prev = into_of(a);
            if (prev.size() != 1 || !at.count(prev[0]) || prev[0] < prologue) return false;
            a = prev[0];
            const Insn& p = insn(at[a]);
            if (p.in_group(kGroupCall)) return false;
            if (!p.regs_ok) return false;
            if (hits_dx(p.regs_write)) {
                std::string_view src;
                if (p.mn == "mov") {
                    const std::size_t kk = p.op_str.rfind(", ");
                    src = kk == std::string::npos ? std::string_view(p.op_str) : std::string_view(p.op_str).substr(kk + 2);
                }
                return eq_any(src, {"es", "ds", "ss", "cs"}) || (src.starts_with("word ptr [bp + ") && !read);
            }
            read = read || reads_dx(p, p.regs_read);   // (DX read on the way: scratch)
        }
        return false;
    };

    // (`bare`: a way to a return sets no AX past the prologue; `evident`: on one, what sets AX last is not read again before
    // the return -- `mov ax, 0 / jmp done` -- a value set for the caller, where one read on the way -- `mov ax, [34h] / mov
    // [44h], ax` -- was a scratch copy)
    // A number put in AX with DX as a call left it, neither read nor set since: the function returns a word, whatever it hands on elsewhere -- a compiler
    // that returns a long sets both halves (SETUPX's 2:37A8, a dialog's procedure: `mov ax, 1` after EndDialog on most ways, SetWindowLong's result on one).
    const auto left_in_dx = [&](const Insn& sets) {
        const std::vector<std::string> ops = split_strip_commas(sets.op_str);
        const bool zero = eq_any(sets.mn, {"xor", "sub"}) && ops.size() == 2 && ops[0] == "ax" && ops[1] == "ax";
        const bool number = sets.mn == "mov" && ops.size() == 2 && ops[0] == "ax" && !sets.operands.empty() && sets.operands.back().kind == OperandKind::Immediate;
        if (!zero && !number) return false;
        std::int64_t on = sets.end();   // (on to the return, straight or by jumps: DX set on the way is the other half)
        for (int n = 0;; ++n) {
            const auto it = at.find(on);
            if (n == 24 || it == at.end()) return false;
            const Insn& p = insn(it->second);
            if (p.mn == "ret" || p.mn == "retf") break;
            if (!p.regs_ok || p.in_group(kGroupCall) || reads_dx(p, p.regs_read) || hits_dx(p.regs_write)) return false;
            if (p.in_group(kGroupJump) && (p.mn != "jmp" || !p.imm_first())) return false;
            on = p.mn == "jmp" ? p.first_imm() & 0xFFFF : p.end();
        }
        std::set<std::int64_t> seen;
        std::vector<std::int64_t> back = into_of(sets.address);
        while (!back.empty()) {
            const std::int64_t a = back.back();
            back.pop_back();
            if (a < prologue || !at.count(a) || !seen.insert(a).second) continue;
            const Insn& p = insn(at[a]);
            if (p.in_group(kGroupCall)) return true;
            if (!p.regs_ok || reads_dx(p, p.regs_read) || hits_dx(p.regs_write)) continue;
            for (std::int64_t q : into_of(a)) back.push_back(q);
        }
        return false;
    };
    std::int64_t best = 0;
    bool bare = false, evident = false, word = false;
    struct Work {
        std::int64_t a;
        bool wide;
        std::int64_t steps;
        bool opaque, used;
    };
    for (std::int64_t k_ret = 0; k_ret < N; ++k_ret) {
        const Insn& i = insn(k_ret);
        if (i.mn != "ret" && i.mn != "retf") continue;
        if (jump_by_return(ins, static_cast<std::size_t>(k_ret), targets)) {
            // (a jump through the address pushed: what the function jumped to returns -- a call's result, passed on; DX:AX
            // here were the address, not a result)
            if (passes) passes->push_back({PassOn::Kind::Unknown, 0});
            else best = std::max<std::int64_t>(best, 2);
            continue;
        }
        // back from the return along every way into it, to what last set AX on each (DX set too makes it four bytes only
        // right at the end -- `mov ax, lo / mov dx, hi` -- or by what sets AX itself: DX on the way is as often a scratch
        // register)
        std::vector<Work> work;
        for (std::int64_t p : into_of(i.address)) work.push_back({p, false, 0, false, false});
        std::set<std::tuple<std::int64_t, bool, bool, bool>> seen;
        while (!work.empty()) {
            const Work w0 = work.back();
            work.pop_back();
            const std::int64_t a = w0.a;
            const bool wide = w0.wide, used = w0.used;
            bool opaque = w0.opaque;
            const std::int64_t steps = w0.steps;
            if (at.count(a) && ds_in_ax && a < prologue && !opaque) bare = true;   // (into the prologue, AX still its DS)
            if (seen.count({a, wide, opaque, used}) || !at.count(a) || a < prologue) continue;
            seen.insert({a, wide, opaque, used});
            const Insn& p = insn(at[a]);
            // (an interrupt's results are not all in what Capstone says it writes)
            opaque = opaque || eq_any(p.mn, {"int", "into", "int3"});
            if (p.in_group(kGroupCall)) {
                if (passes) {   // (its size is the callee's: see results())
                    if (p.imm_first() && p.bytes[0] == 0xE8) passes->push_back({PassOn::Kind::Near, p.first_imm() & 0xFFFF});
                    else if (p.mn == "lcall" && p.imm_first()) passes->push_back({PassOn::Kind::Far, p.address});
                    else passes->push_back({PassOn::Kind::Unknown, 0});
                    best = std::max<std::int64_t>(best, wide ? 4 : 0);
                } else {
                    best = std::max<std::int64_t>(best, wide ? 4 : 2);   // the callee's result, passed on
                }
                continue;
            }
            if (!p.regs_ok) continue;
            if (hits_ax(p.regs_write)) {
                if (p.mn != "pop") {
                    word = word || (!wide && left_in_dx(p));
                    best = std::max<std::int64_t>(best, (wide || hits_dx(p.regs_write) || segment_in_dx(p.address)) ? 4 : 2);
                    evident = evident || !used;
                }
                continue;
            }
            // (`or dx, ax / jne` asks whether the far pointer there is null: neither what it leaves in DX nor what was there before is half of a
            // result. NDDENB's _NDDETIMESLICE and 53 more that return nothing, MNMSHCO's SWL_ENUMERATESHAREDWINDOWS, were taken for longs)
            const bool asks = p.mn == "or" && p.op_str == "dx, ax";
            const bool wn = wide || (hits_dx(p.regs_write) && !asks && steps < 3 && (p.mn != "pop" || !saves_dx));
            const bool u = used || hits_ax(p.regs_read);
            // (nor a `dec bp` of the ending an exported function of Windows has, `dec bp / dec bp / mov sp, bp / pop ds / pop bp / dec bp`: with its three counted,
            // LZEXPAND's LZSEEK returned the low half of its long)
            const bool takes_down = p.mn == "pop" || p.mn == "leave" || p.mn == "push" || (p.mn == "dec" && p.op_str == "bp");
            const std::int64_t ns = asks ? std::max<std::int64_t>(steps + 1, 3) : steps + (takes_down ? 0 : 1);
            for (std::int64_t q : into_of(a)) work.push_back({q, wn, ns, opaque, u});
        }
    }
    if (bare && !evident && (best || (passes && !passes->empty()))) {
        if (voided) voided->push_back(best ? best : 2);
        if (passes) passes->clear();
        return 0;
    }
    if (word && !bare) {
        if (passes) passes->clear();
        return 2;
    }
    return best;
}

// (TWAIN's sub_1_6160 ends `call 1:A8F6 / mov al, 1`: described as a word, its C returned the high byte of what the callee left, which no C has)
bool returns_byte(const Code16& code, std::int64_t start, std::int64_t end, const std::function<bool(const PassOn&)>& byte_callee) {
    std::vector<Insn> ins = decode_resynced(code, start, end);
    jumps_back_as_returns(ins);
    const std::set<std::int64_t> targets = jump_targets(ins);
    for (const std::int64_t t : targets)
        if (t < start || t >= end) return false;   // (it goes on in another function: that one's result)
    std::unordered_map<std::int64_t, std::size_t> at;
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> into;
    for (std::size_t q = 0; q < ins.size(); ++q) {
        at[ins[q].address] = q;
        if (q + 1 < ins.size() && !ends_flow(ins[q].mn)) into[ins[q + 1].address].push_back(ins[q].address);
        if (ins[q].in_group(kGroupJump) && ins[q].imm_first()) into[ins[q].first_imm() & 0xFFFF].push_back(ins[q].address);
    }
    // (code nothing goes to is no way into anything: Microsoft's compiler leaves the jumps after a switch's cases and a `return`)
    std::set<std::int64_t> reached;
    for (std::vector<std::int64_t> work{start}; !work.empty();) {
        const std::int64_t a = work.back();
        work.pop_back();
        const auto here = at.find(a);
        if (here == at.end() || !reached.insert(a).second) continue;
        const Insn& i = ins[here->second];
        if (eq_any(i.mn, {"jmp", "ljmp"}) && !i.imm_first()) return false;   // (a switch's table: what it goes to is not seen here)
        if (i.in_group(kGroupJump) && i.imm_first()) work.push_back(i.first_imm() & 0xFFFF);
        if (!ends_flow(i.mn)) work.push_back(i.end());
    }
    // where the prologue ends, which loads DS through AX; and the room a stack probe makes, written as `sub sp, N / xor ax, ax`
    std::int64_t prologue = start;
    for (std::size_t q = 0; q < std::min<std::size_t>(ins.size(), 10); ++q) {
        const bool room = q > 0 && ins[q].mn == "xor" && ins[q].op_str == "ax, ax" && ins[q - 1].mn == "sub" && ins[q - 1].op_str.starts_with("sp, ");
        if ((ins[q].mn == "mov" && ins[q].op_str == "ds, ax") || room) prologue = ins[q].end();
    }
    bool made = false;   // (a way on which nothing is set returns nothing: COMMCTRL's 3:3378 hands a byte on, or leaves AX alone)
    for (std::size_t r = 0; r < ins.size(); ++r) {
        if ((ins[r].mn != "ret" && ins[r].mn != "retf") || !reached.contains(ins[r].address)) continue;
        if (jump_by_return(ins, r, targets)) return false;
        // (address, what is behind it): the ways into it are followed back. An AX made before AL is set is a value of its own that is done with,
        // where something read it (`and ax, 0FFh / cmp ax, 0 / .. / mov al, 1`), and else the word whose high byte is returned (`xor ax, ax / mov al, 1`)
        enum class Behind { Nothing, Low, LowAndRead };
        std::set<std::pair<std::int64_t, Behind>> seen;
        std::vector<std::pair<std::int64_t, Behind>> work{{ins[r].address, Behind::Nothing}};
        while (!work.empty()) {
            const auto [here, behind] = work.back();
            const bool low = behind != Behind::Nothing;
            work.pop_back();
            if (!seen.insert({here, behind}).second) continue;
            if (here <= prologue) {
                if (!into.contains(here)) continue;
            }
            const auto ways = into.find(here);
            if (ways == into.end()) return false;
            for (const std::int64_t a : ways->second) {
                if (a < prologue || !reached.contains(a)) continue;
                const Insn& p = ins[at[a]];
                if (p.in_group(kGroupCall)) {
                    if (low) continue;
                    PassOn t;
                    if (p.imm_first() && p.bytes[0] == 0xE8) t = {PassOn::Kind::Near, p.first_imm() & 0xFFFF};
                    else if (p.mn == "lcall" && p.imm_first()) t = {PassOn::Kind::Far, p.address};
                    if (!byte_callee || !byte_callee(t)) return false;
                    made = true;
                    continue;
                }
                if (!p.regs_ok || eq_any(p.mn, {"int", "into", "int3"})) return false;
                if (hits(p.regs_write, {X86_REG_AX, X86_REG_AH, X86_REG_EAX})) {
                    if (behind != Behind::LowAndRead) return false;
                    continue;
                }
                Behind next = behind;
                if (!low && hits(p.regs_write, {X86_REG_AL})) next = Behind::Low, made = true;
                else if (low && hits(p.regs_read, {X86_REG_AX, X86_REG_AH, X86_REG_EAX})) next = Behind::LowAndRead;
                work.push_back({a, next});
            }
        }
    }
    return made;
}

// `J` lines: each switch jump through a table in its own code segment, `jmp word ptr cs:[reg + table]`, with the places its
// table sends to. The analysis finds the table by the range it can prove for the index -- and the range it proves can be
// wrong: USER's 1:03A5 indexes by a byte offset known to be even (the code tested the low four bits, then shifted), the
// analysis took odd offsets too, read garbage words as places, and followed them through half the segment (sub_1_032E:
// 1.5 GB). Here the table is read as the code bounds it: the compare that guards the jump (`cmp reg, n` / `ja`), the index
// a byte offset unless doubled before (`shl bx, 1` / `add bx, bx`) -- and no further than where the code it sends to begins.
std::vector<std::string> jump_tables(const NeDescription& d) {
    std::vector<std::string> lines;
    for (const auto& [sg, codeb] : d.segment_bytes) {
        const Code16& seg = d.loaded(sg);
        const ByteView code = codeb;
        std::size_t at = 0;
        for (;;) {
            // a `jmp word ptr cs:[...]` starts 2E FF
            while (at + 1 < code.size() && !(code[at] == 0x2E && code[at + 1] == 0xFF)) ++at;
            if (at + 1 >= code.size()) break;
            const std::int64_t here = static_cast<std::int64_t>(at);
            const std::vector<Insn> got = seg.decode(here, here + 8, false, 1);
            at += 1;
            if (got.empty() || got[0].mn != "jmp") continue;
            const Insn& jmp = got[0];
            // `word ptr cs:[(bx|si|di) + 0x<hex>]` as a whole
            std::string reg;
            std::int64_t table = 0;
            {
                static constexpr std::string_view kPre = "word ptr cs:[";
                const std::string_view os = jmp.op_str;
                if (!(os.starts_with(kPre) && os.size() > kPre.size() + 2 + 5 && os.back() == ']')) continue;
                const std::string_view r = os.substr(kPre.size(), 2), rest = os.substr(kPre.size() + 2);
                if (!eq_any(r, {"bx", "si", "di"}) || (!rest.starts_with(" + 0x") && !rest.starts_with(" - 0x"))) continue;
                const auto found = switch_table(os);
                if (!found) continue;
                reg = r;
                table = *found;
            }
            // the guard: back from the jump, the last conditional branch on an unsigned compare
            std::vector<Insn> back;
            const std::int64_t iaddr = jmp.address;
            for (std::int64_t start = std::max<std::int64_t>(0, iaddr - 24); start < iaddr; ++start) {   // (a decode in step with the jump)
                std::vector<Insn> cand = seg.decode(start, iaddr, false);
                if (!cand.empty() && cand.back().end() == iaddr) {
                    std::int64_t sum = 0;
                    for (const Insn& c : cand) sum += c.size;
                    if (sum == iaddr - start) {
                        back = std::move(cand);
                        break;
                    }
                }
            }
            if (back.empty()) continue;
            std::optional<std::int64_t> bound;
            bool doubled = false;
            // (the index doubled in another register and moved into this one: Microsoft C's `add ax, ax / xchg bx, ax` -- TERMINAL's
            // sub_2_2827 read 6 of its 11 places, the last four cases lost)
            std::set<std::string> index = {reg};
            for (std::ptrdiff_t k = static_cast<std::ptrdiff_t>(back.size()) - 1; k >= 0; --k) {
                const Insn& i = back[static_cast<std::size_t>(k)];
                if (i.mn == "xchg" || i.mn == "mov") {
                    const std::size_t cm = i.op_str.find(", ");
                    if (cm != std::string::npos) {
                        const std::string a = i.op_str.substr(0, cm), b = i.op_str.substr(cm + 2);
                        if (index.contains(a) && b.size() == 2 && std::isalpha(static_cast<unsigned char>(b[0])) && b[1] == 'x') index.insert(b);
                        else if (i.mn == "xchg" && index.contains(b) && a.size() == 2 && a[1] == 'x') index.insert(a);
                    }
                }
                for (const std::string& r : index) {
                    if (((i.mn == "shl" || i.mn == "sal") && i.op_str == r + ", 1") || (i.mn == "add" && i.op_str == r + ", " + r)) doubled = true;
                    // (or a copy of itself added: `mov cx, [bp+6] / mov ax, cx / cmp ax, 5 / ja / add ax, cx / xchg bx, ax`, SETUPX's 8:01CE, whose table
                    // was read half as long and its last three cases lost)
                    if (i.mn == "add" && i.op_str.starts_with(r + ", ") && i.op_str.size() == 6) {
                        const std::string copy = i.op_str.substr(4);
                        for (std::ptrdiff_t q = k - 1; q >= 0; --q) {
                            const Insn& b = back[static_cast<std::size_t>(q)];
                            if (b.mn == "mov" && (b.op_str == r + ", " + copy || b.op_str == copy + ", " + r)) doubled = true;
                            if (!eq_any(b.mn, {"cmp", "test", "push"}) && !b.mn.starts_with('j')) break;   // (anything else may set one of them)
                        }
                    }
                }
                // index <= bound (1) or < bound (0)
                const int inclusive = i.mn == "ja" || i.mn == "jbe" ? 1 : i.mn == "jae" || i.mn == "jb" ? 0 : -1;
                if (inclusive >= 0 && k > 0 && back[static_cast<std::size_t>(k) - 1].mn == "cmp") {
                    const std::string& cos = back[static_cast<std::size_t>(k) - 1].op_str;
                    // `<word>, <number>`
                    const std::size_t cm = cos.find(", ");
                    if (cm != std::string::npos && cm > 0 &&
                        std::all_of(cos.begin(), cos.begin() + static_cast<std::ptrdiff_t>(cm), [](unsigned char c) { return std::isalnum(c) || c == '_'; }) &&
                        is_num_lit(std::string_view(cos).substr(cm + 2)))
                        bound = number_of(std::string_view(cos).substr(cm + 2)).value_or(0) + inclusive - 1;   // (largest index)
                    break;
                }
            }
            if (!bound || *bound < 0 || *bound > 0x400) continue;
            const std::int64_t count = doubled ? *bound + 1 : *bound / 2 + 1;
            std::vector<std::int64_t> targets;
            for (std::int64_t k = 0; k < count; ++k) {
                const std::int64_t p = table + 2 * k;
                if (p + 2 > static_cast<std::int64_t>(code.size())) break;
                const std::int64_t t = word_at(code, p);
                if ((table <= t && t < table + 2 * count) || t >= static_cast<std::int64_t>(code.size())) break;   // (into the table itself: past its end)
                targets.push_back(t);
            }
            if (!targets.empty()) {
                std::string joined;
                for (std::size_t q = 0; q < targets.size(); ++q) {
                    if (q) joined += ",";
                    joined += hx(address(sg, targets[q]));
                }
                lines.push_back("J\t" + hx(address(sg, iaddr)) + "\t" + joined);
            }
        }
    }
    return lines;
}

// the bytes of arguments the caller takes off right after the call ins[j] -- `add sp, n`, or `pop bx` / `pop cx` a word
// each (never DX, where a result's high word comes back) -- or 0
std::int64_t caller_cleanup(const std::vector<Insn>& ins, std::size_t j) {
    if (j + 1 >= ins.size()) return 0;
    const Insn& nxt = ins[j + 1];
    if (nxt.mn == "add" && nxt.op_str.starts_with("sp, ") && is_num_lit(std::string_view(nxt.op_str).substr(4))) {
        const std::int64_t n = number_of(std::string_view(nxt.op_str).substr(4)).value_or(0);
        return (0 < n && n < 0x100 && n % 2 == 0) ? n : 0;
    }
    std::int64_t words = 0;
    for (std::size_t q = j + 1; q < std::min(ins.size(), j + 4); ++q) {
        if (ins[q].mn == "pop" && (ins[q].op_str == "bx" || ins[q].op_str == "cx")) ++words;
        else break;
    }
    return 2 * words;
}

namespace {

// nothing after the call ins[j] touches the stack before the frame's LEAVE
bool leave_follows(const std::vector<Insn>& ins, std::size_t j) {
    for (std::size_t q = j + 1; q < std::min(ins.size(), j + 12); ++q) {
        const Insn& p = ins[q];
        if (p.mn == "leave" || (p.mn == "mov" && p.op_str == "sp, bp")) return true;
        if (eq_any(p.mn, {"push", "pop", "pushf", "popf", "enter", "ret", "retf"}) || p.in_group(kGroupCall) || p.in_group(kGroupJump)) return false;
        if (!p.regs_ok || writes_sp(p)) return false;
    }
    return false;
}

// the bytes pushed just before the call ins[j] (back to a jump target, the prologue, or anything else that moves SP);
// `push cs` of a near call to a far function not counted
// (`stopped`: the address of the instruction the count ended at)
std::int64_t pushed_before(const std::vector<Insn>& ins, std::size_t j, const std::set<std::int64_t>& targets, std::int64_t* stopped = nullptr) {
    std::int64_t pushed = 0;
    std::ptrdiff_t n = static_cast<std::ptrdiff_t>(j);
    if (n > 0 && ins[static_cast<std::size_t>(n) - 1].mn == "push" && ins[static_cast<std::size_t>(n) - 1].op_str == "cs") --n;
    for (std::ptrdiff_t q = n - 1; q >= 0; --q) {
        const Insn& p = ins[static_cast<std::size_t>(q)];
        if (stopped != nullptr) *stopped = p.address;
        if (p.mn == "push") {
            pushed += p.first_size() == 4 ? 4 : 2;
            if (targets.count(p.address)) break;
            continue;
        }
        if (p.in_group(kGroupCall) || p.in_group(kGroupJump) || eq_any(p.mn, {"ret", "retf", "pop", "leave", "enter"}) || targets.count(p.address)) break;
        if (!p.regs_ok || writes_sp(p)) break;
    }
    return pushed;
}

// The bytes pushed for the call ins[j] on every way to it, back to a call, a return, a pop, the prologue or anything else that moves SP: where ways
// join, each is counted. Nullopt when they do not push the same (NETDI's 11:0CF2 pushes one of two far pointers, each on its own way, and then
// five words that both ways share).
std::optional<std::int64_t> pushed_on_all_ways(const std::vector<Insn>& ins, std::size_t j, std::int64_t prologue) {
    std::map<std::int64_t, std::vector<std::size_t>> sources;   // a place: the jumps to it
    for (std::size_t k = 0; k < ins.size(); ++k)
        if (ins[k].in_group(kGroupJump) && ins[k].imm_first()) sources[ins[k].first_imm() & 0xFFFF].push_back(k);
    std::map<std::size_t, std::optional<std::int64_t>> known;   // before ins[k]: the bytes pushed on every way there
    std::set<std::size_t> open;                                 // (being counted: a way that comes round to itself is no answer)
    const std::function<std::optional<std::int64_t>(std::size_t)> before = [&](std::size_t k) -> std::optional<std::int64_t> {
        if (ins[k].address <= prologue) return 0;
        if (const auto it = known.find(k); it != known.end()) return it->second;
        if (open.size() > 400 || !open.insert(k).second) return std::nullopt;
        const auto through = [&](std::size_t q) -> std::optional<std::int64_t> {   // ... after ins[q]
            const Insn& p = ins[q];
            if (p.mn == "push") {
                const auto more = before(q);
                return more ? std::optional(*more + (p.first_size() == 4 ? 4 : 2)) : std::nullopt;
            }
            if (p.in_group(kGroupCall) || eq_any(p.mn, {"pop", "leave", "enter"}) || !p.regs_ok || writes_sp(p)) return 0;
            return before(q);
        };
        std::vector<std::optional<std::int64_t>> ways;
        if (k > 0 && !ends_flow(ins[k - 1].mn)) ways.push_back(through(k - 1));
        if (const auto from = sources.find(ins[k].address); from != sources.end())
            for (const std::size_t q : from->second) ways.push_back(through(q));
        std::optional<std::int64_t> all = ways.empty() ? std::nullopt : ways.front();
        for (const auto& w : ways)
            if (w != all) all = std::nullopt;
        open.erase(k);
        known[k] = all;
        return all;
    };
    const bool own_cs = j > 0 && ins[j - 1].mn == "push" && ins[j - 1].op_str == "cs";
    return before(own_cs ? j - 1 : j);
}

// The bytes pushed for the call through a pointer ins[j]: the pushes back to a call, a return, a pop or anything else that moves SP,
// across the joins of a choice made among them -- Microsoft C computes `c ? x : y` in registers between two pushes, `test / je / mov /
// jmp / mov` -- where every jump into the join is one made among those pushes. GDI's SCANOUT pushes the display driver's Output fourteen
// words, two of them chosen so, and the count stopped at the last join: six, and the C called Output with six.
std::int64_t pushed_through_joins(const std::vector<Insn>& ins, std::size_t j, const std::set<std::int64_t>& targets, std::int64_t prologue) {
    std::map<std::int64_t, std::vector<std::int64_t>> sources;   // a target: the jumps to it
    for (const Insn& i : ins)
        if (i.in_group(kGroupJump) && i.imm_first()) sources[i.first_imm() & 0xFFFF].push_back(i.address);
    const std::int64_t at = ins[j].address;
    std::int64_t pushed = 0;
    struct Crossed { std::int64_t at, first_jump, pushed; };   // a join crossed: where, its earliest jump, the count with its push
    std::vector<Crossed> crossed;
    std::int64_t stop = -1;   // where the count stopped
    for (std::ptrdiff_t q = static_cast<std::ptrdiff_t>(j) - 1; q >= 0; --q) {
        const Insn& p = ins[static_cast<std::size_t>(q)];
        const bool target = targets.count(p.address) != 0;
        bool inner_join = false;   // a join every jump to which is an earlier instruction (a forward jump, of a choice among the pushes)
        if (target && p.address != prologue) {
            const std::vector<std::int64_t>& from = sources[p.address];
            inner_join = !from.empty() && std::all_of(from.begin(), from.end(), [&](std::int64_t f) { return f < p.address; });
        }
        if (inner_join) {
            const std::vector<std::int64_t>& from = sources[p.address];
            crossed.push_back({p.address, *std::min_element(from.begin(), from.end()), pushed + (p.mn == "push" ? (p.first_size() == 4 ? 4 : 2) : 0)});
        }
        if (p.mn == "push") {
            pushed += p.first_size() == 4 ? 4 : 2;
            if (target && !inner_join) { stop = p.address - 1; break; }
            continue;
        }
        const bool forward_inside = p.in_group(kGroupJump) && p.imm_first() && (p.first_imm() & 0xFFFF) > p.address &&
                                    (p.first_imm() & 0xFFFF) < at && p.mn != "loop";
        if (p.in_group(kGroupCall) || (p.in_group(kGroupJump) && !forward_inside) || eq_any(p.mn, {"ret", "retf", "pop", "leave", "enter"}) ||
            (target && !inner_join) || !p.regs_ok || writes_sp(p)) {
            stop = p.address;
            break;
        }
    }
    // Each join's jumps must lie among what was counted; where one's do not, the count ends at the latest join it can end at -- a push at a
    // join counted as the first (GDI's SCANOUT: its first push is where two earlier tests jump).
    auto inside = [&](std::size_t n, std::int64_t from) {
        return std::all_of(crossed.begin(), crossed.begin() + static_cast<std::ptrdiff_t>(n), [&](const Crossed& c) { return c.first_jump >= from; });
    };
    if (inside(crossed.size(), stop + 1)) return pushed;
    for (std::size_t k = crossed.size(); k-- > 0;)
        if (inside(k, crossed[k].at)) return crossed[k].pushed;
    return crossed.empty() ? pushed : crossed.front().pushed;
}

// The bytes the direct call ins[k] takes off the stack, its callee known; nothing for any other call.
std::optional<std::int64_t> taken_off(const NeDescription& d, std::int64_t sg, const std::vector<Insn>& ins, std::size_t k, const ArgumentBytes& removes) {
    const Insn& i = ins[k];
    std::optional<SegOff> callee;
    if (i.mn == "call" && i.imm_first()) {
        callee = SegOff{static_cast<std::uint32_t>(sg), static_cast<std::uint32_t>(i.first_imm() & 0xFFFF)};
    } else if (const Insn* r = d.relocated(sg).one(i.address); r != nullptr && i.mn == "lcall") {   // (the far address is a fix-up: read relocated)
        if (const std::string* import = import_called(d, *r)) return d.caller_cleaned.contains(*import) ? 0 : removes ? removes(*import) : std::nullopt;
        callee = direct_call_target(*r, sg);
    }
    if (!callee || !d.images.contains(callee->seg)) return std::nullopt;
    // (one that works on its own return address and goes on elsewhere: what its instructions leave. GDI's 1:4ACB puts a word before its one and jumps to
    // KERNEL's LocalAlloc, which takes both off)
    const bool far = i.mn == "lcall" || (k > 0 && ins[k - 1].mn == "push" && ins[k - 1].op_str == "cs");
    if (const auto known = far ? forwards(d, callee->seg, callee->off, Distance::Far) : std::nullopt) return known;
    const Code16& there = d.loaded(callee->seg);
    const std::int64_t pops = returns(there, callee->off).pops;
    return pops < 0 ? std::nullopt : std::optional(std::max<std::int64_t>(pops - pushed_under_return(there, callee->off), 0));
}

std::int64_t push_size(const Insn& p) { return p.first_size() == 4 ? 4 : 2; }
std::optional<std::int64_t> added_to_sp(const Insn& p) {   // `add sp, n`
    if (p.mn != "add" || p.operands.size() != 2 || !p.op_str.starts_with("sp, ") || p.operands[1].kind != OperandKind::Immediate) return std::nullopt;
    return p.operands[1].imm;
}
// `push cs` for the near call after it: the return address's segment, which the callee's far return takes
bool pushes_return_segment(const std::vector<Insn>& ins, std::size_t k) { return ins[k].op_str == "cs" && k + 1 < ins.size() && ins[k + 1].mn == "call"; }

// How many bytes the calls through a pointer of one function take, where some of them were pushed before another call or a choice made to compute the rest:
// `push a / push b / call f / push dx / push ax / call far [p]`, f taking b. GDI's 7:075C gives a display driver ten words, eight of them pushed before it
// calls 1:46B5 for the last two, and USER's 4:286E gives a driver eight, the last two from a call or from its own arguments. Their C gave each two.
class PushedForPointers {
public:
    PushedForPointers(const NeDescription& d, std::int64_t sg, const std::vector<Insn>& ins, std::int64_t prologue, const std::set<std::int64_t>& targets, const std::set<std::int64_t>& cases,
                      const ArgumentBytes& removes)
        : ins_(ins), targets_(targets), cases_(cases), taken_(ins.size()) {
        for (std::size_t k = 0; k < ins.size(); ++k) {
            place_[ins[k].address] = k;
            if (ins[k].in_group(kGroupCall)) taken_[k] = taken_off(d, sg, ins, k, removes);
            if (ins[k].address < prologue && ins[k].mn == "push" && ins[k].op_str != "bp") saved_ += push_size(ins[k]);
        }
        if (const auto first = place_.find(prologue); first != place_.end()) follow(first->second);
    }
    // ... the call ins[j]; nothing where it cannot be told, or nothing was pushed before another call.
    std::optional<std::int64_t> of(std::size_t j) const {
        const auto known = depth_.find(j);
        const std::optional<std::int64_t> there = known != depth_.end() && known->second ? known->second : straight(j);
        const auto later = there ? needed_later(j) : std::nullopt;
        return later && *there > *later ? std::optional(*there - *later) : std::nullopt;
    }
    // ... the call ins[j], the bytes all there is on the stack before it says: none too.
    std::optional<std::int64_t> all_of(std::size_t j) const {
        const auto known = depth_.find(j);
        if (known == depth_.end() || !known->second) return std::nullopt;
        if (*known->second == 0) return 0;
        const auto later = needed_later(j);
        return later && *known->second >= *later ? std::optional(*known->second - *later) : std::nullopt;
    }
    // Whether all there is on the stack before the call ins[j] is known.
    bool counted(std::size_t j) const {
        const auto known = depth_.find(j);
        return known != depth_.end() && known->second.has_value();
    }
    // Whether there is nothing on the stack before the call ins[j], on every way to it.
    bool nothing_before(std::size_t j) const {
        const auto known = depth_.find(j);
        return known != depth_.end() && known->second == std::optional<std::int64_t>(0);
    }

    // Whether the `bytes` the caller takes off after the call ins[j] (`add sp, n`) were all pushed for it, some before the calls that compute the rest: the
    // pushes back from it come to exactly that many, and each call between was given its own, seen taken off (by it, or right after it). A call that
    // left its own there would have them in the same `add sp`: then nothing is said.
    bool takes_off_its_own(std::size_t j, std::int64_t bytes) const {
        std::int64_t pushed = 0, owed = 0;
        for (std::size_t q = j; q-- > 0;) {
            const Insn& p = ins_[q];
            if (p.mn == "push") {
                if (pushes_return_segment(ins_, q)) continue;
                (owed > 0 ? owed : pushed) += owed > 0 ? -push_size(p) : push_size(p);
                if (owed < 0 || pushed > bytes) return false;
                if (pushed == bytes) return true;
            } else if (const auto n = added_to_sp(p)) {
                if (q == 0 || !ins_[q - 1].in_group(kGroupCall)) return false;
                owed += *n;
            } else if (p.in_group(kGroupCall)) {
                if (added_to_sp(ins_[q + 1])) {
                    if (targets_.contains(ins_[q + 1].address)) return false;
                } else if (!taken_[q] || *taken_[q] <= 0) {
                    return false;
                } else {
                    owed += *taken_[q];
                }
            } else if (p.in_group(kGroupJump) || eq_any(p.mn, {"ret", "retf", "pop", "leave", "enter"}) || !p.regs_ok || writes_sp(p)) {
                return false;
            }
            if (targets_.contains(p.address)) return false;
        }
        return false;
    }

private:
    static constexpr std::int64_t kUnknown = -1;

    // The bytes on the stack before each instruction, over the registers the prologue saves, on every way from its end; none where ways disagree.
    void follow(std::size_t first) {
        std::vector<std::pair<std::size_t, std::int64_t>> work{{first, 0}};
        while (!work.empty()) {
            auto [k, depth] = work.back();
            work.pop_back();
            for (; k < ins_.size(); ++k) {
                const auto [at, fresh] = depth_.try_emplace(k, depth == kUnknown ? std::nullopt : std::optional(depth));
                if (!fresh) {
                    if (!at->second || (depth != kUnknown && *at->second == depth)) break;
                    at->second = std::nullopt;   // (ways that disagree: not known from here on)
                    depth = kUnknown;
                }
                const Insn& p = ins_[k];
                if (eq_any(p.mn, {"ret", "retf", "iret", "leave"})) break;
                if (p.in_group(kGroupJump)) {
                    if (p.imm_first())
                        if (const auto to = place_.find(p.first_imm() & 0xFFFF); to != place_.end()) work.emplace_back(to->second, depth);
                    // (a switch goes on at its cases, with what was there before it: MNMNET_'s 4:0132 pushes eight words in each, the last of them shared, and
                    // the C gave the pointer two)
                    if (!p.imm_first() && p.mn == "jmp")
                        for (const std::int64_t to : cases_)
                            if (const auto there = place_.find(to); there != place_.end()) work.emplace_back(there->second, depth);
                    if (p.mn == "jmp" || p.mn == "ljmp") break;
                    continue;
                }
                if (depth == kUnknown) continue;
                std::optional<std::int64_t> change = 0;
                if (p.mn == "push") {
                    if (!pushes_return_segment(ins_, k)) change = push_size(p);
                } else if (p.mn == "pop") {
                    change = -push_size(p);
                } else if (const auto n = added_to_sp(p)) {
                    change = -*n;
                } else if (p.in_group(kGroupCall)) {
                    // (with nothing on the stack there is nothing to take: NETDI's 10:0034 asks for a driver's entry, whose length of arguments cannot be read, and
                    // calls it with registers alone)
                    change = depth == 0 ? std::optional<std::int64_t>(0) : taken_[k] ? std::optional(-*taken_[k]) : std::nullopt;
                    if (!change)
                        if (const auto later = needed_later(k)) change = *later - depth;   // (one through a pointer: it leaves what is needed after it)
                } else if (!p.regs_ok || writes_sp(p)) {
                    change = std::nullopt;
                }
                depth = change && depth + *change >= 0 ? depth + *change : kUnknown;
            }
        }
    }

    // The bytes pushed for the call ins[j] with no way in or out between, those of the calls between taken off; none where no call is.
    std::optional<std::int64_t> straight(std::size_t j) const {
        std::int64_t pushed = 0, owed = 0;   // (owed: to the calls between, which took what was pushed last before them)
        bool round = false;
        for (std::size_t q = j; q-- > 0;) {
            const Insn& p = ins_[q];
            if (p.mn == "push") {
                if (owed > 0) owed -= push_size(p);
                else pushed += push_size(p);
                if (owed < 0) return std::nullopt;
            } else if (const auto n = added_to_sp(p)) {
                owed += *n;
            } else if (p.in_group(kGroupCall)) {
                if (!taken_[q]) break;
                owed += *taken_[q];
                round = true;
                if (q > 0 && ins_[q - 1].mn == "push" && pushes_return_segment(ins_, q - 1)) --q;
            } else if (p.in_group(kGroupJump) || eq_any(p.mn, {"ret", "retf", "pop", "leave", "enter"}) || !p.regs_ok || writes_sp(p)) {
                break;
            }
            if (targets_.contains(ins_[q].address)) break;
        }
        return round && owed == 0 ? std::optional(pushed) : std::nullopt;
    }

    // The bytes there before the call ins[j] that are for one after it (`push a / push b / call far [p] / push ax / call f`): what those on every way from
    // it take off beyond what is pushed for them. Nothing where another call through a pointer comes straight after: what this one returned may be for it.
    std::optional<std::int64_t> needed_later(std::size_t j) const {
        struct Way { std::size_t at; std::int64_t depth; bool jumped; };
        std::vector<Way> ways{{j + 1, 0, false}};
        std::set<std::pair<std::size_t, std::int64_t>> seen;
        std::int64_t later = 0;
        while (!ways.empty()) {
            Way w = ways.back();
            ways.pop_back();
            for (; w.at < ins_.size() && seen.emplace(w.at, w.depth).second; ++w.at) {
                if (seen.size() > 4000) return std::nullopt;
                const Insn& p = ins_[w.at];
                if (p.mn == "push") {
                    if (!pushes_return_segment(ins_, w.at)) w.depth += push_size(p);
                } else if (p.mn == "pop") {
                    std::size_t end = w.at;   // (the registers given back at the end: the prologue's, but for any saved after it)
                    std::int64_t given_back = 0;
                    for (; end < ins_.size() && eq_any(ins_[end].mn, {"pop", "nop"}); ++end)
                        if (ins_[end].mn == "pop" && ins_[end].op_str != "bp") given_back += push_size(ins_[end]);
                    if (end < ins_.size() && (eq_any(ins_[end].mn, {"leave", "ret", "retf"}) || ins_[end].op_str == "sp, bp" ||
                                               (ins_[end].mn == "dec" && ins_[end].op_str == "bp") || (ins_[end].mn == "lea" && ins_[end].op_str.starts_with("sp, ")))) {   // (dec bp, twice / mov sp, bp: with DS saved below BP)
                        // (DS, given back after `lea sp, [bp-2]`, is not among them: TWAIN's 1:0088 saves SI and DI after its stack check, and a pointer got a word too many)
                        const bool apart = (ins_[end].mn == "dec" && ins_[end].op_str == "bp") || (ins_[end].mn == "lea" && ins_[end].op_str.starts_with("sp, ") && ins_[end].op_str.ends_with("bp - 2]"));
                        later = std::max(later, given_back - (apart ? std::max<std::int64_t>(saved_ - 2, 0) : saved_) - w.depth);
                        break;
                    }
                    w.depth -= push_size(p);
                } else if (const auto n = added_to_sp(p)) {
                    w.depth -= *n;
                } else if (p.in_group(kGroupCall)) {
                    if (!taken_[w.at] && !w.jumped) return std::nullopt;
                    if (!taken_[w.at]) break;
                    w.depth -= *taken_[w.at];
                } else if (p.in_group(kGroupJump)) {
                    if (!p.imm_first()) break;
                    w.jumped = true;
                    if (const auto to = place_.find(p.first_imm() & 0xFFFF); to != place_.end()) ways.push_back({to->second, w.depth, true});
                    if (p.mn == "jmp") break;
                } else if (eq_any(p.mn, {"ret", "retf", "leave", "enter"}) || !p.regs_ok || writes_sp(p)) {
                    break;
                }
                later = std::max(later, -w.depth);
            }
        }
        return later;
    }

    const std::vector<Insn>& ins_;
    const std::set<std::int64_t>& targets_;
    const std::set<std::int64_t>& cases_;
    std::vector<std::optional<std::int64_t>> taken_;   // (by the call at each place, its callee known)
    std::map<std::int64_t, std::size_t> place_;        // an address: its instruction
    std::map<std::size_t, std::optional<std::int64_t>> depth_;
    std::int64_t saved_ = 0;                           // the bytes of registers the prologue pushes
};

}  // namespace

std::set<std::string> caller_cleaned_imports(const NeDescription& d, const std::function<std::optional<std::int64_t>(const std::string&)>& removes) {
    std::set<std::string> cleaned;
    for (const auto& [seg, image] : d.images) {
        if (!d.code.contains(seg) || image.empty()) continue;
        const std::vector<Insn> ins = segment_code(d, seg, false);
        for (std::size_t k = 0; k + 1 < ins.size(); ++k)
            if (const std::string* name = import_called(d, ins[k]); name != nullptr && ins[k + 1].mn == "add" && caller_cleanup(ins, k) > 0)
                cleaned.insert(*name);   // (not a `pop bx`: assembly gives its own registers back so)
    }
    std::erase_if(cleaned, [&](const std::string& name) { return removes(name) != 0; });
    return cleaned;
}

namespace {
// What is put in AX for the interrupt at `ins[at]`, with no way in between: the whole word, or AH alone (its low byte then not known).
struct ServiceNumber {
    std::int64_t value = 0;
    bool whole = false;
};
std::optional<ServiceNumber> service_number(const std::vector<Insn>& ins, std::size_t at, const std::set<std::int64_t>& joins) {
    for (std::size_t k = at; k > 0 && at - k < 16; --k) {
        if (joins.contains(ins[k].address)) return std::nullopt;
        const Insn& i = ins[k - 1];
        const std::string_view op = i.op_str;
        if (i.mn == "mov" && i.operands.size() == 2 && i.operands[1].kind == OperandKind::Immediate && (op.starts_with("ah,") || op.starts_with("ax,"))) {
            const bool whole = op.starts_with("ax,");
            return ServiceNumber{whole ? i.operands[1].imm & 0xFFFF : (i.operands[1].imm & 0xFF) << 8, whole};
        }
        if (op == "ax" && i.mn == "push") continue;
        if (op.starts_with("ax") || op.starts_with("ah") || op.starts_with("eax")) return std::nullopt;
        if (!eq_any(i.mn, {"mov", "lea", "lds", "les", "push", "pop", "xor", "sub", "add", "or", "and", "inc", "dec", "cmp", "test", "nop", "cld", "sti", "cli"}))
            return std::nullopt;
    }
    return std::nullopt;
}
}  // namespace

bool dpmi_keeps_registers(const std::vector<Insn>& ins, std::size_t at, const std::set<std::int64_t>& joins) {
    // (DPMI 0.9's own list. Not here: those that hand back something in another register -- 0006h, 0100h, 0102h, 0200h, 0202h, 0204h, 0303h, 0305h, 0306h,
    // 0400h, 0501h, 0503h, 0604h, 0800h, 0A00h -- and any not known)
    static constexpr std::uint16_t kKeep[] = {0x0000, 0x0001, 0x0002, 0x0003, 0x0007, 0x0008, 0x0009, 0x000A, 0x000B, 0x000C, 0x000D, 0x0101, 0x0201, 0x0203,
                                              0x0205, 0x0300, 0x0301, 0x0302, 0x0304, 0x0500, 0x0502, 0x0600, 0x0601, 0x0602, 0x0603, 0x0702, 0x0703};
    const std::optional<ServiceNumber> service = service_number(ins, at, joins);
    return service && service->whole && std::ranges::find(kKeep, service->value) != std::ranges::end(kKeep);
}

bool dos_keeps_segments(const std::vector<Insn>& ins, std::size_t at, const std::set<std::int64_t>& joins) {
    // (not here: those that return a segment -- 1Bh, 1Ch, 1Fh, 2Fh, 32h, 34h, 35h, 52h, 59h, 5Dh, 63h -- those that end or start a program, and any not known)
    static constexpr std::uint8_t kKeep[] = {0x02, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x16, 0x17, 0x19, 0x1A, 0x25, 0x2A,
                                             0x2B, 0x2C, 0x2D, 0x30, 0x33, 0x36, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45,
                                             0x46, 0x47, 0x48, 0x49, 0x4A, 0x4E, 0x4F, 0x50, 0x51, 0x54, 0x55, 0x56, 0x57, 0x5A, 0x5B, 0x5C, 0x62, 0x67, 0x68,
                                             0x6A, 0x6C, 0x71};
    const std::optional<ServiceNumber> service = service_number(ins, at, joins);
    return service && std::ranges::find(kKeep, static_cast<std::uint8_t>(service->value >> 8)) != std::ranges::end(kKeep);
}

// `O` lines: for each call through a pointer (a driver's dispatch table, a callback), the words the code pushed for it just
// before -- the callee is unknown, so the analysis cannot tell what it takes, and drops what was pushed. Removed by the
// callee (Pascal: Windows' drivers and callbacks) unless the caller takes them off itself right after (`add sp, n`).
std::vector<std::string> call_overrides(const NeDescription& d, const ArgumentBytes& removes, std::map<std::string, std::vector<std::int64_t>>* unsized) {
    std::map<SegOff, bool> unknown_callee;   // does it jump on to where its return is not seen?
    std::vector<std::int64_t> segorder;
    std::map<std::int64_t, std::vector<std::pair<std::int64_t, Va>>> by_seg;
    for (const auto& [va, name] : d.names) {
        const SegOff w = where(va);
        if (!by_seg.count(w.seg)) segorder.push_back(w.seg);
        by_seg[w.seg].push_back({w.off, va});
    }
    std::vector<std::string> lines;
    for (const std::int64_t sg : segorder) {
        auto& lst = by_seg[sg];
        const Code16& code = d.loaded(sg);
        std::sort(lst.begin(), lst.end());
        for (std::size_t k = 0; k < lst.size(); ++k) {
            const std::int64_t off = lst[k].first;
            const Va va = lst[k].second;
            const std::int64_t end = k + 1 < lst.size() ? lst[k + 1].first : code.size();
            // (past a switch's table too: OLE2DISP's 4:0F74 has one behind its first call, and the calls through a pointer after it were handed the segment of
            // their return address as an argument)
            std::set<std::int64_t> cases;
            const std::vector<Insn> ins = function_code(code, off, end, true, &cases);
            std::set<std::int64_t> targets = jump_targets(ins);
            const std::set<std::int64_t> switch_cases = cases;
            targets.merge(cases);
            // (what the prologue pushes is saved registers, not arguments: the count stops there)
            // (DS, SI or DI pushed there and never popped is no register saved: MSGSRV32's 1:0D9C begins `push bp / mov bp, sp / push si / push ds /
            // push [bp+0Ch] / push 104h / call [bp+8]`, a far pointer and a word, and passed the pointer's offset and the word)
            // (one that ends in a jump to a tail pops them there: KEYBOARD's 9:0A16)
            const bool returns_here = std::any_of(ins.begin(), ins.end(), [](const Insn& p) { return p.mn == "ret" || p.mn == "retf"; });
            const auto argument = [&](std::size_t q) {
                if (!returns_here || ins[q].mn != "push" || !eq_any(ins[q].op_str, {"ds", "si", "di"}) || (q + 1 < ins.size() && ins[q + 1].mn == "pop")) return false;
                return std::none_of(ins.begin() + static_cast<std::ptrdiff_t>(q) + 1, ins.end(), [&](const Insn& p) { return p.mn == "pop" && p.op_str == ins[q].op_str; });
            };
            // (nor is one the prologue has saved already: UMDM16's 1:003E, `push ds / mov ds, ax / push ds / push 0B1h`, passes its thunks' table, and the
            // function called was given six words of its seven)
            std::set<std::string> saved;
            const auto saved_before = [&](std::size_t q) {
                if (ins[q].mn != "push" || !eq_any(ins[q].op_str, {"ds", "si", "di"}) || (q + 1 < ins.size() && ins[q + 1].mn == "pop")) return false;
                return !saved.insert(std::string(ins[q].op_str)).second;
            };
            std::int64_t prologue = off;
            for (std::size_t q = 0; q < std::min<std::size_t>(ins.size(), 12); ++q) {
                const Insn& i = ins[q];
                if (argument(q) || saved_before(q)) break;
                if (i.mn == "nop" || i.mn == "enter" || i.op_str == "ax, ds" || i.op_str == "bp, sp" || i.op_str == "ds, ax" ||
                    ((i.mn == "push" || i.mn == "inc") && eq_any(i.op_str, {"bp", "ds", "si", "di"})) || (i.mn == "pop" && i.op_str == "ax") ||
                    (i.mn == "mov" && i.op_str.starts_with("ax, ") && i.operands.size() == 2 && i.operands[1].kind == OperandKind::Immediate) ||   // (a small one is written `1`)
                    (i.mn == "sub" && i.op_str.starts_with("sp,"))) {
                    prologue = i.end();
                } else {
                    break;
                }
            }
            const std::set<std::int64_t> joins = targets;   // (the places jumped to: the end of the prologue is not one)
            targets.insert(prologue);
            std::optional<PushedForPointers> for_pointers;   // (made for the first call that asks)
            const bool has_locals = std::ranges::any_of(ins.begin(), ins.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(ins.size(), 12)), [&](const Insn& p) {
                return p.address < prologue && ((p.mn == "enter" && !p.op_str.starts_with("0,")) || (p.mn == "sub" && p.op_str.starts_with("sp,")));
            });
            // Whether the direct call ins[j] is of a function of this module with a frame of its own, which leaves its arguments to its caller.
            const auto calls_c_function = [&](std::size_t j) -> std::optional<SegOff> {
                std::optional<SegOff> callee;
                if (ins[j].mn == "call") callee = SegOff{static_cast<std::uint32_t>(sg), static_cast<std::uint32_t>(ins[j].first_imm() & 0xFFFF)};
                else if (const Insn* r = ins[j].mn == "lcall" ? d.relocated(sg).one(ins[j].address) : nullptr) callee = direct_call_target(*r, sg);
                if (!has_locals || !callee || !d.images.contains(callee->seg)) return std::nullopt;
                const Code16& there = d.loaded(callee->seg);
                const Insn* first = there.one(callee->off);
                const Insn* second = first != nullptr ? there.one(first->end()) : nullptr;
                const bool has_frame = first != nullptr && (first->mn == "enter" || (first->mn == "push" && first->op_str == "bp" && second != nullptr && second->op_str == "bp, sp"));
                // (a _fastcall has its arguments in AX, DX and BX, and nothing on the stack says so: WINFILE's 21:0000)
                if (!has_frame || register_arguments(there, callee->off) || returns(there, callee->off).pops != 0) return std::nullopt;
                return callee;
            };
            for (std::size_t j = 0; j < ins.size(); ++j) {
                const Insn& i = ins[j];
                if (unsized != nullptr && (i.mn == "lcall" || (i.mn == "call" && i.imm_first()))) {
                    std::string callee;   // (an import by its symbol, a function by its address)
                    if (const Insn* r = i.mn == "lcall" ? d.relocated(sg).one(i.address) : &i; r != nullptr) {
                        if (const std::string* import = i.mn == "lcall" ? import_called(d, *r) : nullptr) {
                            if (!d.caller_cleaned.contains(*import) && !removes(*import)) callee = *import;
                        } else if (const auto to = direct_call_target(*r, sg); to && d.images.contains(to->seg) && !taken_off(d, sg, ins, j, removes)) {
                            callee = hx(address(to->seg, to->off));
                        }
                    }
                    if (!callee.empty()) {
                        if (!for_pointers) for_pointers.emplace(d, sg, ins, prologue, targets, switch_cases, removes);
                        std::optional<std::int64_t> bytes = for_pointers->all_of(j);
                        if (!bytes && (j + 1 == ins.size() || ins[j + 1].mn != "pop")) bytes = std::max(for_pointers->of(j).value_or(0), pushed_through_joins(ins, j, targets, prologue));
                        if (bytes) (*unsized)[callee].push_back(*bytes);
                    }
                }
                // A DOS service that leaves DS and ES alone says so: they are read after it as they were before (SETUPX's 22:36EC takes the segment
                // of the old disk transfer address from ES after setting the new one, and its C read what the compiler had left there: Setup faulted
                // at the end of the copy).
                if (i.mn == "int" && i.imm_first() && i.first_imm() == 0x21) {
                    if (dos_keeps_segments(ins, j, joins))
                        lines.push_back(std::format("O\t{}\t{}\t0\t{}", hx(address(sg, i.address)), hx(va), conventions::name_of(conventions::Convention::InterruptKeepSegments)));
                    continue;
                }
                // A DPMI service that hands back nothing says so: DIBENG's sub_2_00BA reads a selector's descriptor (000Bh), sets a bit of it and gives it back
                // (000Ch) with BX and ES:DI as they were; its C gave the second call no place for it, the selector stayed 16-bit, and the 32-bit code run
                // through it faulted.
                if (i.mn == "int" && i.imm_first() && i.first_imm() == 0x31) {
                    if (dpmi_keeps_registers(ins, j, joins))
                        lines.push_back(std::format("O\t{}\t{}\t0\t{}", hx(address(sg, i.address)), hx(va), conventions::name_of(conventions::Convention::InterruptKeepRegisters)));
                    continue;
                }
                if (!i.in_group(kGroupCall) || i.operands.empty()) continue;
                if (i.operands[0].kind == OperandKind::Immediate) {
                    // A direct call's callee is described -- but a C function's description says only that it removes nothing,
                    // not what it takes: its caller says that, in the cleanup right after the call (`add sp, 6`; at /Os `pop
                    // bx`/`pop cx` for each word). SUWIN's sub_2_0A92 passed sub_8_0F24 a far pointer and a character (`add sp,
                    // 6`); without this the call came out with no arguments at all.
                    // (policy.caller_args off turns it off: on SUWIN as many functions are the original's bytes with it as without
                    // -- 37 -- once each is compiled in its own source file; Setup on the 15 MINI.CAB modules rebuilt with it ran
                    // to the desktop)
                    std::int64_t took = d.policy.caller_args ? caller_cleanup(ins, j) : 0;
                    // (or where the call jumps to: Microsoft C keeps one `add sp, n` for two calls that end alike -- SUWIN's 2:4834 calls
                    // sub_4_9C50 with a far pointer and a word, `jmp` to the cleanup after sub_4_9C0C, and the C passed the word alone. Only when
                    // that much was pushed just before)
                    if (!took && d.policy.caller_args && j + 1 < ins.size() && ins[j + 1].mn == "jmp" && ins[j + 1].imm_first()) {
                        const std::int64_t to = ins[j + 1].first_imm() & 0xFFFF;
                        const auto there = std::lower_bound(ins.begin(), ins.end(), to, [](const Insn& x, std::int64_t at) { return x.address < at; });
                        if (there != ins.begin() && there != ins.end() && there->address == to && there->mn == "add") {
                            const std::int64_t shared = caller_cleanup(ins, static_cast<std::size_t>(there - ins.begin()) - 1);
                            if (shared && shared == pushed_before(ins, j, targets)) took = shared;
                        }
                    }
                    if (!took && d.policy.caller_args && (i.mn == "call" || i.mn == "lcall") && leave_follows(ins, j)) {
                        // (or none: Microsoft C 8 leaves a call's arguments to the frame's LEAVE when the function ends there --
                        // SETUPX's 4:16D8 pushes sub_4_1470 six words and never takes them off. The pushes are the arguments, when
                        // the callee is one that leaves them to its caller: its own return says so. A far call too, its callee in
                        // another segment: SUWIN's 3:36B2 pushes DS and an offset for sub_1_3FAC, `mov sp, bp` takes them off, and
                        // without the line the call came out with the offset alone)
                        // (An import that leaves them to its caller -- caller_cleaned -- the same: SUWIN's 3:5E72 pushes SETUPX.132 nine
                        // words, a far pointer to a local among them, and leaves; the C passed three)
                        std::optional<SegOff> callee;
                        bool cleaned_import = false;
                        if (i.mn == "call") {
                            callee = SegOff{static_cast<std::uint32_t>(sg), static_cast<std::uint32_t>(i.first_imm() & 0xFFFF)};
                        } else if (const Insn* r = d.relocated(sg).one(i.address)) {   // (the far address is a fix-up: read relocated)
                            callee = direct_call_target(*r, sg);
                            const std::string* import = import_called(d, *r);
                            cleaned_import = import != nullptr && d.caller_cleaned.contains(*import);
                        }
                        if (cleaned_import || (callee && d.images.count(callee->seg) && returns(d.loaded(callee->seg), callee->off).pops == 0)) {
                            std::int64_t stopped = -1;
                            took = pushed_before(ins, j, targets, &stopped);
                            // (where the run of pushes begins where ways join, each way's are counted, and no line made when they differ:
                            // SUWIN's 2:5686 pushes a far pointer on three ways that meet just before the pushes they share, and counted
                            // back to the join the call came out a far pointer short -- the analysis's own count, without the line, had it)
                            if (took && joins.count(stopped)) took = pushed_on_all_ways(ins, j, prologue).value_or(0);
                        }
                    }
                    // (or to one that jumps on to where its return is not seen, and says nothing of what it takes: KRNL386's entries to 32-bit code, 3:4080 and
                    // on, `mov cx, n / jmp 41F8`. All that is pushed is the arguments: 2:564C gives 3:4194 three far pointers, and its C gave one near one.)
                    if (!took && d.policy.caller_args) {
                        std::optional<SegOff> callee;
                        if (i.mn == "call") callee = SegOff{static_cast<std::uint32_t>(sg), static_cast<std::uint32_t>(i.first_imm() & 0xFFFF)};
                        else if (const Insn* r = d.relocated(sg).one(i.address)) callee = direct_call_target(*r, sg);
                        if (callee && d.images.count(callee->seg)) {
                            auto known = unknown_callee.find(*callee);
                            if (known == unknown_callee.end()) {
                                const Code16& there = d.loaded(callee->seg);
                                const bool far = i.mn == "lcall" || (j > 0 && ins[j - 1].mn == "push" && ins[j - 1].op_str == "cs");
                                const Insn* first = there.one(callee->off);
                                const Insn* second = first != nullptr ? there.one(first->end()) : nullptr;
                                const bool jumps_on = first != nullptr && second != nullptr && first->mn == "mov" && second->mn == "jmp" && is_num_lit(second->op_str);
                                known = unknown_callee.emplace(*callee, jumps_on && returns(there, callee->off, 10000).pops < 0 &&
                                                                            !forwards(d, callee->seg, callee->off, far ? Distance::Far : Distance::Near)).first;
                            }
                            if (known->second) {
                                const bool far = i.mn == "lcall" || (j > 0 && ins[j - 1].mn == "push" && ins[j - 1].op_str == "cs");
                                if (const std::int64_t pushed = pushed_through_joins(ins, j, targets, prologue); pushed != 0)
                                    lines.push_back(std::format("O\t{}\t{}\t{}\t__stdcall16{}", hx(address(sg, i.address)), hx(va), pushed, far ? "far" : "near"));
                                continue;
                            }
                        }
                    }
                    if (took) {
                        // (`push cs; call` is a far call to a function of the same file: the pushed CS is the return address's
                        // segment, not an argument)
                        const bool is_far = i.mn == "lcall" || (j > 0 && ins[j - 1].mn == "push" && ins[j - 1].op_str == "cs");
                        lines.push_back(std::format("O\t{}\t{}\t{}\t__cdecl16{}", hx(address(sg, i.address)), hx(va), took, is_far ? "far" : "near"));
                    } else if (const std::optional<SegOff> callee = d.policy.caller_args ? calls_c_function(j) : std::nullopt) {
                        // (nothing pushed for a C function that says it takes nothing off: it has no arguments. Not said, the analysis takes the caller's lowest
                        // local for one: NETDI's 10:0034 keeps 3Bh there while it asks 10:0000 for a driver's entry. The line names the function: what it returns stays known)
                        if (!for_pointers) for_pointers.emplace(d, sg, ins, prologue, targets, switch_cases, removes);
                        const bool is_far = i.mn == "lcall" || (j > 0 && ins[j - 1].mn == "push" && ins[j - 1].op_str == "cs");
                        if (for_pointers->nothing_before(j)) lines.push_back(std::format("O\t{}\t{}\t0\t__cdecl16{}\t{}", hx(address(sg, i.address)), hx(va), is_far ? "far" : "near", hx(address(callee->seg, callee->off))));
                    }
                    continue;
                }
                std::int64_t pushed = i.address == prologue ? 0 : pushed_through_joins(ins, j, targets, prologue);   // (the first thing done: all pushed is registers)
                const bool is_far = i.mn == "lcall" || (i.mn == "call" && contains(i.op_str, "dword"));
                const bool caller_pops = j + 1 < ins.size() && ins[j + 1].mn == "add" && ins[j + 1].op_str.starts_with("sp,");
                if (!caller_pops) {
                    if (!for_pointers) for_pointers.emplace(d, sg, ins, prologue, targets, switch_cases, removes);
                    const std::int64_t of_all = for_pointers->of(j).value_or(0);
                    pushed = for_pointers->counted(j) && of_all != 0 ? of_all : std::max(pushed, of_all);   // (registers saved just before: pushed, and not for it)
                } else if (const std::int64_t took = caller_cleanup(ins, j); took > pushed) {
                    // (SETUPX's FCEGETOTHERVALUE pushes five words for the resource's own function, makes two calls to find it, and takes off the seven: its C
                    // passed none, and a network card's Resources page ended in "An error has occurred in your program")
                    if (!for_pointers) for_pointers.emplace(d, sg, ins, prologue, targets, switch_cases, removes);
                    if (for_pointers->takes_off_its_own(j, took)) pushed = took;
                }
                if (!pushed) {
                    // (nothing seen pushed for it: a far one says at least that it is far. Taken for a near one, its first argument was the segment of its own
                    // return address: NETOS's 1:1CA8, USER's 15:22BF)
                    if (is_far) {
                        const bool none = !caller_pops && for_pointers->all_of(j) == std::optional<std::int64_t>(0);
                        lines.push_back(std::format("O\t{}\t{}\t{}\t__{}16far", hx(address(sg, i.address)), hx(va), none ? 0 : -1,
                                                    caller_pops || none ? "cdecl" : "stdcall"));   // (nothing passed: nobody takes anything off)
                    }
                    continue;
                }
                lines.push_back(std::format("O\t{}\t{}\t{}\t{}{}", hx(address(sg, i.address)), hx(va), pushed,
                                            conventions::name_of(caller_pops ? conventions::Convention::Cdecl : conventions::Convention::Stdcall,
                                                                 is_far ? conventions::Distance::Far : conventions::Distance::Near),
                                            ""));
            }
        }
    }
    return lines;
}

// Whether the push at `at` keeps SI or DI for the function's caller: after `enter`, `mov bp, sp` or `sub sp, n`, or another such push.
static bool saves_register(const std::vector<Insn>& ins, std::size_t at) {
    while (at > 0 && ins[at].mn == "push" && eq_any(ins[at].op_str, {"si", "di"})) {
        const Insn& before = ins[--at];
        if (before.mn == "enter" || (before.mn == "mov" && before.op_str == "bp, sp") || (before.mn == "sub" && before.op_str.starts_with("sp, "))) return true;
    }
    return false;
}

// {(seg, off): who removes a function's arguments}, as the original's own calls to it show: every call that pushed
// something before it and is followed by `add sp, n` says the caller does; every one that is not says the callee does.
// Only a function whose calls (two at least) all say the same is in it. The callers are the original program's own word on
// how each callee is called -- the callee's instructions can hide it (arguments taken off by hand, a shared epilogue). No argument is the CS pushed for a near
// call to a far function, nor a register a function saves as it begins; and one argument is taken off with `pop bx` or `pop cx` too. (All 40 functions
// NETDI's report named were these.)
std::map<SegOff, Remover> callers_say(const NeDescription& d) {
    std::map<SegOff, std::vector<Remover>> votes;
    for (const auto& [seg, image] : d.images) {
        if (!d.code.empty() && !d.code.contains(seg)) continue;   // (a data segment: no calls in it)
        const std::vector<Insn> ins = segment_code(d, seg, false);
        for (std::size_t k = 0; k + 1 < ins.size(); ++k) {
            const Insn& i = ins[k];
            if (!is_direct_call(i)) continue;
            const std::optional<SegOff> target = direct_call_target(i, seg);
            const std::size_t end = k > 0 && ins[k - 1].mn == "push" && ins[k - 1].op_str == "cs" ? k - 1 : k;
            if (!target || end == 0 || ins[end - 1].mn != "push" || saves_register(ins, end - 1)) continue;   // (nothing pushed just before: says nothing)
            const Insn& nxt = ins[k + 1];
            const bool taken_off = (nxt.mn == "add" && nxt.op_str.starts_with("sp, ")) || (nxt.mn == "pop" && eq_any(nxt.op_str, {"bx", "cx"}));
            votes[*target].push_back(taken_off ? Remover::Caller : Remover::Callee);
        }
    }
    std::map<SegOff, Remover> out;
    for (const auto& [place, v] : votes)
        if (v.size() >= 2 && std::all_of(v.begin(), v.end(), [&](Remover r) { return r == v[0]; })) out[place] = v[0];
    return out;
}

// Bytes of arguments the function at `place` removes, as its callers show it where its own instructions do not (a near entry that
// makes its return address far and jumps on through a table: USER's 1:2512, SendMessage's, `pop ax / push cs / push ax` and on to
// the window's procedure, which removes them). Each direct call pushes its arguments just before it (other instructions between,
// the pushed CS of a far call not among them) and leaves them to the callee -- no `add sp` after. Only when two calls at least
// all push the same; none otherwise. (Unknown, the gate took off nothing for it: the caller's `ret` then took a pushed 0 for
// its return address, and 11 of USER's functions "differed" from their C.)
struct CallsOf {
    struct Reached {
        std::vector<std::int64_t> pushed;   // each call's arguments, in bytes
        bool cleaned = false;               // some call is followed by `add sp, n`
        bool cleaned_or_popped = false;     // ... or by `pop cx`
    };
    std::size_t functions = 0;              // the module's functions when it was read
    std::map<SegOff, Reached> reached;

    const Reached& of(const SegOff& place) const {
        static const Reached none;
        const auto it = reached.find(place);
        return it == reached.end() ? none : it->second;
    }
};

// (asked for each function, and once read from the whole module's code for each: 79 of the 95 seconds USER's description took)
const CallsOf& NeDescription::calls_of() const {
    if (calls_of_ != nullptr && calls_of_->functions == names.size()) return *calls_of_;
    const NeDescription& d = *this;
    auto made = std::make_shared<CallsOf>();
    made->functions = names.size();
    for (const auto& [seg, image] : d.images) {
        if (image.empty() || (!d.code.empty() && !d.code.contains(seg))) continue;   // (a data segment read as code: 100 MB of MCIVISCA, and calls that are none)
        const std::vector<Insn> ins = segment_code(d, seg, true);   // (with detail: what each instruction writes)
        const std::set<std::int64_t> targets = jump_targets(ins);
        for (std::size_t k = 0; k + 1 < ins.size(); ++k) {
            const Insn& i = ins[k];
            if (!is_direct_call(i)) continue;
            const std::optional<SegOff> target = direct_call_target(i, seg);
            if (!target) continue;
            CallsOf::Reached& call = made->reached[*target];
            const Insn& nxt = ins[k + 1];
            const bool cleaned = nxt.mn == "add" && nxt.op_str.starts_with("sp, ");
            call.cleaned = call.cleaned || cleaned;
            call.cleaned_or_popped = call.cleaned_or_popped || cleaned || (nxt.mn == "pop" && nxt.op_str == "cx");
            if (call.cleaned) continue;   // (the caller takes them off: how many is not asked)
            std::int64_t pushed = 0;
            for (std::ptrdiff_t q = static_cast<std::ptrdiff_t>(k) - 1; q >= 0; --q) {
                const Insn& p = ins[static_cast<std::size_t>(q)];
                if (p.mn == "push") {
                    if (!(q == static_cast<std::ptrdiff_t>(k) - 1 && p.op_str == "cs")) pushed += push_bytes(p);
                    if (targets.count(p.address)) break;
                    continue;
                }
                if (p.in_group(kGroupCall) || p.in_group(kGroupJump) || eq_any(p.mn, {"ret", "retf", "pop", "leave", "enter"}) || targets.count(p.address)) break;
                if (!p.regs_ok || writes_sp(p)) break;
            }
            call.pushed.push_back(pushed);
        }
    }
    calls_of_ = std::move(made);
    return *calls_of_;
}

static std::optional<std::int64_t> callers_push(const NeDescription& d, SegOff place) {
    const CallsOf::Reached& calls = d.calls_of().of(place);
    if (calls.cleaned) return std::nullopt;   // the caller takes them off
    const std::vector<std::int64_t>& seen = calls.pushed;
    // (a count read back from a call stops at a jump target or other code between the pushes and can come short -- SendMessage's 8 callers
    // in USER: the most of them agree, and that is the count, when they are more than half)
    std::map<std::int64_t, std::size_t> votes;
    for (const std::int64_t s : seen) ++votes[s];
    const auto best = std::max_element(votes.begin(), votes.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    if (seen.size() < 2 || best->second < 2 || 2 * best->second <= seen.size()) return std::nullopt;
    return best->first;
}

// Bytes of arguments a far function's callers push, for one that begins by taking its return address off the stack: the stack followed word by word from
// the entry to its return, or to the frame (`push bp / mov bp, sp`) of the body it runs into, whose return is read as any other's. What the return leaves of the
// stack its caller made is the answer, whatever was taken off and put on before it. nullopt when the way there is not plain (a call, a use of SP) or
// when the return address is not on top again.
//   Windows 95 USER.55 (EnumChildWindows): `pop eax / pop edx / pop ecx / pop bx / push 0 / push 0 / push bx / jmp D40`, there `push eax / retf 6`: ten bytes
//   (its `retf 6` alone gave the C of OLESVR three words to push, and Object Packager crashed when it closed). KEYBOARD.129 (VkKeyScan):
//   `pop ebx / push ecx / push ebx`, then a body that ends `retf 6`: two.
std::optional<std::int64_t> taken_by_the_stack(const Code16& code, std::int64_t off) {
    constexpr int kReturnLow = 0, kReturnHigh = 1, kFirstArgument = 2, kUnknown = -1;   // a word: which one of the caller's stack it was
    std::vector<int> pushed;       // the words on top of what is left of the caller's stack
    int left = kReturnLow;         // the first word of the caller's stack that is still there
    std::map<std::string, int, std::less<>> held;   // what a register's word is: "ax", and "+ax" for the upper word of EAX
    const auto pop = [&] {
        if (pushed.empty()) return left++;
        const int word = pushed.back();
        pushed.pop_back();
        return word;
    };
    const auto word_reg = [](std::string_view r) { return eq_any(r, {"ax", "bx", "cx", "dx", "si", "di", "bp"}); };
    const auto wide_reg = [&](std::string_view r) { return r.size() == 3 && r[0] == 'e' && word_reg(r.substr(1)); };
    const auto segment_reg = [](std::string_view r) { return eq_any(r, {"cs", "ds", "es", "fs", "gs", "ss"}); };
    const auto value = [&](const std::string& r) { const auto at = held.find(r); return at == held.end() ? kUnknown : at->second; };
    const auto changed = [&](std::string_view first) {
        if (wide_reg(first)) held.erase("+" + std::string(first.substr(1)));
        const std::string_view low = wide_reg(first) ? first.substr(1) : first;
        if (word_reg(low)) held.erase(std::string(low));
        else if (first.size() == 2 && (first[1] == 'l' || first[1] == 'h')) held.erase(std::string{first[0], 'x'});
        else if (first == "es") held.erase("es");
    };
    // What a return here (which removes `more` bytes besides its address) leaves the caller without.
    const auto removed = [&](std::int64_t more) -> std::optional<std::int64_t> {
        if (more < 0) return std::nullopt;
        int back = left;
        const std::size_t own = pushed.size();
        const auto top = [&](std::size_t k) { return k < own ? pushed[own - 1 - k] : back + static_cast<int>(k - own); };
        if (top(0) != kReturnLow || top(1) != kReturnHigh) return std::nullopt;
        const std::int64_t words = 2 * (static_cast<std::int64_t>(left) - kFirstArgument) - 2 * (static_cast<std::int64_t>(own) - 2) + more;
        return words >= 0 ? std::optional<std::int64_t>(words) : std::nullopt;
    };
    std::int64_t at = off;
    bool taken = false;   // its return address was taken off
    for (int steps = 0; steps < 40 && 0 <= at && at < code.size(); ++steps) {
        const Insn* ip = code.one(at);
        if (ip == nullptr) return std::nullopt;
        const Insn& i = *ip;
        const std::string_view op = i.op_str;
        if (!taken && steps > 5) return std::nullopt;
        if (i.mn == "jmp") {
            if (!is_num_lit(op)) return std::nullopt;
            at = number_of(op).value_or(0) & 0xFFFF;
            continue;
        }
        if (i.mn == "retf") return taken ? removed(op.empty() ? 0 : number_of(op).value_or(-1)) : std::nullopt;
        if (i.mn == "pop") {
            const int low = pop();
            if (wide_reg(op)) {
                const int high = pop();
                held[std::string(op.substr(1))] = low;
                held["+" + std::string(op.substr(1))] = high;
            } else if (word_reg(op) || op == "es") {
                held[std::string(op)] = low;
            } else {
                return std::nullopt;
            }
            if (low == kReturnLow) taken = true;
        } else if (i.mn == "push") {
            if (op == "bp" && taken) {   // (the body's frame)
                const Insn* next = code.one(i.end());
                if (next == nullptr || next->mn != "mov" || next->op_str != "bp, sp") return std::nullopt;
                const Return body = returns(code, at, 0x4000, Distance::Far);
                if (body.kind != std::optional<Distance>(Distance::Far)) return std::nullopt;
                return removed(body.pops);
            }
            if (wide_reg(op)) {
                pushed.push_back(value("+" + std::string(op.substr(1))));
                pushed.push_back(value(std::string(op.substr(1))));
            } else if (word_reg(op) || segment_reg(op)) {
                pushed.push_back(value(std::string(op)));
            } else {   // (a number, or memory: a word, or two under a 66h)
                const std::int64_t end = std::min<std::int64_t>(i.end(), at + 4);
                bool wide = false;
                for (std::int64_t k = at; k < end; ++k) {
                    const std::uint8_t byte = static_cast<std::uint8_t>(code.bytes()[static_cast<std::size_t>(k)]);
                    if (byte == 0x66) wide = true;
                    if (byte != 0x66 && byte != 0x67 && byte != 0x26 && byte != 0x2E && byte != 0x36 && byte != 0x3E && byte != 0x64 && byte != 0x65) break;
                }
                pushed.insert(pushed.end(), wide ? 2 : 1, kUnknown);
            }
        } else if (eq_any(i.mn, {"mov", "xor", "sub", "add", "and", "or", "movzx", "movsx", "lea", "shl", "shr", "inc", "dec"})) {
            const std::string_view first = before_comma(op);
            if (contains(first, "sp")) return std::nullopt;
            changed(first);
        } else if (eq_any(i.mn, {"cbw", "cwde"})) {
            changed("eax");
        } else if (eq_any(i.mn, {"cwd", "cdq"})) {
            changed("edx");
        } else if (!eq_any(i.mn, {"nop", "cmp", "test", "je", "jne", "jcxz"})) {
            return std::nullopt;
        }
        at = i.end();
    }
    return std::nullopt;
}

// Bytes of arguments a thunk's caller has removed, for a thunk that puts more arguments under its return address and jumps
// on: `pop bx / pop dx` (the return address), `push`es (the words it adds), `push dx / push bx`, then `jmp` / `ljmp` to the
// function that does the work (USER's 1:0110 adds a 0 and goes to BeginPaint's body at 1:75C8). What the target removes, less
// the words the thunk added. nullopt when it is not such a thunk.
static std::optional<std::int64_t> forwards_by_its_shape(const NeDescription& d, std::int64_t seg, std::int64_t off, Distance kind) {
    // (relocated: a far jump's segment as the placeholder)
    const auto image = d.images.find(seg);
    const Code16& code = (image != d.images.end() && !image->second.empty()) ? d.relocated(seg) : d.loaded(seg);
    // (read along the way it runs: a near jump inside the segment followed, not listed -- USER's 1:2440 `pop ax / pop dx / xor
    // cx, cx / jmp 244C` into 1:2446's `push cx / push dx / push ax`, then on into the body they share, which ends `retf
    // 0Eh`: its callers push six words, not seven, and the C passed DS for a seventh)
    std::vector<Insn> ins;
    std::int64_t at = off;
    while (ins.size() < 30 && 0 <= at && at < code.size()) {
        const Insn* ip = code.one(at);
        if (!ip) break;
        const Insn& i = *ip;
        if (i.mn == "jmp" && is_hex_lit(i.op_str) && !ins.empty()) {
            at = hex_of(i.op_str).value_or(0) & 0xFFFF;
            Insn into;   // (where it went: the body, if it is next)
            into.mn = "into";
            into.address = at;
            into.size = 0;
            ins.push_back(into);
            continue;
        }
        ins.push_back(i);
        at = i.end();
    }
    // (the body's address first put in a register, the rest shared: Win95 USER's entries `mov cx, 2FAh / jmp 6Bh`, and at 6B
    // `pop eax / push 0 / push eax / jmp cx`)
    std::map<std::string, std::int64_t> loaded;
    std::size_t b = 0;   // ins = ins[b:]
    // (a number under 10 is written in decimal: Win95 USER.173 (LoadCursor) is `mov bx, 2 / mov cx, 8041h / jmp`, then `pop eax`, four words
    // pushed and on into LoadImage, whose `retf 0Eh` gave its callers four arguments too many, and SUWIN's 2:8098 a 260-byte buffer ten
    // bytes short)
    const auto mov_const = [](const Insn& i) {   // mov (ax|bx|cx|dx), <number>
        return i.mn == "mov" && i.op_str.size() > 4 && eq_any(std::string_view(i.op_str).substr(0, 4), {"ax, ", "bx, ", "cx, ", "dx, "}) &&
               is_num_lit(std::string_view(i.op_str).substr(4));
    };
    // (or its address taken with `lea`: Windows 1.01 USER's near entries to far functions of their own segment, `lea bx, [1344h] /
    // jmp 87E7`, and at 87E7 `pop ax / push cs / push ax / jmp bx`)
    const auto lea_const = [](const Insn& i) -> std::optional<std::int64_t> {   // lea (ax|bx|cx|dx|si|di), [0x<hex>]
        if (i.mn != "lea" || i.op_str.size() < 8 || !eq_any(std::string_view(i.op_str).substr(0, 4), {"ax, ", "bx, ", "cx, ", "dx, ", "si, ", "di, "}))
            return std::nullopt;
        std::string_view m = std::string_view(i.op_str).substr(4);
        if (m.starts_with("word ptr ")) m.remove_prefix(9);
        if (!m.starts_with("[") || !m.ends_with("]")) return std::nullopt;
        m = m.substr(1, m.size() - 2);
        if (!is_hex_lit(m)) return std::nullopt;
        return hex_of(m);
    };
    // (and the room some leave at their start: Win95 USER.109, PeekMessage, is six `nop`s, then `pop eax / push 0 / push eax / jmp` -- its callers push 12
    // bytes, not the 14 the body removes, and SYSDETMG's C passed a seventh argument it never had)
    while (b < ins.size() && (eq_any(ins[b].mn, {"into", "nop"}) || mov_const(ins[b]) || lea_const(ins[b]))) {
        if (ins[b].mn == "mov") loaded[ins[b].op_str.substr(0, 2)] = number_of(std::string_view(ins[b].op_str).substr(4)).value_or(0);
        if (ins[b].mn == "lea") loaded[ins[b].op_str.substr(0, 2)] = lea_const(ins[b]).value_or(0);
        ++b;
    }
    const std::size_t n = ins.size() - b;
    auto at_i = [&](std::size_t k) -> const Insn& { return ins[b + k]; };
    std::int64_t words = kind == Distance::Far ? 2 : 1;
    const auto in_regs = [](std::string_view s) { return eq_any(s, {"ax", "bx", "cx", "dx", "si", "di", "es"}); };
    const auto wide_reg = [&](std::string_view s) { return in_regs(s) || eq_any(s, {"eax", "ebx", "ecx", "edx", "esi", "edi"}); };
    // (a far return address taken off whole, in one 32-bit register: Win95 USER's 5:0011 (lstrcmpi) `pop eax / push word
    // es:[90h] / push eax / jmp 6E1` -- its callers push four words, not the five the body's `retf 0Ah` removes, and the C
    // passed a sixth and a seventh)
    if (kind == Distance::Far && n > 0 && at_i(0).mn == "pop" && eq_any(at_i(0).op_str, {"eax", "ebx", "ecx", "edx"})) {
        words = 1;
    } else {
        for (std::size_t q = 0; q < std::min<std::size_t>(n, static_cast<std::size_t>(words)); ++q)
            if (at_i(q).mn != "pop" || !in_regs(at_i(q).op_str)) return std::nullopt;
    }
    if (static_cast<std::int64_t>(n) < 2 * words + 2) return std::nullopt;
    std::vector<std::string> ret;
    for (std::size_t q = 0; q < std::min<std::size_t>(n, static_cast<std::size_t>(words)); ++q) ret.push_back(at_i(q).op_str);
    std::size_t k = static_cast<std::size_t>(words);
    std::int64_t added = 0, taken = 0;
    bool made_far = false;   // (a near return address made far by a `push cs` beneath it: the body ends in `retf`)
    // (and the caller's arguments it takes off, before adding its own or among them -- USER's 1:014C pops one, pushes 0 and 1
    // or 5 (a `jcxz` choosing), puts the return address back, sets slots in the stack and goes to 1:3E1E: its callers' stack
    // came out four bytes short in the gate; Win95 USER.88 (EndDialog) `pop ecx / pop ax / cwde / push eax / push ecx`, its
    // int widened to a long, and USER's 8:43D6 `pop eax / pop bx / xor ecx, ecx / pop cx / push ecx`)
    const auto quiet = [&](const Insn& i) {   // (moves nothing on the stack)
        std::string_view widened;
        if (i.mn == "cbw") widened = "ax";
        else if (i.mn == "cwde") widened = "eax";
        else if (i.mn == "cwd") widened = "dx";
        else if (i.mn == "cdq") widened = "edx";
        if (!widened.empty()) {   // (widening in a register)
            for (const std::string& r : ret)
                if (contains(widened, r) || contains(r, widened)) return false;
            return true;
        }
        if (eq_any(i.mn, {"xor", "mov", "sub", "cmp", "test", "and", "or", "movzx", "movsx"}) && !contains(before_comma(i.op_str), "sp")) return true;
        if (eq_any(i.mn, {"jcxz", "je", "jne"}) && is_hex_lit(i.op_str)) {
            const std::int64_t t = hex_of(i.op_str).value_or(0);
            return i.address < t && t <= i.address + 0x20;
        }
        return false;
    };
    while (k < n && (eq_any(at_i(k).mn, {"push", "pop", "into"}) || quiet(at_i(k))) && !(at_i(k).mn == "push" && at_i(k).op_str == ret.back())) {
        const Insn& q = at_i(k);
        if (q.mn == "into") {   // (a jump followed: it goes on there)
            ++k;
            continue;
        }
        if (q.mn == "pop") {
            if (!wide_reg(q.op_str) || std::find(ret.begin(), ret.end(), q.op_str) != ret.end()) return std::nullopt;
            taken += (q.op_str.starts_with("e") && q.op_str.size() == 3) ? 2 : 1;
        } else if (q.mn == "push" && q.op_str == "cs" && kind == Distance::Near && k + 1 < n && at_i(k + 1).mn == "push" &&
                   at_i(k + 1).op_str == ret.back()) {
            made_far = true;   // (no argument: the segment half of the return address)
        } else if (q.mn == "push") {   // (a 32-bit push is two words: GDI.612's `push 0` is 66 68 00000000)
            const bool pre66 = (q.bytes.size() > 0 && q.bytes[0] == 0x66) || (q.bytes.size() > 1 && q.bytes[1] == 0x66);
            added += pre66 ? 2 : 1;
        } else {
            const std::string_view first = before_comma(q.op_str);
            for (const std::string& r : ret)
                if (contains(first, r)) return std::nullopt;   // (its return address changed)
        }
        ++k;
    }
    std::vector<std::string> back;
    for (std::size_t q = k; q < std::min(n, k + static_cast<std::size_t>(words)); ++q)
        if (at_i(q).mn == "push") back.push_back(at_i(q).op_str);
    const std::vector<std::string> rev(ret.rbegin(), ret.rend());
    if (back != rev || !(added || made_far) || k + static_cast<std::size_t>(words) >= n) return std::nullopt;
    k += static_cast<std::size_t>(words);
    // (a call of its own then, and more words put under the return address with what it gave: Win95 USER.122, CallWindowProc, `pop eax / push 0 / push eax /
    // mov bx, sp / add bx, 10h / push ss / push bx / push cs / call 12Ch / pop ebx / push ax / push ebx / jmp` -- 14 bytes of its callers', not the body's 18)
    {
        std::size_t m = k;
        std::int64_t pushed = 0;
        bool far_call = false;
        for (; m < n; ++m) {
            const Insn& i = at_i(m);
            if (i.mn == "push") {
                far_call = i.op_str == "cs";
                if (!far_call) pushed += push_bytes(i);
            } else if (!(quiet(i) || (i.mn == "add" && !contains(before_comma(i.op_str), "sp")))) {
                break;
            }
        }
        if (m + 1 < n && is_direct_call(at_i(m)) && at_i(m + 1).mn == "pop") {
            const std::optional<SegOff> helper = direct_call_target(at_i(m), seg);
            const Distance helper_kind = far_call || at_i(m).mn == "lcall" ? Distance::Far : Distance::Near;
            if (helper && (helper->seg == seg || d.images.count(helper->seg) || d.segment_bytes.count(helper->seg)) && returns(d.loaded(helper->seg), helper->off, 600, helper_kind).pops == pushed)
                if (const auto rest = forwards(d, seg, at_i(m + 1).address, kind)) return std::max<std::int64_t>(0, *rest - 2 * added + 2 * taken);
        }
    }
    while (k + 1 < n && quiet(at_i(k))) ++k;   // (slots set beneath, then the jump)
    if (k >= n) return std::nullopt;
    const Insn& j = at_i(k);
    std::int64_t tseg, toff;
    // a far target "0x<seg>, 0x<off>" or "0x<seg>:0x<off>"
    const auto split_far = [](std::string_view os) -> std::optional<std::pair<std::int64_t, std::int64_t>> {
        std::size_t cut = os.find(", "), sepw = 2;
        if (cut == std::string_view::npos) {
            cut = os.find(':');
            sepw = 1;
        }
        if (cut == std::string_view::npos) return std::nullopt;
        const std::string_view a = os.substr(0, cut), c = os.substr(cut + sepw);
        if (!is_hex_lit(a) || !is_hex_lit(c)) return std::nullopt;
        return std::make_pair(hex_of(a).value_or(0), hex_of(c).value_or(0));
    };
    const auto far_target = j.mn == "ljmp" ? split_far(j.op_str) : std::nullopt;
    if (far_target) {
        if (far_target->first >= kExternSelector) return std::nullopt;   // (another module's: not known here)
        const SegOff w = where((far_target->first << 16) | far_target->second);
        tseg = w.seg;
        toff = w.off;
    } else if (j.mn == "into") {   // (a near jump, followed: the body there)
        tseg = seg;
        toff = j.address;
    } else if (j.mn == "jmp" && loaded.count(j.op_str)) {   // (to the address put in the register)
        tseg = seg;
        toff = loaded[j.op_str];
    } else if (eq_any(j.mn, {"mov", "enter", "push", "inc", "nop"})) {
        tseg = seg;   // (no jump: the body goes on right here)
        toff = j.address;
    } else {
        return std::nullopt;
    }
    const std::int64_t pop = returns(d.loaded(tseg), toff, 600, made_far ? Distance::Far : kind).pops;
    if (pop < 0) return std::nullopt;   // (none met)
    return std::max<std::int64_t>(0, pop - 2 * added + 2 * taken);
}

// Where a far jump to a function of this module goes, when it is all there is at seg:off.
static std::optional<SegOff> far_jump_on(const NeDescription& d, const Code16& code, std::int64_t off) {
    if (off < 0 || off + 5 > code.size()) return std::nullopt;
    const ByteView bytes = code.bytes().subspan(static_cast<std::size_t>(off), 5);
    if (bytes[0] != 0xEA) return std::nullopt;
    const std::int64_t to = bytes[1] | bytes[2] << 8, selector = bytes[3] | bytes[4] << 8;
    if (selector >= kExternSelector) return std::nullopt;   // (another module's: not known here)
    const SegOff w = where((selector << 16) | to);
    return d.images.contains(w.seg) || d.segment_bytes.contains(w.seg) ? std::optional(w) : std::nullopt;
}

std::optional<std::int64_t> forwards(const NeDescription& d, std::int64_t seg, std::int64_t off, Distance kind) {
    if (const auto known = forwards_by_its_shape(d, seg, off, kind)) return known;
    if (kind != Distance::Far) return std::nullopt;
    const auto image = d.images.find(seg);
    const Code16& code = (image != d.images.end() && !image->second.empty()) ? d.relocated(seg) : d.loaded(seg);
    // (a far jump to its body and no more takes off what the body does: LZEXPAND's 14:0224 and 14:022A go on to C functions that leave their argument to the
    // caller, and were taken to remove it)
    if (const auto to = far_jump_on(d, code, off)) {
        const std::int64_t pop = returns(d.loaded(to->seg), to->off, 10000, Distance::Far).pops;
        if (pop >= 0) return pop;
    }
    if (popped_by_hand(code, off, kind)) return std::nullopt;   // (what it takes by hand is counted beside its return, not here)
    return taken_by_the_stack(code, off);
}

// (found by comparing what is read of USER, GDI and KERNEL's exports with the prototypes of the Windows 3.1 header: 285 of 292 agreed. LoadBitmap asks for the
// caller's version between taking its return address off and putting it back; SetTimer, KillTimer and DestroyIcon go on through a register or a table)
std::optional<std::int64_t> published_arguments(std::string_view module, std::int64_t ordinal) {
    if (module == "USER") {
        switch (ordinal) {
        case 10: return 10;   // SetTimer(HWND, UINT, UINT, TIMERPROC)
        case 12: return 4;    // KillTimer(HWND, UINT)
        case 175: return 6;   // LoadBitmap(HINSTANCE, LPCSTR)
        case 457: return 2;   // DestroyIcon(HICON)
        default: return std::nullopt;
        }
    }
    if (module == "KERNEL" && ordinal == 150) return 2;   // DirectedYield(HTASK)
    // (Windows 95's KEYBOARD puts a handle of its own under its return address first, which its `retf` takes off with the arguments: four bytes too many)
    if (module == "KEYBOARD" && ordinal == 129) return 2;   // VkKeyScan(UINT)
    if (module == "KEYBOARD" && ordinal == 131) return 4;   // MapVirtualKey(UINT, UINT)
    return std::nullopt;
}

// Is the function at `off` one of the C runtime's long shifts: the long in DX:AX shifted CL places a bit at a time, `xor ch, ch /
// jcxz / shl ax, 1 / rcl dx, 1 / loop` (or `shr dx, 1` / `sar dx, 1` then `rcr ax, 1`) -- Microsoft's _aNlshl and _aNulshr bare,
// the Windows runtime's _LSHL and _LSHR inside a far frame (`inc bp / push bp / mov bp, sp / push ds`).
bool long_shift(ByteView code, std::int64_t off) {
    if (off < 0 || static_cast<std::size_t>(off) >= code.size()) return false;
    ByteView at = code.subspan(static_cast<std::size_t>(off));
    auto take = [&](std::initializer_list<int> p) {
        if (at.size() < p.size() || !std::equal(p.begin(), p.end(), at.begin())) return false;
        at = at.subspan(p.size());
        return true;
    };
    take({0x45, 0x55, 0x8B, 0xEC, 0x1E});
    if (!take({0x32, 0xED}) || at.size() < 2 || at[0] != 0xE3) return false;   // xor ch, ch / jcxz
    at = at.subspan(2);
    if (!(take({0xD1, 0xE0, 0xD1, 0xD2}) || take({0xD1, 0xEA, 0xD1, 0xD8}) || take({0xD1, 0xFA, 0xD1, 0xD8}))) return false;
    return take({0xE2, 0xFA});   // loop
}

namespace {

// The word a register is part of, where that is one _fastcall passes in: AX, DX or BX; else empty.
std::string_view argument_register(const std::string& reg) {
    if (eq_any(reg, {"ax", "al", "ah", "eax"})) return "ax";
    if (eq_any(reg, {"dx", "dl", "dh", "edx"})) return "dx";
    if (eq_any(reg, {"bx", "bl", "bh", "ebx"})) return "bx";
    return {};
}

// The registers a function's start pushes and gives back before a return: a save, not a read of an argument (WIN87EM's WEP). The pops before a return
// come in the reverse order of the pushes, each what was pushed last; a `pop bx` that comes right after a call, or ahead of the register pushed after
// BX, takes a call's argument off (NETDI's 7:006E: `enter 42h, 0 / push bx / push si` ... `call / pop bx`, its BX the near pointer it was given) -- unless the pops from there undo every push, two or more (KEYBOARD's 9:0367: `push ax / push bx` ... `lcall /
// pop bx / pop ax / ret`).
std::set<std::string_view> given_back(const Code16& code, std::int64_t off) {
    std::vector<std::string> pushed;   // at its start, in order
    for (const Insn& i : code.decode(off, off + 24, true)) {
        if (i.mn == "push" && !i.operands.empty() && i.operands[0].kind == OperandKind::Register) pushed.push_back(i.op_str);
        else if (!eq_any(i.mn, {"mov", "enter", "sub", "nop", "inc", "pop"})) break;
    }
    std::set<std::string_view> out;
    const std::vector<Insn> ins = code.decode(off, off + 160, true);
    for (std::size_t k = 0; k < ins.size(); ++k) {
        if (ins[k].in_group(kGroupRet) || eq_any(ins[k].mn, {"iret", "retf"})) break;
        if (ins[k].mn != "pop" || argument_register(ins[k].op_str).empty()) continue;
        bool returns = false;
        for (std::size_t q = k + 1; q < ins.size() && q < k + 8 && !returns; ++q) {
            if (ins[q].in_group(kGroupRet) || ins[q].mn == "retf") returns = true;
            else if (!eq_any(ins[q].mn, {"pop", "leave", "dec"}) && !(ins[q].mn == "mov" && ins[q].op_str == "sp, bp")) break;
        }
        const auto at = std::find(pushed.begin(), pushed.end(), ins[k].op_str);
        if (!returns || at == pushed.end()) continue;
        bool undoes_all = pushed.size() > 1 && k + pushed.size() < ins.size();
        for (std::size_t q = 0; undoes_all && q < pushed.size(); ++q) undoes_all = ins[k + q].mn == "pop" && ins[k + q].op_str == pushed[pushed.size() - 1 - q];
        if (std::next(at) == pushed.end() ? undoes_all || k == 0 || !ins[k - 1].in_group(kGroupCall) : k > 0 && ins[k - 1].mn == "pop" && ins[k - 1].op_str == *std::next(at))
            out.insert(argument_register(ins[k].op_str));
    }
    // Kept round its first call, with CX, which holds no argument: hand-written code does that (SYSDETMG's 6:1196: `push bx / push cx / push dx / push dx /
    // call / pop dx / pop cx / pop bx`, the second DX the call's argument). A compiler keeps what it still needs in the frame.
    std::vector<std::string> kept;
    for (std::size_t k = 0; k < ins.size(); ++k) {
        if (ins[k].mn == "push" && !(kept.empty() && ins[k].op_str == "bp")) kept.push_back(ins[k].op_str);   // (its frame's BP first: 6:1510)
        if (ins[k].in_group(kGroupJump) || ins[k].in_group(kGroupRet) || eq_any(ins[k].mn, {"pop", "int", "iret", "retf"})) break;
        if (!ins[k].in_group(kGroupCall)) continue;
        std::vector<std::string> back;
        for (std::size_t q = k + 1; q < ins.size() && ins[q].mn == "pop"; ++q) back.insert(back.begin(), ins[q].op_str);
        if (std::find(back.begin(), back.end(), "cx") != back.end() && back.size() > 1 && back.size() <= kept.size() && std::equal(back.begin(), back.end(), kept.begin()))
            for (const std::string& r : back)
                if (const std::string_view f = argument_register(r); !f.empty()) out.insert(f);
        break;
    }
    return out;
}

// What the instruction reads of AX, DX and BX that `written` does not have, into `taken`; what it writes, into `written`.
void take_registers(const Insn& i, const std::set<std::string_view>& saved, std::set<std::string_view>& written, RegisterArguments& taken) {
    const std::vector<std::string> ops = split_strip_commas(i.op_str);
    if (i.mn == "push" && ops.size() == 1 && saved.count(argument_register(ops[0]))) return;
    // (USER's GetWindowLong family enters at `mov cl, 5 / test ax, imm16 / mov cl, 1 ...`: the `test ax` (A9) is the skip idiom, its
    // immediate the next entry's `mov cl, imm8` -- it reads nothing, and the arguments are on the stack, a pascal frame's)
    if (i.bytes.size() == 3 && i.bytes[0] == 0xA9 && (i.bytes[1] & 0xF8) == 0xB0) return;
    const bool same = eq_any(i.mn, {"xor", "sub", "sbb"}) && ops.size() == 2 && ops[0] == ops[1];
    // (`xchg bx, ax` before `jmp word ptr cs:[bx+..]` is a short `mov bx, ax`: what BX held is not wanted)
    const bool moved = i.mn == "xchg" && eq_any(i.op_str, {"bx, ax", "ax, bx"});
    // (`shl eax, 10h` and `shrd eax, edx, 10h` put a pair of words together: the upper halves are pushed out)
    const bool low_half = eq_any(i.mn, {"shl", "shrd"}) && !i.operands.empty() && i.operands.back().kind == OperandKind::Immediate && (i.operands.back().imm & 0xFF) == 16;
    if (!same) {
        for (std::uint16_t r : i.regs_read) {
            const std::string name = register_name16(r);
            const std::string_view f = argument_register(name);
            if (f.empty() || written.count(f) || (moved && f == "bx")) continue;
            std::uint16_t& bits = f == "ax" ? taken.ax : f == "dx" ? taken.dx : taken.bx;
            bits |= i.mn == "push" || name.back() == 'l' ? 0x00FF : name.back() == 'h' ? 0xFF00 : 0xFFFF;
            if (name.front() == 'e' && !low_half) taken.wide = true;
        }
    }
    for (std::uint16_t r : i.regs_write) {
        const std::string_view f = argument_register(register_name16(r));
        if (!f.empty()) written.insert(f);
    }
}

RegisterArguments read_register_arguments(const Code16& code, std::int64_t off, int depth);

RegisterArguments register_arguments_within(const Code16& code, std::int64_t off, int depth) {
    return code.registers_taken(off, depth, [&] { return read_register_arguments(code, off, depth); });
}

RegisterArguments read_register_arguments(const Code16& code, std::int64_t off, int depth) {
    const std::set<std::string_view> saved = given_back(code, off);
    // (BX pushed to be kept round something and popped again before the way leaves, nothing reading it after: NETDI's 39:0000 round its `int 2Fh`, VMODCTL's
    // 2:05AA round a call through a pointer -- taken for its argument, each caller's C handed on a BX it never had)
    const auto kept_round = [&code](const Insn& i) {
        if (i.mn != "push" || i.op_str != "bx") return false;
        bool popped = false;
        int above = 0;   // words pushed since: the pop is of this push where there are none
        for (const Insn& on : code.decode(i.end(), i.end() + 64, true)) {
            if (on.in_group(kGroupJump) || on.in_group(kGroupRet) || !on.regs_ok) break;
            const auto touches = [&](const auto& registers) {
                return std::any_of(registers.begin(), registers.end(), [](std::uint16_t r) { return argument_register(register_name16(r)) == "bx"; });
            };
            if (popped && touches(on.regs_read)) return false;
            if (popped && touches(on.regs_write)) break;
            if (popped) continue;
            if (on.mn == "push") ++above;
            else if (on.mn == "pop" && above-- == 0) {
                if (on.op_str != "bx") return false;
                popped = true;
            }
        }
        return popped;
    };
    RegisterArguments first;
    std::set<std::string_view> set;
    for (const Insn& i : code.decode(off, off + 64, true)) {
        if (i.in_group(kGroupJump) || i.in_group(kGroupCall) || i.in_group(kGroupRet) || eq_any(i.mn, {"int", "iret", "retf"}) || !i.regs_ok) break;
        if (!set.count("bx") && kept_round(i)) continue;
        take_registers(i, saved, set, first);
    }
    // It takes some: what else it takes may be read past its first jump, or by a near function it calls with them as they came. One that takes none there may
    // still take BX (NETDI's 12:04D0: `cmp word ptr [282h], 0 / je / push bx / push 8 / lcall GETWINDOWLONG`), which nothing uses as scratch without setting it;
    // AX and DX past a jump are as often what was left there.
    const auto mask_of = [](const std::set<std::string_view>& w) { return (w.count("ax") ? 1 : 0) | (w.count("dx") ? 2 : 0) | (w.count("bx") ? 4 : 0); };
    RegisterArguments taken = first;
    std::set<std::pair<std::int64_t, int>> seen;
    std::vector<std::pair<std::int64_t, std::set<std::string_view>>> work{{off, {}}};
    while (!work.empty() && seen.size() < 4000) {
        auto [at, written] = work.back();
        work.pop_back();
        while (at < code.size() && written.size() < 3 && seen.insert({at, mask_of(written)}).second) {
            const std::vector<Insn> here = code.decode(at, at + 16, true, 1);
            if (here.empty() || !here[0].regs_ok || here[0].in_group(kGroupRet) || eq_any(here[0].mn, {"int", "iret", "retf", "ljmp"})) break;
            const Insn& i = here[0];
            if (i.in_group(kGroupCall)) {
                if (i.mn == "call" && i.imm_first() && depth < 3) {
                    const RegisterArguments on = register_arguments_within(code, i.first_imm() & 0xFFFF, depth + 1);
                    if (!written.count("ax")) taken.ax |= on.ax;
                    if (!written.count("dx")) taken.dx |= on.dx;
                    if (!written.count("bx")) taken.bx |= on.bx;
                    if (on.wide && ((on.ax && !written.count("ax")) || (on.dx && !written.count("dx")) || (on.bx && !written.count("bx")))) taken.wide = true;
                }
                break;   // (it leaves its own in all three)
            }
            if (written.count("bx") || !kept_round(i)) take_registers(i, saved, written, taken);
            if (i.in_group(kGroupJump)) {
                if (!i.imm_first()) break;
                const std::int64_t to = i.first_imm() & 0xFFFF;
                if (i.mn == "jmp") {
                    at = to;
                    continue;
                }
                work.push_back({to, written});
            }
            at = i.end();
        }
    }
    if (first.any()) return taken;
    if (taken.bx != 0) taken.bx = 0xFFFF;   // (pushed for a call, not kept in the frame: a word)
    return taken.bx != 0 ? taken : first;
}

// Does the function at `off` take arguments in AX, DX or BX (Microsoft C's _fastcall): its straight-line start (to the
// first jump, call or return) reads one of them (or AL, DL, BL) before it writes it. SUWIN's 7:0000 begins `push bp / mov
// bp, sp / push ax` -- its char argument, kept in its frame -- and its callers load AX just before the call. Of one that does, every register it reads on
// any way through it before that is written.
//
// One kept in the frame (`push ax`) is taken for a char, the only kind its caller sets half of -- unless the function reads the whole word where it was
// put: NETDI's 32:045C pushes DX and AX and hands `push dword ptr [bp-30h]` on, a far pointer whose halves were compared by their low bytes.
RegisterArguments read_register_argument_bits(const Code16& code, std::int64_t off) {
    RegisterArguments taken = register_arguments_within(code, off, 0);
    if (taken.ax != 0xFF && taken.dx != 0xFF && taken.bx != 0xFF) return taken;
    std::map<std::int64_t, std::uint16_t*> kept;   // where in the frame -> the register's bits
    std::optional<std::int64_t> sp;                // SP, from BP
    for (const Insn& i : code.decode(off, off + 32, true)) {
        const std::vector<std::string> ops = split_strip_commas(i.op_str);
        if (i.mn == "enter" && i.bytes.size() == 4 && i.bytes[3] == 0) sp = -static_cast<std::int64_t>(i.bytes[1] | i.bytes[2] << 8);
        else if (i.mn == "mov" && i.op_str == "bp, sp") sp = 0;
        else if (i.mn == "sub" && sp && ops.size() == 2 && ops[0] == "sp" && i.imm_first() == false && !i.operands.empty() && i.operands.back().kind == OperandKind::Immediate) *sp -= i.operands.back().imm & 0xFFFF;
        else if (i.mn == "push" && ops.size() == 1) {
            if (!sp) continue;
            *sp -= 2;
            if (ops[0] == "ax") kept[*sp] = &taken.ax;
            if (ops[0] == "dx") kept[*sp] = &taken.dx;
            if (ops[0] == "bx") kept[*sp] = &taken.bx;
        } else break;
    }
    std::set<std::int64_t> seen;
    std::vector<std::int64_t> work{off};
    while (!kept.empty() && !work.empty()) {
        std::int64_t at = work.back();
        work.pop_back();
        while (seen.size() < 4000 && seen.insert(at).second) {
            const std::vector<Insn> here = code.decode(at, at + 16, true, 1);
            if (here.empty()) break;
            const Insn& i = here[0];
            for (const Operand& o : i.operands)
                if (o.kind == OperandKind::Memory && register_name16(o.base) == "bp" && o.index == 0 && i.mn != "lea") {
                    const std::int64_t place = static_cast<std::int16_t>(o.disp & 0xFFFF), size = eq_any(i.mn, {"les", "lds"}) ? 4 : o.size;
                    for (const auto& [slot, bits] : kept)
                        if (*bits == 0xFF && place <= slot && slot + 2 <= place + size) *bits = 0xFFFF;
                }
            if (i.in_group(kGroupRet) || eq_any(i.mn, {"ret", "retf", "iret", "ljmp"})) break;
            if (i.in_group(kGroupJump)) {
                if (!i.imm_first()) break;
                work.push_back(i.first_imm() & 0xFFFF);
                if (i.mn == "jmp") break;
            }
            at = i.end();
        }
    }
    return taken;
}

constexpr int kWithFrame = 7;   // (no depth of register_arguments_within: what its frame says is in it as well)

}  // namespace

RegisterArguments register_argument_bits(const Code16& code, std::int64_t off) {
    return code.registers_taken(off, kWithFrame, [&] { return read_register_argument_bits(code, off); });
}

std::uint32_t byte_argument_words(const Code16& code, std::int64_t off, bool far) {
    const std::int64_t first = far ? 6 : 4;
    std::uint32_t low = 0, whole = 0;
    bool framed = false;
    std::set<std::int64_t> seen;
    std::vector<std::int64_t> work{off};
    while (!work.empty()) {
        std::int64_t at = work.back();
        work.pop_back();
        while (seen.insert(at).second) {
            if (seen.size() > 4000) return 0;
            const std::vector<Insn> here = code.decode(at, at + 16, true, 1);   // (with its operands, which one() leaves out)
            if (here.empty()) return 0;
            const Insn* i = &here[0];
            const bool frame = i->mn == "enter" || (i->mn == "mov" && i->op_str == "bp, sp");
            if (frame) framed = true;
            else if (i->mn != "leave" && !(eq_any(i->mn, {"push", "pop", "inc", "dec"}) && i->op_str == "bp") && i->op_str != "sp, bp") {
                for (const Operand& o : i->operands) {
                    if (o.kind == OperandKind::Register && register_name16(o.reg) == "bp") return 0;   // (BP handed on, or changed)
                    if (o.kind != OperandKind::Memory || register_name16(o.base) != "bp") continue;
                    if (!framed) return 0;
                    const std::int64_t place = static_cast<std::int16_t>(o.disp & 0xFFFF) - first;
                    if (o.index != 0 && place < -first) continue;   // (an array among its locals: NETDI's 35:1F40, a drive's letter before a path)
                    if (o.index != 0) return 0;   // (one in the frame above them, walked: it may reach them)
                    const std::int64_t size = eq_any(i->mn, {"les", "lds"}) ? 4 : o.size;
                    if (place + std::max<std::int64_t>(size, 1) <= 0 && i->mn != "lea") continue;
                    if (place < 0 && i->mn == "lea") continue;   // (a local's)
                    if (place < 0 || size <= 0 || i->mn == "lea") return 0;
                    for (std::int64_t k = place / 2; k <= (place + size - 1) / 2 && k < 32; ++k)
                        (size == 1 && place % 2 == 0 ? low : whole) |= 1u << k;
                }
            }
            if (i->in_group(kGroupRet) || eq_any(i->mn, {"ret", "retf", "iret"})) break;
            if (i->in_group(kGroupJump) || i->mn.starts_with("j") || i->mn.starts_with("loop")) {
                if (!i->imm_first() || i->mn == "ljmp") return 0;
                work.push_back(i->first_imm() & 0xFFFF);
                if (i->mn == "jmp") break;
            }
            at = i->end();
        }
    }
    return low & ~whole;
}

// {where the code of `s` has a segment's selector alone: that segment} (a fix-up's place is told as two bytes before)
static std::map<std::int64_t, std::uint32_t> selectors_alone(const formats::ne::Module& ne, const formats::ne::Segment& s) {
    std::map<std::int64_t, std::uint32_t> out;
    for (const formats::ne::InternalPlace& p : ne.internal_places(s))
        if (p.source == 2) out[static_cast<std::int64_t>(p.site) + 2] = p.segment;
    return out;
}

// Whether two instructions beside each other give the offset and the selector of one far pointer: `push seg / push offset`, or the two words of it stored
// (`mov [bp-1Eh], offset / mov [bp-1Ch], seg`, either first). The shapes in which the assembly of a function that is kept names it (asm16.cpp, pointer_selector).
static bool one_far_pointer(const Insn& offset, const Insn& selector) {
    constexpr std::int64_t kPushWord = 3;
    if (offset.mn == "push") return selector.mn == "push" && selector.end() == offset.address && offset.size == kPushWord && selector.size == kPushWord;
    if (offset.mn != "mov" || selector.mn != "mov" || (selector.end() != offset.address && offset.end() != selector.address)) return false;
    const Operand& low = offset.operands.front();
    const Operand& high = selector.operands.front();
    return low.kind == OperandKind::Memory && high.kind == OperandKind::Memory && low.size == 2 && high.size == 2 && low.base == high.base &&
           low.index == high.index && low.segment == high.segment && low.disp + 2 == high.disp;
}

std::set<SegOff> named_by_number(const formats::ne::Module& ne, const std::set<SegOff>& at) {
    std::set<SegOff> named, reached;
    for (const formats::ne::Entry& e : ne.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused) reached.insert(SegOff{e.segment, e.offset});
    std::set<std::uint64_t> placed;   // (a fix-up's word is no number: its place in the file)
    std::map<std::uint32_t, std::vector<std::uint32_t>> starts;
    for (const SegOff& place : at) starts[static_cast<std::uint32_t>(place.seg)].push_back(static_cast<std::uint32_t>(place.off));
    for (const formats::ne::Segment& s : segments_read(ne)) {
        for (const formats::ne::InternalPlace& p : ne.internal_places(s)) {
            reached.insert(SegOff{p.segment, p.offset});
            placed.insert(s.file_offset + p.site);
        }
    }
    const ByteView file = ne.data();
    for (const formats::ne::Segment& s : segments_read(ne)) {
        const auto own = starts.find(s.index);
        if (s.is_data() || s.file_offset == 0 || own == starts.end()) continue;
        const std::size_t from = std::min<std::size_t>(s.file_offset, file.size());
        const ByteView bytes = file.subspan(from, std::min<std::size_t>(s.length, file.size() - from));
        const Code16 code(Bytes(bytes.begin(), bytes.end()));
        const std::map<std::int64_t, std::uint32_t> selectors = selectors_alone(ne, s);
        // (beside its own segment's selector it is a far pointer's offset, which the C names, and the assembly as well: named_by_halves)
        const auto gives_selector = [&](const std::vector<Insn>& ins, std::size_t q, const Insn& offset) {
            if (q >= ins.size() || ins[q].operands.empty()) return false;
            const auto selector = selectors.find(ins[q].end() - 2);
            return selector != selectors.end() && selector->second == s.index && one_far_pointer(offset, ins[q]);
        };
        std::vector<std::uint32_t>& offs = own->second;
        std::sort(offs.begin(), offs.end());
        for (std::size_t k = 0; k < offs.size(); ++k) {
            const std::vector<Insn> ins = function_code(code, offs[k], k + 1 < offs.size() ? offs[k + 1] : code.size(), true);
            for (std::size_t q = 0; q < ins.size(); ++q) {
                const Insn& i = ins[q];
                if (i.operands.empty() || i.operands.back().kind != OperandKind::Immediate) continue;
                const std::int64_t value = i.operands.back().imm & 0xFFFF;
                const SegOff place{s.index, static_cast<std::uint32_t>(value)};
                if ((i.in_group(kGroupCall) || i.in_group(kGroupJump)) && i.imm_first()) reached.insert(place);
                else if (eq_any(i.mn, {"push", "mov"}) && value != 0 && at.contains(place) && !placed.contains(s.file_offset + static_cast<std::uint64_t>(i.end()) - 2) &&
                         !selectors.contains(i.end() - 2) && !gives_selector(ins, q - 1, i) && !gives_selector(ins, q + 1, i))
                    named.insert(place);
            }
        }
    }
    std::erase_if(named, [&](const SegOff& place) { return reached.contains(place); });
    return named;
}

std::map<SegOff, std::set<SegOff>> named_by_halves(const formats::ne::Module& ne, const std::set<SegOff>& at) {
    std::map<SegOff, std::set<SegOff>> out;
    std::map<std::uint32_t, std::vector<std::uint32_t>> starts;
    for (const SegOff& place : at) starts[static_cast<std::uint32_t>(place.seg)].push_back(static_cast<std::uint32_t>(place.off));
    const ByteView file = ne.data();
    for (const formats::ne::Segment& s : segments_read(ne)) {
        const auto own = starts.find(s.index);
        if (s.is_data() || s.file_offset == 0 || own == starts.end()) continue;
        const std::map<std::int64_t, std::uint32_t> selectors = selectors_alone(ne, s);
        if (selectors.empty()) continue;
        const std::size_t from = std::min<std::size_t>(s.file_offset, file.size());
        const ByteView bytes = file.subspan(from, std::min<std::size_t>(s.length, file.size() - from));
        const Code16 code(Bytes(bytes.begin(), bytes.end()));
        std::vector<std::uint32_t>& offs = own->second;
        std::sort(offs.begin(), offs.end());
        for (std::size_t k = 0; k < offs.size(); ++k) {
            const std::vector<Insn> ins = function_code(code, offs[k], k + 1 < offs.size() ? offs[k + 1] : code.size(), true);
            const auto number = [](const Insn& i) { return eq_any(i.mn, {"mov", "push"}) && !i.operands.empty() && i.operands.back().kind == OperandKind::Immediate; };
            for (std::size_t q = 0; q < ins.size(); ++q) {
                const auto selector = number(ins[q]) ? selectors.find(ins[q].end() - 2) : selectors.end();
                if (selector == selectors.end()) continue;
                for (const std::size_t beside : {q - 1, q + 1}) {
                    if (beside >= ins.size() || !number(ins[beside]) || selectors.contains(ins[beside].end() - 2)) continue;
                    const SegOff place{selector->second, static_cast<std::uint32_t>(ins[beside].operands.back().imm & 0xFFFF)};
                    if (place.off != 0 && at.contains(place)) out[SegOff{s.index, offs[k]}].insert(place);
                }
            }
        }
    }
    return out;
}

std::vector<FaultRange> fault_ranges(const formats::ne::Module& ne) {
    std::vector<FaultRange> out;
    std::optional<std::uint32_t> ordinal;
    for (const auto& names : {ne.resident_names(), ne.nonresident_names()})
        for (const formats::ne::Name& n : names)
            if (!ordinal && n.name == "__GP" && n.ordinal != 0) ordinal = n.ordinal;
    if (!ordinal) return out;
    SegOff table{0, 0};
    for (const formats::ne::Entry& e : ne.entries())
        if (e.kind != formats::ne::Entry::Kind::Unused && e.ordinal == *ordinal) table = SegOff{e.segment, e.offset};
    const ByteView file = ne.data();
    for (const formats::ne::Segment& s : segments_read(ne)) {
        if (s.index != table.seg || s.file_offset == 0) continue;
        const std::size_t from = std::min<std::size_t>(s.file_offset, file.size());
        const ByteView bytes = file.subspan(from, std::min<std::size_t>(s.length, file.size() - from));
        const auto word = [&](std::size_t p) { return static_cast<std::uint32_t>(bytes[p] | bytes[p + 1] << 8); };
        std::map<std::size_t, std::uint32_t> selectors;   // (where a segment's selector alone is written)
        for (const formats::ne::Relocation& r : ne.relocations(s)) {
            const auto* ref = std::get_if<formats::ne::InternalRef>(&r.target);
            if (ref == nullptr || r.source != 2 || ref->segment == 0xFF) continue;
            for (std::size_t site = r.offset; site + 1 < bytes.size() && selectors.try_emplace(site, ref->segment).second && !r.additive();) site = word(site);
        }
        for (std::size_t row = table.off; row + 8 <= bytes.size() && selectors.contains(row); row += 8)
            out.push_back({selectors.at(row), word(row + 2), word(row + 4), word(row + 6)});
    }
    return out;
}

NearCodeTables near_code_tables(const formats::ne::Module& ne, const std::set<SegOff>& at) {
    NearCodeTables out;
    const std::uint32_t auto_seg = ne.header().autodata_segment;
    std::map<std::uint32_t, formats::ne::Segment> segs;
    for (const formats::ne::Segment& s : segments_read(ne)) segs[s.index] = s;
    const auto auto_it = segs.find(auto_seg);
    if (auto_seg == 0 || auto_it == segs.end() || auto_it->second.file_offset == 0) return out;
    const ByteView file = ne.data();
    const auto slice = [&](const formats::ne::Segment& s) {
        const std::size_t from = std::min<std::size_t>(s.file_offset, file.size());
        return file.subspan(from, std::min<std::size_t>(s.length, file.size() - from));
    };
    const ByteView data = slice(auto_it->second);
    std::set<std::size_t> written;   // the bytes the loader writes: no numbers
    for (const formats::ne::InternalPlace& p : ne.internal_places(auto_it->second))
        for (std::size_t k = 0; k < (p.source == 5 ? 2u : 4u); ++k) written.insert(p.site + k);
    std::map<std::uint32_t, std::set<std::uint32_t>> starts;
    for (const SegOff& place : at) starts[static_cast<std::uint32_t>(place.seg)].insert(static_cast<std::uint32_t>(place.off));
    static const std::set<std::string, std::less<>> address_registers = {"bx", "si", "di", "ax", "cx", "dx"};
    struct Run {
        std::uint32_t seg;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> words;   // (where in the data, the function's offset)
    };
    std::vector<Run> runs;
    for (const auto& [sg, offsets] : starts) {
        const auto seg = segs.find(sg);
        if (seg == segs.end() || seg->second.file_offset == 0 || offsets.size() < 2) continue;
        bool indirect = false;
        std::set<std::int64_t> immediates;
        for (const Insn& i : decode16(slice(seg->second), 0, false)) {
            if ((i.mn == "call" || i.mn == "jmp") && i.op_str.starts_with("word ptr [")) indirect = true;
            if (i.mn == "mov") {
                // exactly one ", 0x" and a register first: `mov di, 0x776`
                const std::size_t first = i.op_str.find(", 0x");
                if (first != std::string::npos && i.op_str.find(", 0x", first + 1) == std::string::npos && address_registers.contains(i.op_str.substr(0, 2))) {
                    if (const auto value = text::parse_int<std::int64_t>(std::string_view(i.op_str).substr(first + 2), 16)) immediates.insert(*value);
                }
            }
        }
        if (!indirect) continue;
        for (const std::size_t align : {0u, 1u}) {
            Run run{sg, {}};
            const auto flush = [&] {
                if (run.words.size() >= 3 || (run.words.size() >= 2 && immediates.contains(run.words[0].first))) runs.push_back(run);
                run.words.clear();
            };
            for (std::size_t p = align; p + 1 < data.size(); p += 2) {
                const std::uint32_t w = static_cast<std::uint32_t>(data[p]) | static_cast<std::uint32_t>(data[p + 1]) << 8;
                if (w != 0 && offsets.contains(w) && !written.contains(p) && !written.contains(p + 1)) run.words.emplace_back(static_cast<std::uint32_t>(p), w);
                else flush();
            }
            flush();
        }
    }
    // (the longest first: a shorter one over the same bytes, or one as long of another segment, is not told from chance)
    std::stable_sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) { return a.words.size() > b.words.size(); });
    std::map<std::uint32_t, std::pair<std::size_t, std::size_t>> taken;   // a byte of the data -> (its run, how long)
    for (std::size_t n = 0; n < runs.size(); ++n) {
        const Run& run = runs[n];
        std::set<std::size_t> over;
        for (const auto& [site, off] : run.words)
            for (std::uint32_t k = 0; k < 2; ++k)
                if (const auto t = taken.find(site + k); t != taken.end()) over.insert(t->second.first);
        const auto doubt = [&](const Run& r) {
            for (const auto& [site, off] : r.words) out.unsure.insert(SegOff{r.seg, off});
        };
        for (const std::size_t other : over)
            if (runs[other].words.size() == run.words.size()) doubt(runs[other]);
        if (!over.empty()) {
            doubt(run);
            continue;
        }
        for (const auto& [site, off] : run.words) {
            out.sites.emplace(site, SegOff{run.seg, off});
            taken[site] = taken[site + 1] = {n, run.words.size()};
        }
    }
    return out;
}

std::optional<DriverService> driver_service(ByteView segment, std::size_t off) {
    std::size_t at = off;
    const auto take = [&](std::initializer_list<std::uint8_t> bytes) {
        if (at > segment.size() || segment.size() - at < bytes.size() || !std::equal(bytes.begin(), bytes.end(), segment.begin() + static_cast<std::ptrdiff_t>(at))) return false;
        at += bytes.size();
        return true;
    };
    const auto word = [&]() -> std::optional<std::uint16_t> {
        if (at > segment.size() || segment.size() - at < 2) return std::nullopt;
        at += 2;
        return static_cast<std::uint16_t>(segment[at - 2] | segment[at - 1] << 8);
    };
    DriverService out;
    if (!take({0xC8, 0x08, 0x00, 0x00})) return std::nullopt;                                // enter 8, 0
    if (take({0xC7, 0x46, 0xFE, 0x00, 0x00, 0xC7, 0x46, 0xF8})) {                            // mov word ptr [bp-2], 0 / mov word ptr [bp-8], number
        const auto number = word();
        if (!number) return std::nullopt;
        out.number = *number;
    } else if ((!take({0x33, 0xC0}) && !take({0x2B, 0xC0})) || !take({0x89, 0x46, 0xFE, 0x89, 0x46, 0xF8}))   // xor ax, ax / mov [bp-2], ax / mov [bp-8], ax
        return std::nullopt;
    if (!take({0x0E, 0xE8})) return std::nullopt;                                            // push cs / call getter
    const auto distance = word();
    if (!distance) return std::nullopt;
    out.getter = static_cast<std::uint16_t>(at + *distance);
    if (!take({0x89, 0x46, 0xFA, 0x89, 0x56, 0xFC, 0x0B, 0xD0, 0x75, 0x04, 0x33, 0xC0, 0xC9, 0xC3,   // mov [bp-6], ax / mov [bp-4], dx / or dx, ax / jne / xor ax, ax / leave / ret
               0x8B, 0x46, 0xF8, 0xFF, 0x5E, 0xFA, 0x89, 0x46, 0xFE, 0x8B, 0x46, 0xFE, 0xC9, 0xC3}))   // mov ax, [bp-8] / lcall [bp-6] / mov [bp-2], ax / mov ax, [bp-2] / leave / ret
        return std::nullopt;
    return out;
}

std::uint32_t byte_written_words(const Code16& code, std::int64_t off, bool far) {
    constexpr std::int64_t kGlobal = -1;   // (a pointer of the module's own, no argument: a copy of one put there was read as a word on its way)
    const std::int64_t first = far ? 6 : 4;
    std::uint32_t bytes = 0, other = 0;
    bool framed = false;
    std::set<std::int64_t> seen;
    struct Way {
        std::int64_t at;
        std::map<std::string, std::int64_t> holds;   // the offset registers ES goes with -> the argument word, or kGlobal
    };
    std::vector<Way> work{{off, {}}};
    while (!work.empty()) {
        auto [at, holds] = work.back();
        work.pop_back();
        while (seen.insert(at).second) {
            if (seen.size() > 4000) return 0;
            const std::vector<Insn> here = code.decode(at, at + 16, true, 1);
            if (here.empty() || !here[0].regs_ok) return 0;
            const Insn& i = here[0];
            if (i.mn == "enter" || (i.mn == "mov" && i.op_str == "bp, sp")) framed = true;
            std::optional<std::pair<std::string, std::int64_t>> loaded;
            for (const Operand& o : i.operands) {
                if (o.kind != OperandKind::Memory) continue;
                const std::string base = register_name16(o.base);
                if (base == "bp") {
                    if (!framed || o.index != 0) return 0;
                    const std::int64_t place = static_cast<std::int16_t>(o.disp & 0xFFFF) - first;
                    if (place + 4 <= 0) continue;
                    if (i.mn == "les" && place >= 0 && place % 2 == 0 && place < 60) loaded = {register_name16(i.operands[0].reg), place / 2};
                    else if (i.mn == "lea") return 0;
                    else
                        for (std::int64_t k = std::max<std::int64_t>(place, 0) / 2; k <= (place + std::max<std::int64_t>(o.size, 1) - 1) / 2 && k < 32; ++k) other |= 1u << k;
                } else if (register_name16(o.segment) == "es") {
                    const auto held = o.index == 0 ? holds.find(base) : holds.end();
                    if (held == holds.end()) return 0;   // (which pointer it is, not known here)
                    if (held->second == kGlobal) continue;
                    const bool one = i.mn == "mov" && o.size == 1 && o.disp == 0 && &o == &i.operands[0];
                    (one ? bytes : other) |= 1u << held->second;
                } else if (i.mn == "les" && o.base == 0 && o.index == 0) {   // (LZEXPAND's 6:0000 copies the byte from its buffer, `les bx, [52h]`)
                    loaded = {register_name16(i.operands[0].reg), kGlobal};
                }
            }
            if (i.in_group(kGroupCall)) holds.clear();
            for (std::uint16_t r : i.regs_write) {
                const std::string name = register_name16(r);
                if (name == "es") holds.clear();
                else holds.erase(name);
            }
            if (loaded) holds = {{loaded->first, loaded->second}};
            if (i.in_group(kGroupRet) || eq_any(i.mn, {"ret", "retf", "iret"})) break;
            if (i.in_group(kGroupJump) || i.mn.starts_with("loop")) {
                if (!i.imm_first() || i.mn == "ljmp") return 0;
                work.push_back({i.first_imm() & 0xFFFF, holds});
                if (i.mn == "jmp") break;
            }
            at = i.end();
        }
    }
    return bytes & ~other;
}

bool register_arguments(const Code16& code, std::int64_t off) { return register_argument_bits(code, off).any(); }

// Is the function at `off` a helper whose effect is on its caller's registers: a short straight run to a plain `ret` -- no
// frame, no branch, no call -- that leaves SI, DI or DS changed, registers a C function keeps for its caller? KEYBOARD's
// sub_9_0A6B, `push ax / push bx / mov ax, ds / add ax, 8 / mov ds, ax / xor si, si / pop bx / pop ax / ret`, moves OEMTOANSI's
// source pointer DS:SI on to the next 64K of a huge buffer. As a function of its own its C can only `return`, and the caller's
// C goes on through the old pointer (its copy past 64K went back over the start). Such a helper is decompiled as part of each
// caller -- the description's `inline` -- so the caller's C moves its own pointer.
bool register_helper(const Code16& code, std::int64_t off, std::optional<std::int64_t> end) {
    const auto kept = [](const std::string& reg) -> std::string_view {
        if (reg == "si" || reg == "esi") return "si";
        if (reg == "di" || reg == "edi") return "di";
        if (reg == "ds") return "ds";
        return {};
    };
    const std::int64_t stop = !end ? off + 48 : std::min(*end, off + 48);
    std::vector<std::string> pushed;
    std::set<std::string_view> changed;
    int k = 0;
    for (const Insn& i : code.decode(off, stop, true)) {
        if (k >= 16) return false;
        ++k;
        if (i.mn == "ret" && i.op_str.empty()) return pushed.empty() && !changed.empty();
        if (i.in_group(kGroupJump) || i.in_group(kGroupCall) || i.in_group(kGroupRet) || i.in_group(kGroupInt) ||
            eq_any(i.mn, {"retf", "iret", "enter", "leave", "int", "into"}))
            return false;
        if (!i.regs_ok) return false;
        std::set<std::string> names;
        for (std::uint16_t r : i.regs_read) names.insert(register_name16(r));
        for (std::uint16_t r : i.regs_write) names.insert(register_name16(r));
        std::set<std::string_view> frame = {"bp", "ebp", "sp", "esp"};
        if (i.mn == "push" || i.mn == "pop") {
            frame.erase("sp");
            frame.erase("esp");
        }
        for (const std::string& nm : names)
            if (frame.count(nm)) return false;   // (a frame, or its caller's: not this)
        if (i.mn == "push") {
            pushed.push_back(i.op_str);
            continue;
        }
        if (i.mn == "pop") {
            if (pushed.empty()) return false;
            const std::string top = pushed.back();
            pushed.pop_back();
            if (top != i.op_str) return false;
            const std::string_view kp = kept(i.op_str);
            if (!kp.empty()) changed.erase(kp);
            continue;
        }
        for (std::uint16_t r : i.regs_write) {
            const std::string_view kp = kept(register_name16(r));
            if (!kp.empty()) changed.insert(kp);
        }
    }
    return false;
}

// The `places` a call to which is followed, before anything sets it, by a read of AX (`or ax, ax`, `mov [x], ax`,
// `push ax`): what it leaves there is a result its caller uses.
std::set<SegOff> callers_read_ax(const NeDescription& d, const std::set<SegOff>& places) {
    std::set<SegOff> out;
    for (const auto& [seg, image] : d.images) {
        if (!d.code.empty() && !d.code.contains(seg)) continue;
        const std::vector<Insn> ins = segment_code(d, seg, true);
        for (std::size_t k = 0; k + 1 < ins.size(); ++k) {
            const Insn& i = ins[k];
            if (!is_direct_call(i)) continue;
            const std::optional<SegOff> target = direct_call_target(i, seg);
            if (!target) continue;
            if (!places.contains(*target) || out.contains(*target)) continue;
            for (std::size_t q = k + 1; q < std::min(ins.size(), k + 8); ++q) {
                const Insn& s = ins[q];
                if (s.in_group(kGroupJump) || s.in_group(kGroupCall) || s.in_group(kGroupRet) || eq_any(s.mn, {"int", "iret", "leave"})) break;
                const std::vector<std::string> ops = split_strip_commas(s.op_str);
                if ((s.mn == "xor" || s.mn == "sub") && ops.size() == 2 && ops[0] == ops[1]) {
                    if (eq_any(ops[0], {"ax", "al", "ah", "eax"})) break;   // (cleared: written, not read)
                    continue;
                }
                if (!s.regs_ok) break;
                if (hits_ax(s.regs_read)) {
                    out.insert(*target);
                    break;
                }
                if (hits_ax(s.regs_write)) break;
            }
        }
    }
    return out;
}

// The functions a call to which is followed, before anything else could set it, by a read of DX -- the callee returns four
// bytes, DX:AX, whatever its own instructions let one tell: a compiler reads DX after a call only for a long or a far pointer
// it returned (SETUPX's 4:6C9C: `lcall SUREGCREATEKEY / or dx, ax`, the key's LONG result, read as an int and a DX nothing in
// the C had set). `edges`, given, has (caller, callee) added for each call whose AX and DX go back to the caller's own caller
// as they are (nothing writes either before the return, a jump to it followed): if the caller returns four bytes, so does
// the callee (SUREGQUERYVALUEEX hands back sub_31_002A's). `imports`, given, has the imports read so added, by symbol: one the SDK has no
// declaration of was taken to return a word, and USER's 11:0A50 lost the upper half of KERNEL.354's (GetAppCompatFlags: `test dx, 800h`).
std::set<SegOff> callers_read_dx(const NeDescription& d, std::vector<std::pair<SegOff, SegOff>>* edges, std::set<std::string>* imports) {
    std::set<SegOff> out;
    std::map<std::int64_t, std::vector<std::int64_t>> starts;   // segment -> sorted function offsets
    for (const auto& [va, name] : d.names) {
        const SegOff w = where(va);
        starts[w.seg].push_back(w.off);
    }
    for (auto& [seg, offs] : starts) std::sort(offs.begin(), offs.end());
    // does a function set DX, and never put it away first? What its caller had there is gone then. A call of Windows sets it as well: PIFMGR's 2:0350 finds a
    // name in what GetDOSEnvironment gives and returns with its segment in DX, read after a division, and its C gave the offset alone.
    // (of a segment's instructions only what they do to DX is kept, in order: every segment's instructions at once were 60 MB of USER's memory)
    enum : unsigned { kPushed = 1, kPopped = 2, kAllPopped = 4, kSet = 8 };
    struct DxUse {
        std::int64_t address;
        unsigned what;
    };
    std::map<std::int64_t, std::vector<DxUse>> dx_uses;
    const auto note_dx = [&](std::int64_t seg, const std::vector<Insn>& ins) -> const std::vector<DxUse>& {
        const auto [body, unread] = dx_uses.try_emplace(seg);
        if (!unread) return body->second;
        for (const Insn& i : ins) {
            const bool dx = eq_any(i.op_str, {"dx", "edx"});
            unsigned what = 0;
            if (i.mn == "push" && dx) what |= kPushed;
            if (i.mn == "pop" && dx) what |= kPopped;
            if (eq_any(i.mn, {"popa", "popaw", "popal", "popad"})) what |= kAllPopped;
            if (import_called(d, i) != nullptr || (i.regs_ok && hits_dx(i.regs_write) && !i.in_group(kGroupCall))) what |= kSet;
            if (what != 0) body->second.push_back({i.address, what});
        }
        return body->second;
    };
    const auto dx_of = [&](std::int64_t seg) -> const std::vector<DxUse>& {
        const auto known_uses = dx_uses.find(seg);
        return known_uses != dx_uses.end() ? known_uses->second : note_dx(seg, segment_code(d, seg, true));
    };
    std::map<SegOff, bool> known;
    const auto loses_dx = [&](const SegOff& f) {
        const auto [place, fresh] = known.try_emplace(f, false);
        if (!fresh || !d.images.contains(f.seg) || !starts.contains(f.seg)) return place->second;
        const auto& st = starts[f.seg];
        const auto next = std::upper_bound(st.begin(), st.end(), static_cast<std::int64_t>(f.off));
        const std::int64_t end = next == st.end() ? 0x10000 : *next;
        bool put_away = false;   // (pushed alone it is an argument)
        for (const DxUse& i : dx_of(f.seg)) {
            if (i.address < f.off || i.address >= end) continue;
            put_away = put_away || (i.what & kPushed) != 0;
            if ((i.what & kAllPopped) != 0 || (put_away && (i.what & kPopped) != 0)) return place->second = false;
            if ((i.what & kSet) != 0) place->second = true;
        }
        return place->second;
    };
    for (const auto& [seg, image] : d.images) {
        if (!d.code.empty() && !d.code.contains(seg)) continue;   // (a data segment: no calls in it)
        const std::vector<Insn> ins = segment_code(d, seg, true);
        (void)note_dx(seg, ins);
        std::unordered_map<std::int64_t, std::size_t> at;
        for (std::size_t q = 0; q < ins.size(); ++q) at[ins[q].address] = q;
        for (std::size_t k = 0; k + 1 < ins.size(); ++k) {
            const Insn& i = ins[k];
            if (edges && (i.mn == "call" || i.mn == "lcall") && starts.count(seg)) {
                const auto& st = starts[seg];
                const auto ub = std::upper_bound(st.begin(), st.end(), i.address);
                const std::optional<std::int64_t> own = ub != st.begin() ? std::optional<std::int64_t>(*(ub - 1)) : std::nullopt;
                std::size_t n = k + 1;
                int hops = 0;
                bool through = false;
                while (own && n < ins.size() && hops < 12) {
                    const Insn& q = ins[n];
                    if (q.mn == "ret" || q.mn == "retf") {
                        through = true;
                        break;
                    }
                    if (q.mn == "jmp" && names_place(q.op_str) && at.count(number_of(q.op_str).value_or(-1))) {
                        n = at[number_of(q.op_str).value_or(-1)];
                        ++hops;
                        continue;
                    }
                    if (q.in_group(kGroupJump) || q.in_group(kGroupCall)) break;
                    if (!q.regs_ok) break;
                    if (hits_ax(q.regs_write) || hits_dx(q.regs_write)) break;
                    ++n;
                    ++hops;
                }
                if (through) {
                    std::optional<SegOff> tgt;
                    if (i.mn == "call" && names_place(i.op_str) && !contains(i.op_str, ","))
                        tgt = SegOff{static_cast<std::uint32_t>(seg), static_cast<std::uint32_t>(number_of(i.op_str).value_or(0) & 0xFFFF)};
                    else if (i.mn == "lcall" && contains(i.op_str, ",") && names_place(i.op_str)) tgt = direct_call_target(i, seg);
                    if (tgt) edges->push_back({SegOff{static_cast<std::uint32_t>(seg), static_cast<std::uint32_t>(*own)}, *tgt});
                }
            }
            const std::string* import = imports ? import_called(d, i) : nullptr;
            if (!import && !is_direct_call(i)) continue;
            const std::optional<SegOff> target = import ? std::nullopt : direct_call_target(i, seg);
            if (!import && !target) continue;
            // (not when the caller set DX itself just before: what it reads may be its own, kept -- KEYBOARD's 9:0367 saves AX
            // and BX and leaves DX alone -- nor for a _fastcall callee, whose DX may be its argument)
            bool set_before = false;
            for (std::size_t q = k >= 6 ? k - 6 : 0; q < k; ++q)
                if (ins[q].regs_ok && hits_dx(ins[q].regs_write)) set_before = true;
            // (one that sets DX itself left nothing of the caller's: USER's 6:598A, a window found by its thread, called `push dx / push ax / push di / call`
            // and read `mov si, dx / shl esi, 10h`: described as a word, its C lost the pointer's upper half)
            if (set_before && (import || !loses_dx(*target))) continue;
            // (but one that sets it as well: USER's 8:29A0 takes a long in DX:AX and gives a pointer back in them)
            if (target && d.segment_bytes.contains(target->seg) && register_arguments(d.loaded(target->seg), target->off) && !loses_dx(*target)) continue;
            // (both ways of a conditional jump: POWER's 1:0108 calls the APM driver, `cmp ax, 400h / jz`, and reads DX where the jump lands)
            std::vector<std::size_t> ways{k + 1};
            std::set<std::size_t> gone;
            for (std::size_t way = 0; way < ways.size() && way < 4; ++way)
            for (std::size_t q = ways[way], last = std::min(ins.size(), q + 7); q < last; ++q) {
                if (!gone.insert(q).second) break;
                const Insn& s = ins[q];
                // (under dx_unspecified a conditional jump is gone through, on the way that falls on: GDI's 1:5FC1 `call 1268 / cmp / je / les / mov
                // es:[bx], ax / mov es:[bx+2], dx` reads the DX on one way only)
                const bool conditional = d.policy.dx_unspecified && s.in_group(kGroupJump) && s.mn != "jmp" && s.mn != "ljmp" && s.mn.starts_with('j');
                if (conditional && s.imm_first())
                    if (const auto landing = at.find(s.first_imm() & 0xFFFF); landing != at.end()) ways.push_back(landing->second);
                if ((s.in_group(kGroupJump) && !conditional) || s.in_group(kGroupCall) || s.in_group(kGroupRet) || eq_any(s.mn, {"int", "iret", "leave"})) break;
                if (!s.regs_ok) break;
                if ((s.mn == "xor" || s.mn == "sub") && s.op_str == "dx, dx") break;   // (cleared: written, not read)
                if (hits_dx(s.regs_read)) {
                    if (import) imports->insert(*import);
                    else out.insert(*target);
                    break;
                }
                if (hits_dx(s.regs_write)) break;
            }
        }
    }
    return out;
}

// ---- DxReturns ----------------------------------------------------------------------------------------------------------
struct DxReturns::Impl {
    struct Func {
        std::vector<Insn> ins;
        std::unordered_map<std::int64_t, std::size_t> at;
        std::unordered_map<std::int64_t, std::vector<std::int64_t>> into;   // lookup only
        std::int64_t end = 0;
        bool saves_dx = false, saves_ax = false;
    };
    const NeDescription* d = nullptr;
    std::map<std::int64_t, std::vector<std::int64_t>> starts;   // segment -> sorted function offsets
    std::map<SegOff, std::shared_ptr<Func>> code;                // null: no image
};

DxReturns::DxReturns(const NeDescription& d) : impl_(std::make_unique<Impl>()) {
    impl_->d = &d;
    for (const auto& [va, name] : d.names) {
        const SegOff w = where(va);
        impl_->starts[w.seg].push_back(w.off);
    }
    for (auto& [seg, offs] : impl_->starts) std::sort(offs.begin(), offs.end());
}
DxReturns::~DxReturns() = default;

namespace {

// Does it push AX as it was given -- before anything sets AX, on the way in from its start? (Not `push ebx / pop ax / pop
// dx`, KRNL386's 2:4C91 handing back a LONG made in EBX.)
bool saves_ax_of(const std::vector<Insn>& ins) {
    for (const Insn& i : ins) {
        if (i.mn == "push" && i.op_str == "ax") return true;
        if (i.in_group(kGroupJump) || i.in_group(kGroupCall) || i.in_group(kGroupRet)) return false;
        if (!i.regs_ok || hits_ax(i.regs_write)) return false;
    }
    return false;
}

// Is AX, on some way to a return, last set by a `pop ax` -- the caller's own AX given back? Then nothing comes back in DX:AX
// either, whatever a call before it did to DX: KEYBOARD's 9:0367 saves AX and BX, calls the keyboard VxD's entry through [20h]
// (a pointer, taken as handing back its DX) and returns them as they were; its callers read their own DX.
bool gives_back_ax(const DxReturns::Impl::Func& f, const std::vector<const Insn*>& ends) {
    std::vector<std::int64_t> work;
    std::set<std::int64_t> seen;
    const auto into_of = [&](std::int64_t a) -> std::vector<std::int64_t> {
        const auto it = f.into.find(a);
        return it == f.into.end() ? std::vector<std::int64_t>() : it->second;
    };
    for (const Insn* r : ends)
        for (std::int64_t x : into_of(r->address)) work.push_back(x);
    while (!work.empty()) {
        const std::int64_t a = work.back();
        work.pop_back();
        if (seen.count(a) || !f.at.count(a)) continue;
        seen.insert(a);
        const Insn& p = f.ins[f.at.at(a)];
        if (p.mn == "pop" && p.op_str == "ax") return true;
        if (p.in_group(kGroupCall) || p.mn == "int" || p.mn == "into") continue;   // (AX from a call: not the caller's)
        if (!p.regs_ok || hits_ax(p.regs_write)) continue;
        for (std::int64_t x : into_of(a)) work.push_back(x);
    }
    return false;
}

}  // namespace

bool DxReturns::every_way(const SegOff& place, const std::set<SegOff>& four, bool any_way) {
    const NeDescription& d = *impl_->d;
    std::shared_ptr<Impl::Func> f;
    const auto cached = impl_->code.find(place);
    if (cached != impl_->code.end()) {
        f = cached->second;
    } else {
        const std::int64_t sg = place.seg, off = place.off;
        if (d.images.contains(sg)) {
            const Code16& img = d.relocated(sg);
            std::vector<std::int64_t> later;
            if (const auto st = impl_->starts.find(sg); st != impl_->starts.end())
                for (std::int64_t o : st->second)
                    if (o > off) later.push_back(o);
            std::int64_t end = !later.empty() ? later[0] : img.size();
            std::vector<Insn> ins = function_code(img, off, end, true);
            // (one that runs on into the next function's start, with no return or jump of its own at the end, is that code
            // too: SETUPX's 3:8246 is cut by a start found inside one of its instructions, 3:8259)
            for (int n = 0; n < 4; ++n) {
                if (ins.empty() || ends_flow(ins.back().mn) || end - ins.back().end() >= 16 || end >= img.size()) break;
                std::erase_if(later, [&](std::int64_t o) { return o <= end; });
                end = !later.empty() ? later[0] : img.size();
                ins = function_code(img, off, end, true);
            }
            // (a jump out of its range into the middle of other code in the segment -- GDI's 1:1268, a body shared by several entries, jumps to
            // 1:52D6 and 1:5281, which set DX and return: that code is its ways too, to the end of the function it lies in)
            if (const auto st = impl_->starts.find(sg); d.policy.dx_shared_bodies && st != impl_->starts.end()) {
                std::set<std::int64_t> taken;
                for (std::size_t n = 0; n < ins.size() && taken.size() < 8; ++n) {
                    const Insn& j = ins[n];
                    if (!(j.mn == "jmp" && j.imm_first())) continue;
                    const std::int64_t target = j.first_imm() & 0xFFFF;
                    if (target >= off && target < end) continue;
                    if (std::any_of(ins.begin(), ins.end(), [&](const Insn& x) { return x.address == target; })) continue;
                    if (!taken.insert(target).second) continue;
                    std::int64_t stop = img.size();
                    for (std::int64_t o : st->second)
                        if (o > target) {
                            stop = o;
                            break;
                        }
                    for (const Insn& x : img.decode(target, stop, true)) ins.push_back(x);
                }
            }
            jumps_back_as_returns(ins);
            f = std::make_shared<Impl::Func>();
            for (std::size_t k = 0; k < ins.size(); ++k) f->at[ins[k].address] = k;
            // (a switch's table inside it, `jmp word ptr cs:[bx + 029Dh]`, is words, not code: decoded, its bytes ran on into the return after
            // it -- WRITE's sub_70_01B1, whose every way sets DX:AX, "reached its return from what is not seen" through its table and was
            // two-byte, and each caller rebuilt the high word from the DX it had before. The table is data up to where a jump lands)
            std::set<std::int64_t> landed;
            for (const Insn& i : ins)
                if (i.in_group(kGroupJump) && i.imm_first() && i.mn != "ljmp") landed.insert(i.first_imm() & 0xFFFF);
            std::vector<std::pair<std::int64_t, std::int64_t>> tables;
            for (const Insn& i : ins) {
                if (i.mn != "jmp") continue;
                const std::int64_t t = switch_table(i.op_str).value_or(-1);
                if (t <= i.address || t >= end) continue;
                const auto next = landed.upper_bound(t);
                tables.emplace_back(t, next == landed.end() ? end : *next);
            }
            const auto in_table = [&](std::int64_t a) {
                return std::any_of(tables.begin(), tables.end(), [&](const auto& r) { return r.first <= a && a < r.second; });
            };
            for (std::size_t k = 0; k < ins.size(); ++k) {
                const Insn& i = ins[k];
                if (in_table(i.address)) continue;
                if (k + 1 < ins.size() && !ends_flow(i.mn)) f->into[ins[k + 1].address].push_back(i.address);
                if (i.in_group(kGroupJump) && i.imm_first() && i.mn != "ljmp") f->into[i.first_imm() & 0xFFFF].push_back(i.address);
            }
            f->end = end;
            f->saves_dx = std::any_of(ins.begin(), ins.end(), [](const Insn& i) { return i.mn == "push" && i.op_str == "dx"; });
            f->saves_ax = saves_ax_of(ins);
            f->ins = std::move(ins);
        }
        impl_->code[place] = f;
    }
    if (!f) return false;
    const std::vector<Insn>& ins = f->ins;
    const std::int64_t sg = place.seg, off = place.off;
    const std::int64_t end = f->end;
    const auto into_of = [&](std::int64_t a) -> std::vector<std::int64_t> {
        const auto it = f->into.find(a);
        return it == f->into.end() ? std::vector<std::int64_t>() : it->second;
    };
    // (a direct call's or jump's target in the module, Out for an import, None for one through a register or memory)
    enum class Kind { None, Out, Place };
    struct Target {
        Kind kind = Kind::None;
        SegOff place{0, 0};
    };
    const auto target_of = [&](const Insn& i) -> Target {
        Target t;
        if (!i.imm_first()) return t;
        if (i.mn == "lcall" || i.mn == "ljmp") {
            const std::vector<std::string_view> parts = text::split(i.op_str, contains(i.op_str, ":") ? std::string_view(":") : std::string_view(", "));
            const std::int64_t s = number_of(parts.at(0)).value_or(0), o = number_of(parts.at(1)).value_or(0);
            if (s >= kExternSelector) {
                t.kind = Kind::Out;
            } else {
                t.kind = Kind::Place;
                t.place = where((s << 16) | o);
            }
            return t;
        }
        t.kind = Kind::Place;
        t.place = SegOff{static_cast<std::uint32_t>(sg), static_cast<std::uint32_t>(i.first_imm() & 0xFFFF)};
        return t;
    };
    // (a call, or a jump on: its callee's DX -- an import's, or one through a pointer: SETUPX's 28:111C `call far es:[bx+4]`)
    const auto handed_on = [&](const Insn& i) {
        const Target t = target_of(i);
        return t.kind == Kind::Out || t.kind == Kind::None || four.contains(t.place);
    };
    // (a call to a near function of this segment whose short body never writes DX, makes no call and has no way out but a return)
    const auto keeps_dx = [&](const Insn& i) {
        const Target t = target_of(i);
        if (!d.policy.dx_shared_bodies || i.mn != "call" || t.kind != Kind::Place || t.place.seg != sg || !d.images.contains(sg)) return false;
        const auto st = impl_->starts.find(sg);
        if (st == impl_->starts.end()) return false;
        const Code16& img = d.relocated(sg);
        std::int64_t stop = img.size();
        for (std::int64_t o : st->second)
            if (o > t.place.off) {
                stop = o;
                break;
            }
        const std::vector<Insn> body = img.decode(t.place.off, std::min<std::int64_t>(stop, t.place.off + 96), true);
        if (body.empty()) return false;
        bool returns = false;
        for (const Insn& x : body) {
            if (!x.regs_ok || hits_dx(x.regs_write) || x.in_group(kGroupCall) || x.mn == "int" || x.mn == "into" || x.mn == "lcall" || x.mn == "ljmp") return false;
            if (x.in_group(kGroupJump) && !x.imm_first()) return false;
            if (x.mn == "ret") {
                returns = true;
                break;
            }
            if (x.mn == "retf") return false;
        }
        return returns;
    };
    // (the instructions reached from its start -- what lies past a jump on, a jump to an import (GETTICKCOUNT: `jmp far
    // KERNEL`), is not its; through a jump table everything may be)
    std::set<std::int64_t> reach;
    std::vector<std::int64_t> todo{off};
    while (!todo.empty()) {
        const std::int64_t a = todo.back();
        todo.pop_back();
        if (reach.count(a) || !f->at.count(a)) continue;
        reach.insert(a);
        const Insn& i = ins[f->at.at(a)];
        if (i.in_group(kGroupJump) && i.imm_first() && i.mn != "ljmp") {
            todo.push_back(i.first_imm() & 0xFFFF);
        } else if (i.in_group(kGroupJump) && i.mn == "jmp") {
            reach.clear();   // (a jump through a table or register)
            for (const auto& [a2, k] : f->at) reach.insert(a2);
            break;
        }
        if (!ends_flow(i.mn)) todo.push_back(i.end());
    }
    std::vector<const Insn*> ends;
    for (std::size_t k = 0; k < ins.size(); ++k) {
        const Insn& i = ins[k];
        if ((i.mn == "ret" || i.mn == "retf") && reach.count(i.address) && !jump_by_return(ins, k))   // (a jump through a pointer: its callee's DX)
            ends.push_back(&i);
    }
    bool jumped_on = false;
    for (const Insn& i : ins) {   // (a jump on to another function: its result)
        if (!reach.count(i.address)) continue;
        if (i.mn == "jmp" || i.mn == "ljmp") {
            const Target t = target_of(i);
            // (through a far pointer, `jmp far [60h]`, POWER's way into the APM driver: what is there returns for it, DX as it leaves it)
            if (i.mn == "ljmp" && t.kind == Kind::None) jumped_on = true;
            if (t.kind == Kind::Out || (t.kind == Kind::Place && t.place != place && !(t.place.seg == sg && off <= t.place.off && t.place.off < end) &&
                                        !(t.place.seg == sg && f->at.count(t.place.off)))) {
                if (!handed_on(i)) return false;
                jumped_on = true;
            }
        }
    }
    if (ends.empty() && !jumped_on) return false;
    if (f->saves_ax && gives_back_ax(*f, ends)) return false;   // (no result at all: AX as it came)
    // work items: an address, or "not seen" (nullopt)
    const auto preds_of = [&](const Insn* r, std::vector<std::optional<std::int64_t>>& work) {
        const std::vector<std::int64_t> in = into_of(r->address);
        if (in.empty()) work.push_back(std::nullopt);
        else for (std::int64_t x : in) work.push_back(x);
    };
    // (does DX come back set -- by its own instructions or a callee's -- on every way from the returns in `work`)
    const auto sets_dx = [&](std::vector<std::optional<std::int64_t>> work) {
        std::set<std::int64_t> seen;
        while (!work.empty()) {
            const std::optional<std::int64_t> w = work.back();
            work.pop_back();
            if (!w || !f->at.count(*w)) return false;   // (reached from what is not seen: DX unknown)
            const std::int64_t a = *w;
            if (seen.count(a)) continue;
            seen.insert(a);
            const Insn& p = ins[f->at.at(a)];
            bool transparent = false;
            if (p.in_group(kGroupCall)) {
                if (handed_on(p)) continue;
                // (a near callee that never writes DX -- GDI's 1:522D, `mov bx, ..; sub bx, ..` -- hands DX back as it was before the call)
                if (!keeps_dx(p)) return false;   // (a two-byte callee: DX as it was)
                transparent = true;
            }
            if (!transparent) {
                if (p.mn == "int" || p.mn == "into") continue;
                if (!p.regs_ok) return false;
                if (hits_dx(p.regs_write)) {
                    if (p.mn == "pop" && f->saves_dx) return false;   // (DX given back as it came)
                    continue;
                }
            }
            if (a == off) return false;   // (DX as the caller had it)
            const std::vector<std::int64_t> in = into_of(a);
            if (in.empty()) work.push_back(std::nullopt);
            else for (std::int64_t x : in) work.push_back(x);
        }
        return true;
    };
    if (any_way) {   // (some way of its own sets DX: the others leave it unspecified, which no caller reads)
        for (const Insn* r : ends) {
            std::vector<std::optional<std::int64_t>> one;
            preds_of(r, one);
            if (sets_dx(std::move(one))) return true;
        }
        return jumped_on;
    }
    std::vector<std::optional<std::int64_t>> work;
    for (const Insn* r : ends) preds_of(r, work);
    return sets_dx(std::move(work));
}

// An entry to 32-bit code, one of a table: `mov cx, n / jmp A`, at A a short jump over thirty bytes of int 3 to where the thunk compiler's code is patched
// in when first run. What the 32-bit function returns comes back in DX:AX.
bool flat_thunk_entry(ByteView code, std::int64_t off) {
    const auto n = static_cast<std::int64_t>(code.size());
    const auto u8 = [&](std::int64_t p) { return code[static_cast<std::size_t>(p)]; };
    if (off < 0 || off + 5 > n || u8(off) != 0xB9) return false;   // mov cx, n
    std::int64_t a;
    if (u8(off + 3) == 0xEB) a = off + 5 + static_cast<std::int8_t>(u8(off + 4));
    else if (u8(off + 3) == 0xE9 && off + 6 <= n) a = off + 6 + static_cast<std::int16_t>(u8(off + 4) | (u8(off + 5) << 8));
    else return false;
    if (a < 0 || a + 0x20 > n || u8(a) != 0xEB || u8(a + 1) != 0x1E) return false;
    for (std::int64_t p = a + 2; p < a + 0x20; ++p)
        if (u8(p) != 0xCC) return false;
    return true;
}

// {address: bytes it returns} for every function described: its own (result_bytes), or for one that passes on a callee's
// result, the callee's -- four bytes passed on are four bytes (a near callee in its segment; any other call counts as two).
std::map<Va, std::int64_t> results(const NeDescription& d) {
    std::vector<std::int64_t> segorder;
    std::map<std::int64_t, std::vector<std::int64_t>> by_seg;
    for (const auto& [va, name] : d.names) {
        const SegOff w = where(va);
        if (!by_seg.count(w.seg)) segorder.push_back(w.seg);
        by_seg[w.seg].push_back(w.off);
    }
    std::vector<SegOff> order;
    std::map<SegOff, std::int64_t> own, voided;
    std::map<SegOff, std::vector<PassOn>> passes;
    for (const std::int64_t sg : segorder) {
        const Code16& code = d.loaded(sg);
        std::vector<std::int64_t>& offs = by_seg[sg];
        std::sort(offs.begin(), offs.end());
        for (std::size_t k = 0; k < offs.size(); ++k) {
            const std::int64_t off = offs[k];
            std::vector<PassOn> p;
            std::vector<std::int64_t> v;
            const SegOff key{static_cast<std::uint32_t>(sg), static_cast<std::uint32_t>(off)};
            if (!own.count(key)) order.push_back(key);
            own[key] = result_bytes(code, off, k + 1 < offs.size() ? offs[k + 1] : code.size(), &p, &v);
            passes[key] = std::move(p);
            if (!v.empty()) voided[key] = v[0];
        }
    }
    if (!voided.empty() && !d.images.empty()) {
        // (one with a way that sets no AX, whose result a caller reads all the same: a result)
        std::set<SegOff> vs;
        for (const auto& [place, bytes] : voided) vs.insert(place);
        for (const SegOff& place : callers_read_ax(d, vs)) own[place] = voided[place];
    }
    std::map<SegOff, std::int64_t> size = own;
    // (A far callee's four bytes passed on are found below, by what the callers read and every way to a return. Taken here, by one way alone, SYSDETMG's 5:002E
    // was four bytes for the `lcall DMSINP` it ends in, and its other way sets AL and leaves DX as it was)
    for (int round = 0; round < 8; ++round) {   // (wrappers of wrappers)
        bool changed = false;
        for (const SegOff& place : order) {
            for (const PassOn& t : passes[place]) {
                std::int64_t got;
                if (t.kind == PassOn::Kind::Into) {   // the function it runs on in
                    std::optional<std::int64_t> inside;
                    for (std::int64_t o : by_seg[place.seg])
                        if (o <= t.offset && (!inside || o > *inside)) inside = o;
                    got = 0;
                    if (inside) {
                        const auto it = size.find({place.seg, static_cast<std::uint32_t>(*inside)});
                        if (it != size.end()) got = it->second;
                    }
                    if (!got) continue;
                } else {
                    if (t.kind == PassOn::Kind::Near) {
                        const auto it = size.find({place.seg, static_cast<std::uint32_t>(t.offset)});
                        got = it == size.end() ? 0 : it->second;
                    } else {
                        got = 2;
                    }
                    got = got ? got : 2;
                }
                if (got > size[place]) {
                    size[place] = got;
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }
    // (off unless the policy says so until Windows 95 Setup has been booted with it. With it on, USER's C once stopped
    // Setup -- "not enough memory to run Setup". That is now thought not a wrong result but what the C it lets USER have did
    // to fixed segment 1: grown past the original's, the low memory Setup needs for its program was gone. the build now
    // keeps a fixed code segment at the original's size; the milestone boot, with the rule on and off, is to confirm it.
    // Narrowed meanwhile to a callee that hands back a DX of its own on every way -- see DxReturns)
    if (d.policy.caller_results && !d.images.empty()) {
        std::vector<std::pair<SegOff, SegOff>> edges;
        std::set<SegOff> read, handed;
        for (const SegOff& p : callers_read_dx(d, &edges)) {
            const auto it = size.find(p);
            if (it != size.end() && it->second < 4) read.insert(p);   // (what the callers read after it)
        }
        // (and what those of other modules may: an export the SDK declares so. SETUPX's SURegSaveKey hands on the DWORD of KERNEL's RegSaveKey, and as two bytes
        // whoever compared it with 0 had something else in its high word)
        for (const SegOff& p : d.declared_long) {
            const auto it = size.find(p);
            if (it != size.end() && it->second == 2) read.insert(p);
        }
        for (const auto& e : edges) {
            const auto it = size.find(e.second);
            if (it != size.end() && it->second < 4) handed.insert(e.second);
        }
        DxReturns own_dx(d);
        const auto gives_dx = [&](const SegOff& p, const std::set<SegOff>& four) {
            return own_dx.every_way(p, four, d.policy.dx_unspecified) || (d.images.contains(p.seg) && flat_thunk_entry(d.loaded(p.seg).bytes(), p.off));
        };
        // (all taken as four-byte, then each that does not hand back a DX of its own under that dropped, until none is left to
        // drop: a wrapper's DX is its callee's, and the callee is four-byte only through the wrapper's callers -- USER's
        // 25:107F `call 1:1292 / leave / ret 8`, 1292 handing back GDI's GetTextExtent)
        std::set<SegOff> base;
        for (const auto& [place, bytes] : size)
            if (bytes >= 4) base.insert(place);
        std::set<SegOff> made = read;
        made.insert(handed.begin(), handed.end());
        for (std::size_t round = 0; round < made.size() + 1; ++round) {
            std::set<SegOff> four = base;
            four.insert(made.begin(), made.end());
            std::set<SegOff> keep;
            for (const SegOff& p : read)
                if (gives_dx(p, four)) keep.insert(p);
            for (const auto& [caller, callee] : edges)
                if (four.count(caller) && handed.count(callee) && gives_dx(callee, four)) keep.insert(callee);
            std::set<SegOff> kept;
            for (const SegOff& x : keep)
                if (made.count(x)) kept.insert(x);
            if (kept == made) break;
            made = std::move(kept);
        }
        for (const SegOff& p : made) size[p] = 4;
    }
    std::map<Va, std::int64_t> out;
    for (const auto& [va, name] : d.names) {
        const auto it = size.find(where(va));
        out[va] = it == size.end() ? 0 : it->second;
    }
    return out;
}

// Those that set AL alone, then those that hand such a one's on. After `unread_dx`: a function first taken for a long can be one of them.
std::set<Va> byte_results(const NeDescription& d) {
    std::map<SegOff, std::pair<std::int64_t, std::int64_t>> words;   // place -> (start, end)
    std::map<std::uint32_t, std::vector<std::uint32_t>> starts;
    for (const auto& [va, name] : d.names) starts[where(va).seg].push_back(where(va).off);
    for (auto& [seg, offs] : starts) {
        if (!d.images.contains(seg)) continue;
        std::sort(offs.begin(), offs.end());
        for (std::size_t k = 0; k < offs.size(); ++k) {
            const auto got = d.results.find(address(seg, offs[k]));
            if (got != d.results.end() && got->second == 2)
                words[{seg, offs[k]}] = {offs[k], k + 1 < offs.size() ? static_cast<std::int64_t>(offs[k + 1]) : static_cast<std::int64_t>(d.loaded(seg).size())};
        }
    }
    std::set<Va> bytes;
    for (std::size_t before = 0;; ) {
        before = bytes.size();
        for (auto it = words.begin(); it != words.end();) {
            const auto [place, span] = *it;
            const auto byte_callee = [&, seg = place.seg](const PassOn& t) {
                if (t.kind == PassOn::Kind::Near) return bytes.contains(address(seg, t.offset));
                if (t.kind != PassOn::Kind::Far) return false;
                const std::optional<Va> to = far_call_goes(d.relocated(seg).one(t.offset));
                return to && bytes.contains(*to);
            };
            if (returns_byte(d.loaded(place.seg), span.first, span.second, byte_callee)) {
                bytes.insert(address(place.seg, place.off));
                it = words.erase(it);
            } else ++it;
        }
        if (bytes.size() == before) break;
    }
    return bytes;
}

// (What such a function leaves in DX is a callee's leftover, or a pointer tested for zero, `or dx, ax`: NETDI's 51:0000 writes a line to a log and returns
// nothing. Its C, declared to return a long, made one up of what it had, and was not the original's.)
std::set<SegOff> unread_dx(const NeDescription& d, const std::set<SegOff>& exported, const std::map<SegOff, SegOff>& fixed) {
    std::map<std::int64_t, std::vector<std::int64_t>> starts;
    std::map<SegOff, std::int64_t> size;
    for (const auto& [va, name] : d.names) {
        const SegOff w = where(va);
        starts[w.seg].push_back(w.off);
        const auto r = d.results.find(va);
        size[w] = r == d.results.end() ? 4 : r->second;
    }
    for (auto& [seg, offs] : starts) std::sort(offs.begin(), offs.end());
    std::set<SegOff> left;   // four bytes, as far as is known unread
    for (const auto& [place, bytes] : size)
        if (bytes == 4 && !exported.contains(place)) left.insert(place);
    if (left.empty()) return left;
    const auto owner = [&](std::int64_t seg, std::int64_t off) -> std::optional<SegOff> {
        const auto it = starts.find(seg);
        if (it == starts.end()) return std::nullopt;
        const auto ub = std::upper_bound(it->second.begin(), it->second.end(), off);
        if (ub == it->second.begin()) return std::nullopt;
        return SegOff{static_cast<std::uint32_t>(seg), static_cast<std::uint32_t>(*(ub - 1))};
    };
    std::set<SegOff> called, called_at;                 // reached by a direct call; the fix-ups that are such calls' operands
    std::map<SegOff, std::set<SegOff>> handed_on;       // {callee: the functions that return with its DX still there}
    // Every number in the code that is no call's or jump's: with its own segment, where a near function's address would be; and with each segment
    // written beside it, as a far function's is. (By the number alone, one at offset 0 was never unread: NETDI's 51:0000 and 4:0000)
    std::set<SegOff> near_numbers, far_numbers;
    for (const auto& [seg, image] : d.images) {
        if (!d.code.empty() && !d.code.contains(seg)) continue;
        const std::vector<Insn> ins = segment_code(d, seg, true);
        std::unordered_map<std::int64_t, std::size_t> at;
        for (std::size_t q = 0; q < ins.size(); ++q) at[ins[q].address] = q;
        const auto here = [&](std::int64_t off) { return SegOff{static_cast<std::uint32_t>(seg), static_cast<std::uint32_t>(off)}; };
        // Is DX read on some way on from `from` before it is set?
        const auto read_from = [&](std::int64_t from, const SegOff& callee) {
            std::set<std::int64_t> seen;
            std::vector<std::int64_t> work{from};
            while (!work.empty()) {
                const std::int64_t a = work.back();
                work.pop_back();
                if (!seen.insert(a).second) continue;
                const auto it = at.find(a);
                if (it == at.end() || seen.size() > 400) return true;
                const Insn& i = ins[it->second];
                if (i.mn == "ret" || i.mn == "retf") {
                    const std::optional<SegOff> own = owner(seg, a);
                    if (!own) return true;
                    handed_on[callee].insert(*own);
                    continue;
                }
                if (!i.regs_ok || i.in_group(kGroupInt) || eq_any(i.mn, {"int", "into", "iret", "pusha", "pushaw", "pushal"})) return true;
                const std::vector<std::string> ops = split_strip_commas(i.op_str);
                if (eq_any(i.mn, {"xor", "sub"}) && ops.size() == 2 && ops[0] == ops[1] && eq_any(ops[0], {"dx", "edx"})) continue;
                if (hits_dx(i.regs_read)) return true;
                if (i.in_group(kGroupCall)) {   // (a callee keeps no DX; one that takes an argument there reads it)
                    const std::optional<SegOff> to = is_direct_call(i) ? direct_call_target(i, seg) : std::nullopt;
                    if (to && d.segment_bytes.contains(to->seg) && register_arguments(d.loaded(to->seg), to->off)) return true;
                    continue;
                }
                bool whole = false;
                for (const std::uint16_t r : i.regs_write) whole = whole || eq_any(register_name16(r), {"dx", "edx"});
                if (whole) continue;
                if (i.in_group(kGroupJump) || i.mn.starts_with("loop")) {
                    if (!i.imm_first() || i.mn == "ljmp") return true;
                    work.push_back(i.first_imm() & 0xFFFF);
                    if (i.mn == "jmp") continue;
                }
                work.push_back(i.end());
            }
            return false;
        };
        // The code segments an instruction names: its own (`push cs`, unless that is a far call's to its own segment), or one whose selector it holds.
        const auto segments_named = [&](std::size_t k) {
            std::set<std::uint32_t> out;
            const Insn& i = ins[k];
            if (i.op_str == "cs" || i.op_str.ends_with(", cs")) {
                if (k + 1 >= ins.size() || !is_direct_call(ins[k + 1])) out.insert(static_cast<std::uint32_t>(seg));
            }
            if (is_direct_call(i) || i.mn == "ljmp") return out;   // (where a far call goes: beside a `push 0` it is no address kept -- NETDI's 51:0000)
            for (const Operand& o : i.operands)
                if (const std::int64_t v = o.kind == OperandKind::Immediate ? (o.imm & 0xFFFF) - kFirstSelector : -1; v >= 0 && v % 8 == 0 && starts.contains(v / 8 + 1))
                    out.insert(static_cast<std::uint32_t>(v / 8 + 1));
            return out;
        };
        for (std::size_t k = 0; k < ins.size(); ++k) {
            const Insn& i = ins[k];
            if (is_direct_call(i)) {
                const std::optional<SegOff> to = direct_call_target(i, seg);
                if (!to) continue;
                called_at.insert(here(i.address + 1));
                if (!left.contains(*to)) continue;
                called.insert(*to);
                if (read_from(i.end(), *to)) left.erase(*to);
            } else if (i.in_group(kGroupJump)) {
                if (i.imm_first()) left.erase(here(i.first_imm() & 0xFFFF));   // (run on into from elsewhere)
            } else {
                for (const Operand& o : i.operands)
                    if (o.kind == OperandKind::Immediate) {
                        near_numbers.insert(here(o.imm & 0xFFFF));
                        for (std::size_t q = k < 3 ? 0 : k - 3; q < std::min(k + 4, ins.size()); ++q)
                            if (q != k)
                                for (const std::uint32_t named : segments_named(q)) far_numbers.insert({named, static_cast<std::uint32_t>(o.imm & 0xFFFF)});
                    }
            }
        }
        // (a near call the straight reading is out of step with)
        for (std::size_t k = 0; k + 2 < image.size(); ++k)
            if (image[k] == 0xE8 && !at.count(static_cast<std::int64_t>(k)))
                left.erase(here((static_cast<std::int64_t>(k) + 3 + (image[k + 1] | image[k + 2] << 8)) & 0xFFFF));
    }
    for (const auto& [site, to] : fixed)
        if (!called_at.contains(site)) left.erase(to);   // (its address is kept or handed on)
    for (auto it = left.begin(); it != left.end();) {
        bool out = !called.contains(*it) || far_numbers.contains(*it);
        // (one that sets DX itself as its last act returns a long, read or not: `mov ax, lo / mov dx, hi / ret`, `cwd / ret`)
        const auto& offs = starts[it->seg];
        const auto next = std::upper_bound(offs.begin(), offs.end(), static_cast<std::int64_t>(it->off));
        const Code16& code = d.loaded(it->seg);
        const std::vector<Insn> body = function_code(code, it->off, next == offs.end() ? code.size() : *next, true);
        for (std::size_t k = 0; k < body.size() && !out; ++k) {
            if (body[k].mn != "ret" && body[k].mn != "retf") continue;
            out = body[k].mn == "ret" && near_numbers.contains(*it);
            for (std::size_t q = k, own = 0; q-- > 0 && own < 3 && !out;) {
                const Insn& i = body[q];
                if (i.in_group(kGroupCall) || i.in_group(kGroupJump) || !i.regs_ok) break;
                if (eq_any(i.mn, {"pop", "leave"})) continue;
                ++own;
                if (hits_dx(i.regs_write) && !eq_any(i.mn, {"or", "and", "test"})) out = true;
            }
        }
        it = out ? left.erase(it) : std::next(it);
    }
    for (bool again = true; again;) {   // (handed on by one whose own DX is read)
        again = false;
        for (auto it = left.begin(); it != left.end();) {
            bool out = false;
            for (const SegOff& by : handed_on[*it]) out = out || (!left.contains(by) && size[by] >= 4);
            again = again || out;
            it = out ? left.erase(it) : std::next(it);
        }
    }
    return left;
}

// A near entry to a far function of its own segment: the target's address put in a register, a near jump to a helper that
// makes the near return address far -- `pop ax / push cs / push ax / jmp bx` (Windows 1.01 USER's 1:87A1, `lea bx, [1344h] /
// jmp 87E7`). Its callers call it near; what it removes is what the far function's `retf` does.
bool enters_far(const Code16& code, std::int64_t off) {
    const Insn* first = code.one(off);
    if (first == nullptr || !eq_any(first->mn, {"lea", "mov"})) return false;
    const Insn* jump = code.one(first->end());
    if (jump == nullptr || jump->mn != "jmp") return false;
    const std::optional<std::int64_t> to = number_of(jump->op_str);
    if (!to) return false;
    const std::int64_t at = *to & 0xFFFF;
    const Insn* pop = code.one(at);
    if (pop == nullptr || pop->mn != "pop") return false;
    const Insn* cs = code.one(pop->end());
    if (cs == nullptr || cs->mn != "push" || cs->op_str != "cs") return false;
    const Insn* back = code.one(cs->end());
    return back != nullptr && back->mn == "push" && back->op_str == pop->op_str;
}

// A near entry that runs straight on into the far function after it: `pop ax / push cs / push ax` makes the near return address
// far, and the next byte is the far function (Windows 1.01 USER's 1:5239, MIN's near door at 1:523C, which takes its two words
// off by hand and ends in `retf`). Its callers call it near and push what the far one takes.
bool falls_into_far(const Code16& code, std::int64_t off) {
    const Insn* pop = code.one(off);
    if (pop == nullptr || pop->mn != "pop" || !eq_any(pop->op_str, {"ax", "bx", "cx", "dx"})) return false;
    const Insn* cs = code.one(pop->end());
    if (cs == nullptr || cs->mn != "push" || cs->op_str != "cs") return false;
    const Insn* back = code.one(cs->end());
    if (back == nullptr || back->mn != "push" || back->op_str != pop->op_str) return false;
    const Insn* next = code.one(back->end());   // (the helper of enters_far goes on with `jmp bx`: not this)
    return next != nullptr && !(next->mn == "jmp" && !is_hex_lit(next->op_str));
}

// Whether the function takes nothing on the stack: straight on to a plain return, SP never copied or moved, BP no base, no call, and nothing
// popped it did not push. (USER's 5:05B2 gives a far pointer to a table: `push ds / mov ax, seg / mov ds, ax / mov ax, 558h / mov dx, ds /
// pop ds / retf`. Its callers have pushed the next call's arguments by then, and the decompiler gave it those.)
bool takes_nothing(const Code16& code, std::int64_t off) {
    int depth = 0;
    for (const Insn& ins : code.decode(off, std::min<std::int64_t>(off + 64, code.size()), true)) {
        const Insn* i = &ins;
        if (!i->regs_ok) return false;
        if (i->mn == "ret" || i->mn == "retf") return i->op_str.empty() && depth == 0;
        if (i->mn == "push") {
            ++depth;
        } else if (i->mn == "pop") {
            if (--depth < 0) return false;
        } else if (i->mn.starts_with("j") || eq_any(i->mn, {"call", "lcall", "ljmp", "int", "iret", "loop", "pushf", "popf"})) {
            return false;
        }
        for (const Operand& op : i->operands) {
            if (op.kind == OperandKind::Register && (op.reg == X86_REG_SP || op.reg == X86_REG_ESP)) return false;
            if (op.kind == OperandKind::Memory && (op.base == X86_REG_BP || op.base == X86_REG_EBP || op.base == X86_REG_ESP || op.segment == X86_REG_SS)) return false;
        }
    }
    return false;
}

// Whether a direct call of the function is followed by its caller taking words off the stack (`add sp, n`, or `pop cx`): it was passed
// arguments, though it reads none.
static bool some_caller_cleans(const NeDescription& d, SegOff place) { return d.calls_of().of(place).cleaned_or_popped; }

// The description line for a function at `va`.
std::string model_line(const NeDescription& d, Va va, const std::string& name, Distance dflt) {
    const SegOff w = where(va);
    const std::int64_t seg = w.seg, off = w.off;
    const Code16& code = d.loaded(seg);
    if (falls_into_far(code, off)) {   // (what the far one takes and gives, called near)
        std::string line = model_line(d, va + 3, name, Distance::Far);
        const std::size_t tab1 = line.find('\t'), tab2 = line.find('\t', tab1 + 1);
        line.replace(tab1 + 1, tab2 - tab1 - 1, hx(va));
        const std::string far = "far";
        if (const std::size_t at = line.find(far, line.find('\t', line.find('\t', line.find('\t', tab1 + 1) + 1) + 1)); at != std::string::npos)
            line.replace(at, far.size(), std::string(distance_name(Distance::Near)));
        return line;
    }
    if (d.far_called.contains(w)) dflt = Distance::Far;   // (found later, called far: see describe16)
    // How the original calls it is the evidence (an export, a far fix-up: far); the nearest return of that kind then says what it
    // removes. With no such evidence, its own nearest return says both.
    std::optional<Distance> kind;
    std::int64_t pop;
    if (dflt == Distance::Far || windows_far_prologue(code.bytes(), off)) {
        pop = returns(code, off, 600, Distance::Far).pops;
        kind = Distance::Far;
    } else {
        const Return r = returns(code, off, 600);
        kind = r.kind;
        pop = r.pops;
    }
    // (a long function: its nearest return is further on. NETDI's 36:0B8E, 700 instructions to a plain `retf`, was taken to remove its argument)
    if (pop < 0) {
        const Return r = returns(code, off, 10000, kind);
        kind = r.kind ? r.kind : kind;
        pop = r.pops;
    }
    // A function that removes its own arguments says so in its return (`retf 6`); one that ends in a plain return leaves them
    // to the caller -- unless it took them off by hand first (USER's IsChild: `pop ax; pop dx` its return address, `pop bx;
    // pop cx` its two arguments, `push dx; push ax` the return address back, then a plain `retf`).
    Distance kd = kind.value_or(dflt);
    if (enters_far(code, off)) kd = Distance::Near, kind = Distance::Near;
    if (const auto fwd = forwards(d, seg, off, kd)) {
        pop = *fwd;
        if (kd == Distance::Far) kind = Distance::Far;
    }
    // (and what it took off by hand at its start comes on top of what its return removes: USER's call-hook dispatcher 1:8005
    // pops one word by hand, then `retf 8` -- five words in all)
    kd = kind.value_or(dflt);
    const std::int64_t hand = popped_by_hand(code, off, kd).value_or(0);
    if (hand && pop >= 0) pop += hand;
    // (and what it put there itself is no argument: GDI's 1:6B7A takes a handle, ends in `retf 4`, and every caller's C gave it a second word)
    if (pop >= 2) pop -= std::min(pop, pushed_under_return(code, off));
    if (pop < 0)
        if (const auto by_callers = callers_push(d, w)) pop = *by_callers;
    std::string conv = pop == 0 ? "__cdecl16" : "__stdcall16";
    // (the policy's fastcall off turns it off. A far one only without the Windows prolog: under /Gw, which loads DS through AX,
    // C 8 says "illegal far _fastcall function" -- without it, as in SUWIN, a far _fastcall takes AX, DX, BX as a near one
    // does: measured, `retf` / `retf n`)
    if (d.policy.fastcall && (kd == Distance::Near || !windows_far_prologue(code.bytes(), off)) && register_arguments(code, off)) conv = "__fastcall16";
    if (long_shift(code.bytes(), off)) conv = "__lshift16", pop = 0;
    // what it returns, as its instructions show (where it runs to: the next function's start)
    std::int64_t result;
    if (const auto got = d.results.find(va); got != d.results.end()) {
        result = got->second;
    } else {   // (one found later: on its own)
        std::optional<std::int64_t> later;
        for (const auto& [v, nm] : d.names) {
            const SegOff wv = where(v);
            if (wv.seg == seg && wv.off > off && (!later || wv.off < *later)) later = wv.off;
        }
        std::vector<PassOn> ps;
        result = result_bytes(code, off, later ? *later : code.size(), &ps, nullptr);
        for (const PassOn& t : ps) {   // a callee's result passed on: its size
            if (t.kind == PassOn::Kind::Into) continue;
            std::int64_t got_size = 2;
            if (t.kind == PassOn::Kind::Near && d.segment_bytes.contains(seg)) {
                const auto r = d.results.find(address(seg, t.offset));
                got_size = r == d.results.end() ? 0 : r->second;
            }
            result = std::max(result, got_size ? got_size : 2);
        }
    }
    if (conv == "__lshift16") result = 4;   // (a long, in DX:AX)
    const bool nothing = pop == 0 && conv == "__cdecl16" && takes_nothing(code, off) && !some_caller_cleans(d, w);
    return std::format("F\t{}\t{}\t{}\t{}{}{}{}", hx(va), name, pop, conv, distance_name(kind.value_or(dflt)),
                       result ? "\t" + std::to_string(result) : std::string(nothing ? "\t" : ""), nothing ? "\t0" : "");
}

}  // namespace cb::decompile::describe
