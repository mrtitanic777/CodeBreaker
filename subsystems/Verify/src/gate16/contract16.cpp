#include "verify/gate16/contract16.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <tuple>

#include "core/capstone_api.hpp"
#include "core/fs.hpp"
#include "core/intmath.hpp"
#include "core/text.hpp"
#include "formats/omf.hpp"

namespace cb::verify::gate16::contract16 {
namespace {

// Functions whose argument count is their own (wsprintf: its own count): a call is compared on what the callee removes.
bool is_variadic(std::string_view callee) {
    return callee == "USER_420" || callee == "wsprintf" || callee == "USER_421" || callee == "wvsprintf";
}

// Functions that take their arguments in registers -- DOS3Call, NetBIOSCall: AH, DS:DX, ES:DI, CX loaded just before the
// call, and the carry flag back. C sets none of them: a C caller of one is not the original's. (VER's sub_3_0BD6 renames
// a file through DOS3Call; its C called it with nothing loaded, and the isolated check, answering DOS3Call alike on both
// sides, saw no difference.)
bool is_in_registers(std::string_view callee) {
    return callee == "KERNEL_102" || callee == "DOS3CALL" || callee == "KERNEL_103" || callee == "NETBIOSCALL";
}

// ---- reading what the decoder printed ----------------------------------------------------------------------------

// "0x1f" or "31"; the decoder prints lowercase hex and a bare 0.
std::optional<std::int64_t> parse_number(std::string_view s) {
    if (s.starts_with("0x"))
        return text::parse_int<std::int64_t>(s.substr(2), 16);
    return text::parse_int<std::int64_t>(s, 10);
}
bool is_number(std::string_view s) {
    return parse_number(s).has_value() && s.find_first_of("+- ") == std::string_view::npos;
}
// "-0x10" or "-4" as well.
std::optional<std::int64_t> parse_signed(std::string_view s) {
    if (s.starts_with('-')) {
        const auto v = parse_number(s.substr(1));
        if (v && s.find_first_of("+- ", 1) == std::string_view::npos)
            return -*v;
        return std::nullopt;
    }
    return is_number(s) ? parse_number(s) : std::nullopt;
}

// One decoded instruction, with what this module reads of Capstone's record.
struct Insn {
    std::uint64_t address = 0;
    std::uint64_t size = 0;
    std::string mnemonic;      // with "notrack " removed (OpenWatcom's `3E E8`, a call with a DS prefix)
    std::string op_str;
    bool is_call = false, is_jump = false, is_ret = false;
    bool first_is_imm = false;
    std::int64_t first_imm = 0;
    unsigned first_size = 0;
    // Whether the instruction writes SP; none when the decoder cannot say (or it was not asked: see decode()).
    std::optional<bool> writes_sp;
    bool keeps_si = false, keeps_di = false;   // (asked for with it)
};

std::string without_notrack(std::string m) {
    constexpr std::string_view kPrefix = "notrack ";
    for (std::size_t at; (at = m.find(kPrefix)) != std::string::npos;)
        m.erase(at, kPrefix.size());
    return m;
}

// The instructions the LEAVE scan and the stack walk decide on their mnemonic alone, before asking what they write.
bool is_stack_op(const std::string& m) {
    return m == "push" || m == "pushf" || m == "pop" || m == "popf" || m == "enter" || m == "ret" || m == "retf";
}

std::vector<Insn> decode(const platforms::Decoder& decoder, ByteView code, std::uint64_t base) {
    std::vector<Insn> out;
    decoder.each(code, base, 0, [&](const cs_insn& c) {
        Insn i;
        i.address = c.address;
        i.size = c.size;
        i.mnemonic = without_notrack(c.mnemonic);
        i.op_str = c.op_str;
        const cs_detail* d = c.detail;
        for (int g = 0; d && g < d->groups_count; ++g) {
            i.is_call |= d->groups[g] == CS_GRP_CALL;
            i.is_jump |= d->groups[g] == CS_GRP_JUMP;
            i.is_ret |= d->groups[g] == CS_GRP_RET;
        }
        if (d && d->x86.op_count > 0) {
            const cs_x86_op& op = d->x86.operands[0];
            i.first_is_imm = op.type == X86_OP_IMM;
            i.first_imm = op.imm;
            i.first_size = op.size;
        }
        // (the registers an instruction writes are asked for where the stack walk and the LEAVE scan read them)
        if (!i.is_call && !i.is_jump && !i.is_ret && !is_stack_op(i.mnemonic)) {
            if (const auto access = decoder.register_access(c)) {
                const auto writes = [&](x86_reg reg) {
                    return std::find(access->written.begin(), access->written.end(), static_cast<std::uint16_t>(reg)) != access->written.end();
                };
                i.writes_sp = writes(X86_REG_SP);
                i.keeps_si = !writes(X86_REG_SI) && !writes(X86_REG_ESI);
                i.keeps_di = !writes(X86_REG_DI) && !writes(X86_REG_EDI);
            }
        }
        out.push_back(std::move(i));
        return true;
    });
    return out;
}

// ("near", seg, off) / ("far", address) of a direct call, or none (through a pointer).
std::optional<CalleeKey> callee_key(const Insn& i, unsigned segment) {
    if (i.mnemonic == "call" && is_number(i.op_str))
        return NearCall{segment, static_cast<std::uint16_t>(*parse_number(i.op_str) & 0xFFFF)};
    if (i.mnemonic == "lcall") {
        const std::vector<std::string_view> parts = text::split(i.op_str, ", ");
        if (parts.size() == 2 && is_number(parts[0]) && is_number(parts[1]))
            return FarCall{static_cast<std::uint32_t>((*parse_number(parts[0]) << 16) | *parse_number(parts[1]))};
    }
    return std::nullopt;
}

bool starts_with_sp_comma(const Insn& i) { return i.op_str.starts_with("sp, "); }

// `sp, <number>`: the number.
std::optional<std::int64_t> sp_amount(const Insn& i) {
    if (!starts_with_sp_comma(i))
        return std::nullopt;
    const std::string_view rest = std::string_view(i.op_str).substr(4);
    return is_number(rest) ? parse_number(rest) : std::nullopt;
}

// `add sp, si` with SI's value known there is `add sp, <number>`: Microsoft C takes a call's arguments off with a register that holds their number,
// DSKMAINT's 3:0664 after `cmp si, 0Ch / jne`. Known: compared with a number and not left for being another, or loaded with one, and since then neither
// written nor come to from elsewhere. SI and DI only, which a call gives back.
void take_off_by_number(std::vector<Insn>& ins) {
    std::set<std::uint64_t> targets;
    for (const Insn& i : ins) {
        if (i.is_jump && !i.first_is_imm) return;   // (a table: where else it jumps to is not known)
        if (i.is_jump) targets.insert(static_cast<std::uint64_t>(i.first_imm) & 0xFFFF);
    }
    for (std::size_t k = 0; k < ins.size(); ++k) {
        Insn& add = ins[k];
        if (add.mnemonic != "add" || (add.op_str != "sp, si" && add.op_str != "sp, di")) continue;
        const std::string reg = add.op_str.substr(4);
        for (std::size_t q = k; q > 0 && !targets.contains(ins[q].address);) {
            const Insn& i = ins[--q];
            if (i.is_call || i.mnemonic == "push") continue;
            if (i.is_jump) {
                if (i.mnemonic == "jmp" || i.mnemonic == "ljmp") break;
                if (i.mnemonic != "jne" || q == 0 || targets.contains(i.address) || ins[q - 1].mnemonic != "cmp") continue;
            }
            const Insn& says = i.is_jump ? ins[q - 1] : i;
            if ((i.is_jump || i.mnemonic == "mov") && says.op_str.starts_with(reg + ", ")) {
                if (const std::string_view value = std::string_view(says.op_str).substr(4); is_number(value)) add.op_str = std::format("sp, {}", value);
                break;
            }
            if (!i.is_jump && !(reg == "si" ? i.keeps_si : i.keeps_di)) break;
        }
    }
}

// A call's pushed bytes tracked down the code: {index of a call -> (bytes pushed and not yet taken off, whether that is
// all of them)} -- the pushes since the prologue, less what was popped, taken off (`add sp, n`) or removed by a callee
// that removes its own (`removes`). A call's pushes are not all its own: the bytes before them can be an enclosing
// call's -- `GlobalAlloc(0x2042, GlobalSize(h))` pushes the flags, then GlobalSize's handle -- and counted back only to
// the call before, USER's GETCLIPBOARDDATA "pushed four" for GlobalAlloc's six; counted back to a join, a call taking no
// arguments was given the next call's (USER's sub_9_0907 pushes sub_9_0930's far pointer before calling sub_1_8270,
// whose result is sub_9_0930's first argument). A join of paths (a jump's target) has what every jump to it had, if they
// agree; else (or one not seen: a jump back, a table's) the count starts over there, as no longer all of them.
struct Pushed {
    std::int64_t bytes = 0;
    bool exact = false;
};

// Remove `n` bytes from the pending pushes, last first. A pending entry of 0 (the half of `push cs / call`) counts as 2.
void take_off(std::vector<std::int64_t>& pend, std::int64_t n) {
    while (n > 0 && !pend.empty()) {
        const std::int64_t last = pend.back();
        pend.pop_back();
        // (a callee's one word of two pushed at once: SUWIN's 4:040E pushes a long and passes its low word, the high one a later call's argument)
        if (last > n) pend.push_back(last - n);
        n -= last ? last : 2;
    }
}

std::int64_t total_of(const std::vector<std::int64_t>& pend) {
    std::int64_t sum = 0;
    for (std::int64_t p : pend)
        sum += p;
    return sum;
}

std::map<std::size_t, Pushed> stack_at_calls(const std::vector<Insn>& ins, unsigned segment, std::uint64_t prologue,
                                              const Removes& removes) {
    std::map<std::size_t, Pushed> out;
    struct Path {
        std::vector<std::int64_t> pend;
        bool exact;
    };
    std::map<std::uint64_t, std::vector<Path>> saved;   // jump target -> the state at each jump to it (lookup by address)
    std::vector<std::int64_t> pend;
    bool exact = false, live = false;
    for (std::size_t k = 0; k < ins.size(); ++k) {
        const Insn& i = ins[k];
        const std::uint64_t a = i.address;
        if (a < prologue)
            continue;
        if (a == prologue) {
            pend.clear();
            exact = true;
            live = true;
        } else if (saved.contains(a) || !live) {
            std::vector<Path> seen;
            if (const auto it = saved.find(a); it != saved.end()) {
                seen = std::move(it->second);
                saved.erase(it);
            }
            if (live)
                seen.push_back({pend, exact});
            const bool agree = !seen.empty() &&
                               std::all_of(seen.begin(), seen.end(), [](const Path& p) { return p.exact; }) &&
                               std::all_of(seen.begin(), seen.end(), [&](const Path& p) {
                                   return total_of(p.pend) == total_of(seen.front().pend);
                               });
            if (agree) {
                pend = seen.front().pend;
                exact = true;
            } else {
                pend.clear();
                exact = false;
            }
            live = true;
        }
        const std::string& m = i.mnemonic;
        if (m == "push") {
            pend.push_back(i.first_size == 4 ? 4 : 2);
            if (i.op_str == "cs" && k + 1 < ins.size() && ins[k + 1].mnemonic == "call")
                pend.back() = 0;   // (`push cs / call near`: the return address's half, no argument)
            continue;
        }
        if (m == "pushf" || m == "pushfw") {
            pend.push_back(2);
            continue;
        }
        if (m == "pusha" || m == "pushaw") {
            pend.push_back(16);
            continue;
        }
        if (m == "pop" || m == "popf" || m == "popfw" || m == "popa" || m == "popaw") {
            take_off(pend, m.starts_with("popa") ? 16 : 2);
            continue;
        }
        if (m == "add" || m == "sub") {
            if (const auto n = sp_amount(i)) {
                if (m == "sub")
                    pend.push_back(*n);   // (room for a structure passed by value)
                else
                    take_off(pend, *n);
                continue;
            }
        }
        if (i.is_call) {
            if (!pend.empty() && pend.back() == 0)
                pend.pop_back();
            out[k] = {total_of(pend), exact};
            const auto key = callee_key(i, segment);
            if (!key) {
                const Insn* nxt = k + 1 < ins.size() ? &ins[k + 1] : nullptr;
                if (!(nxt && nxt->mnemonic == "add" && nxt->op_str.starts_with("sp"))) {
                    pend.clear();   // (through a pointer: it may remove what was pushed, or not)
                    exact = false;
                }
                continue;
            }
            const std::int64_t removed = removes ? removes(*key).value_or(0) : 0;
            const Insn* nxt = k + 1 < ins.size() ? &ins[k + 1] : nullptr;
            if (removed < 0 && !(nxt && nxt->mnemonic == "add" && nxt->op_str.starts_with("sp"))) {
                pend.clear();   // (its own return is not seen: as through a pointer)
                exact = false;
                continue;
            }
            take_off(pend, removed);
            continue;
        }
        if (i.is_jump) {
            if (i.first_is_imm) {
                const std::uint64_t t = static_cast<std::uint64_t>(i.first_imm) & 0xFFFF;
                if (t > a)
                    saved[t].push_back({pend, exact});
            }
            if (m == "jmp" || m == "ljmp")
                live = false;
            continue;
        }
        if (i.is_ret || m == "ret" || m == "retf" || m == "iret" || m == "int3") {
            live = false;
            continue;
        }
        if (!i.writes_sp || *i.writes_sp) {
            pend.clear();   // (`mov sp, bp`, LEAVE: the frame's end; or an instruction the decoder cannot read)
            exact = false;
        }
    }
    return out;
}

// The bytes pushed for each call on every way that leads to it, the jumps back and the loops followed as well: SYSDM's 3:1CE0 comes to one call with twelve
// bytes and with sixteen. A call is left out where a byte is not accounted for on some way: a function with a table's jump has none at all, and a callee that
// takes nothing off has none while something pushed before an earlier call is still there.
std::map<std::size_t, std::set<std::int64_t>> pushed_on_each_way(const std::vector<Insn>& ins, unsigned segment, std::uint64_t prologue, const Removes& removes) {
    struct Way {
        std::vector<std::int64_t> pend;
        std::size_t older = 0;   // (how many of them were there at an earlier call)
        bool known = true;
        auto operator<=>(const Way&) const = default;
    };
    constexpr std::size_t kMost = 64;   // (ways to one place, and pushes on one: a loop that pushes has no end)
    if (std::any_of(ins.begin(), ins.end(), [](const Insn& i) { return i.is_jump && !i.first_is_imm; })) return {};
    std::map<std::uint64_t, std::size_t> at;
    for (std::size_t k = 0; k < ins.size(); ++k) at.emplace(ins[k].address, k);
    const auto start = at.lower_bound(prologue);
    if (start == at.end()) return {};

    std::vector<std::set<Way>> seen(ins.size());
    std::vector<std::pair<std::size_t, Way>> open;
    bool too_many = false;
    const auto go = [&](std::size_t k, const Way& way) {
        if (k >= ins.size() || !seen[k].insert(way).second) return;
        too_many = too_many || seen[k].size() > kMost || way.pend.size() > kMost;
        open.emplace_back(k, way);
    };
    std::map<std::size_t, std::set<std::int64_t>> out;
    std::set<std::size_t> uncertain;
    go(start->second, {});
    while (!open.empty()) {
        if (too_many) return {};
        auto [k, way] = std::move(open.back());
        open.pop_back();
        const Insn& i = ins[k];
        const std::string& m = i.mnemonic;
        if (i.is_ret || m == "ret" || m == "retf" || m == "iret" || m == "int3") continue;
        if (i.is_jump) {
            if (const auto to = at.find(static_cast<std::uint64_t>(i.first_imm) & 0xFFFF); to != at.end()) go(to->second, way);
            if (m != "jmp" && m != "ljmp") go(k + 1, way);
            continue;
        }
        if (m == "push") {
            const bool half = i.op_str == "cs" && k + 1 < ins.size() && ins[k + 1].mnemonic == "call";   // (of the return address)
            way.pend.push_back(half ? 0 : i.first_size == 4 ? 4 : 2);
        } else if (m == "pop") {
            take_off(way.pend, i.first_size == 4 ? 4 : 2);
        } else if (m == "add" && sp_amount(i)) {
            take_off(way.pend, *sp_amount(i));
        } else if (i.is_call) {
            if (!way.pend.empty() && way.pend.back() == 0) way.pend.pop_back();
            way.older = std::min(way.older, way.pend.size());
            const auto key = callee_key(i, segment);
            const std::optional<std::int64_t> removed = key && removes ? removes(*key) : std::nullopt;
            const std::int64_t total = total_of(way.pend);
            if (!way.known || (way.older > 0 && removed.value_or(0) <= 0))
                uncertain.insert(k);
            else
                out[k].insert(removed.value_or(0) > 0 ? std::min(*removed, total) : total);
            const bool cleaned = k + 1 < ins.size() && ins[k + 1].mnemonic == "add" && starts_with_sp_comma(ins[k + 1]);
            if (removed.value_or(-1) >= 0)
                take_off(way.pend, *removed);
            else if (!cleaned)
                way = {{}, 0, false};   // (it may have removed what was pushed, or not)
            way.older = way.pend.size();
        } else if (!i.writes_sp || *i.writes_sp) {
            way = {{}, 0, false};   // (the frame's end, room made on the way, or what the decoder cannot read)
        }
        way.older = std::min(way.older, way.pend.size());
        go(k + 1, way);
    }
    if (too_many) return {};
    for (const std::size_t k : uncertain) out.erase(k);
    return out;
}

// What the prologue is: the instructions at the start of a function that set up its frame, not its arguments.
std::uint64_t prologue_end(const std::vector<Insn>& ins, std::uint64_t lo) {
    std::uint64_t prologue = lo;
    bool loaded = false;   // (DS set from AX: the Windows prolog done)
    std::set<std::string> kept;   // (the registers put away)
    const std::size_t limit = std::min<std::size_t>(ins.size(), 16);
    for (std::size_t j = 0; j < limit; ++j) {
        const Insn& i = ins[j];
        const Insn* nxt = j + 1 < ins.size() ? &ins[j + 1] : nullptr;
        // (`mov ax, ds` and `mov ax, <data segment>` are the prolog's only before DS is loaded from AX: after it, GDI's
        // sub_1_59D2 rebuilt -- `mov ds, ax / mov ax, ds / push ax / push 594h`, a far pointer to its data -- "pushed two
        // bytes" for the four it pushes)
        // (a register it has put away already is pushed again as an argument: UMDM16's 1:003E, `push ds / mov ds, ax / push ds / push 0B1h`, "pushed twelve
        // bytes" of its fourteen, and C that gave the callee twelve was the same)
        const bool put_away = i.mnemonic == "push" && (i.op_str == "ds" || i.op_str == "si" || i.op_str == "di") && !(nxt && nxt->mnemonic == "pop");
        // (but a library's own data segment loaded over the caller's puts DS away twice: `push ds / mov ax, 1170h / mov ds, ax`)
        const bool set_next = j + 2 < ins.size() && ins[j + 1].mnemonic == "mov" && ins[j + 1].op_str.starts_with("ax, 0x") && ins[j + 2].op_str == "ds, ax";
        if (put_away && !kept.insert(std::string(i.op_str)).second && !set_next) break;
        const bool in_prologue =
            i.mnemonic == "nop" || i.mnemonic == "enter" || i.op_str == "bp, sp" || i.op_str == "ds, ax" ||
            (!loaded && i.op_str == "ax, ds") ||
            // (and OpenWatcom's room for locals, `push ax` a word at a time -- counted as an argument, sub_3_7E58's
            // allocator call "pushed six bytes" for its two)
            // (but AX right after DS was loaded from it is DS, the segment of the first argument: NETDI's CLASSINSTALL, `mov ds, ax / push ax / push 3F4h`)
            (i.mnemonic == "push" && (i.op_str == "ax" || i.op_str == "cx" || i.op_str == "dx") && nxt && !nxt->is_call &&
             !(i.op_str == "ax" && j > 0 && ins[j - 1].op_str == "ds, ax")) ||
            ((i.mnemonic == "push" || i.mnemonic == "inc") &&
             (i.op_str == "bp" || i.op_str == "ds" || i.op_str == "si" || i.op_str == "di")) ||
            (i.mnemonic == "pop" && i.op_str == "ax") ||
            // (a number pushed at once is an argument: `mov ax, 2042h / push ax`, GlobalAlloc's flags in SETUPX's 36:0270, "pushed four" of its six)
            (!loaded && i.mnemonic == "mov" && i.op_str.starts_with("ax, 0x") && !(nxt && nxt->mnemonic == "push" && nxt->op_str == "ax")) ||
            // (or a library's own data segment, loaded over the one its caller's prolog left: SETUPX's 6:3C50, whose room for locals was counted as arguments)
            (i.mnemonic == "mov" && i.op_str.starts_with("ax, 0x") && nxt && nxt->mnemonic == "mov" && nxt->op_str == "ds, ax") ||
            (i.mnemonic == "sub" && i.op_str.starts_with("sp,"));
        if (!in_prologue)
            break;
        prologue = i.address + i.size;
        loaded = loaded || (i.mnemonic == "mov" && i.op_str == "ds, ax");
    }
    return prologue;
}

// Whether a function gives `reg` back as it returns: popped among the pops and the frame's end just before one of its returns.
bool restored_at_return(const std::vector<Insn>& ins, std::string_view reg) {
    for (std::size_t r = 0; r < ins.size(); ++r) {
        if (!ins[r].is_ret && ins[r].mnemonic != "ret" && ins[r].mnemonic != "retf") continue;
        for (std::size_t k = r; k-- > 0;) {
            const Insn& i = ins[k];
            if (i.mnemonic == "pop" && i.op_str == reg) return true;
            const bool ending = i.mnemonic == "pop" || i.mnemonic == "leave" || i.mnemonic == "nop" || i.op_str == "bp" || i.op_str.starts_with("sp,");
            if (!ending) break;
        }
    }
    return false;
}

}  // namespace

std::string TakenOff::text() const {
    switch (kind) {
    case Kind::Bytes:
        return std::to_string(bytes);
    case Kind::Operand:
        return "?" + operand;
    case Kind::Leave:
        return "leave";
    }
    return {};
}

std::vector<Call> calls(const platforms::Decoder& decoder, ByteView image, unsigned segment, std::size_t lo,
                        std::size_t hi, const NameOf& name_of, const Removes& removes) {
    // (a function's end can lie past the segment's image: what is there is all there is)
    hi = std::min(hi, image.size());
    lo = std::min(lo, hi);
    std::vector<Insn> ins = decode(decoder, image.subspan(lo, hi - lo), lo);
    take_off_by_number(ins);
    std::vector<Call> out;

    // (and a push a jump lands on starts a new count -- as describe counts the bytes pushed for a call through a pointer)
    const std::uint64_t prologue = prologue_end(ins, lo);
    const std::map<std::size_t, Pushed> stack = stack_at_calls(ins, segment, prologue, removes);
    const std::map<std::size_t, std::set<std::int64_t>> ways = pushed_on_each_way(ins, segment, prologue, removes);

    // (the words pushed last in the prologue can be the first call's arguments: SUWIN's 2:0C08 is `enter / push ds / push 8b6h ...`, a far pointer.
    // Only a register the function does not give back as it returns -- SYSDETMG's 4:95B0 pops DS after a string it copies --, and only where its own return is seen -- KEYBOARD's 9:0A16 ends in a jump to a tail that pops them --:
    // one it does is saved there, and counted it hid an argument the call lacks)
    std::int64_t prologue_pushes = 0;
    const Insn* before = nullptr;
    const bool returns = std::any_of(ins.begin(), ins.end(), [](const Insn& x) { return x.is_ret || x.mnemonic == "ret" || x.mnemonic == "retf"; });
    for (const Insn& i : ins) {
        if (i.address >= prologue) break;
        const bool argument = returns && i.mnemonic == "push" && (i.op_str == "ds" || i.op_str == "si" || i.op_str == "di") &&
                              !restored_at_return(ins, i.op_str);
        // (and `mov ax, ds / push ax`, a register given its value first: no room for a local)
        const bool made = i.mnemonic == "push" && i.op_str == "ax" && before != nullptr && before->mnemonic == "mov" && before->op_str == "ax, ds";
        prologue_pushes = argument || made ? prologue_pushes + 2 : i.op_str == "ax, ds" ? prologue_pushes : 0;
        before = &i;
    }
    // (one taken in a register put away first thing, `enter 4, 0 / push bx`, stays under every call's arguments: NETDI's 42:04E6, "pushing six" for the four
    // its LEAVE takes off)
    const auto first = std::find_if(ins.begin(), ins.end(), [&](const Insn& x) { return x.address >= prologue; });
    const bool put_away = first != ins.end() && first != ins.begin() && first->mnemonic == "push" && (first->op_str == "bx" || first->op_str == "dx" || first->op_str == "ax");
    // (the instruction at `at` or, that one leaving the stack alone, a later one: the results stored before the cleanup, and the one jump to a
    // cleanup several calls share -- OpenWatcom does both, Microsoft C the second. Only for a callee that removes nothing itself)
    const auto cleanup_from = [&](std::size_t at) -> const Insn* {
        bool jumped = false;
        for (int steps = 0; steps < 8 && at < ins.size(); ++steps) {
            const Insn& s = ins[at];
            if (s.mnemonic == "add" && s.op_str.starts_with("sp, ")) return &s;
            if (jumped && s.mnemonic == "pop" && (s.op_str == "bx" || s.op_str == "cx")) return &s;   // (a word, popped where the calls meet)
            if (s.mnemonic == "jmp" && s.first_is_imm && !jumped) {
                const std::uint64_t to = static_cast<std::uint64_t>(s.first_imm) & 0xFFFF;
                const auto there = std::find_if(ins.begin(), ins.end(), [&](const Insn& x) { return x.address == to; });
                if (there == ins.end()) return nullptr;
                at = static_cast<std::size_t>(there - ins.begin());
                jumped = true;
                continue;
            }
            if (s.mnemonic == "push" || s.mnemonic == "pop" || s.is_call || s.is_jump || s.is_ret || !s.writes_sp || *s.writes_sp) return nullptr;
            ++at;
        }
        return nullptr;
    };

    // (whether each word the prologue pushes is BP or a register given back: another may be the first call's argument, as COMMDLG's 3:0A38, `push si / mov ax, 170h /
    // push ds / push ax`, a pointer GetProfileString takes, "pushed fourteen" of its eighteen)
    const bool entry_is_clear = std::all_of(ins.begin(), ins.end(), [&](const Insn& p) {
        return p.address >= prologue || p.mnemonic != "push" || p.op_str == "bp" || restored_at_return(ins, p.op_str);
    });
    // (a register put away behind the prologue lies among what is pushed)
    const auto saves_before = [&](std::size_t k) {
        return std::any_of(ins.begin(), ins.begin() + static_cast<std::ptrdiff_t>(k), [&](const Insn& p) {
            return p.address >= prologue && p.mnemonic == "push" && (p.op_str == "ds" || p.op_str == "es" || p.op_str == "si" || p.op_str == "di") && restored_at_return(ins, p.op_str);
        });
    };
    // (whether the call behind the one at `k` takes more than is pushed between the two: the rest was pushed before `k`, for the later call. SETUP4 pushes
    // ImageList_Create's first argument before the call that gives the second)
    const auto pushed_for_later = [&](std::size_t k) {
        for (std::size_t q = k + 1; q < ins.size(); ++q) {
            if (ins[q].is_jump || ins[q].is_ret) return false;
            if (!ins[q].is_call) continue;
            const auto next = callee_key(ins[q], segment);
            std::int64_t takes = next && removes ? removes(*next).value_or(0) : 0;
            if (takes <= 0 && q + 1 < ins.size() && ins[q + 1].mnemonic == "add") takes = sp_amount(ins[q + 1]).value_or(0);
            return stack.contains(q) && takes > stack.at(q).bytes;
        }
        return false;
    };

    for (std::size_t k = 0; k < ins.size(); ++k) {
        const Insn& i = ins[k];
        // (a target of 0 is printed `0`, not `0x0`: every call to a segment's first function -- SUWIN's helpers at 7:0000
        // and 9:0000 -- went unchecked, and a C caller passing one word of a far pointer's two was never seen)
        const std::optional<CalleeKey> key = callee_key(i, segment);
        if (!key) {
            // (through a pointer: the callee is not known, but every byte pushed is, with no call before it that may have left some and no register
            // put away among the pushes: MSGSRV32's 1:0D9C pushes a far pointer and a word, its C the pointer's offset and the word, and no run
            // told them apart, the function called being one of its arguments)
            if (!i.is_call || !stack.contains(k) || !stack.at(k).exact || put_away) continue;
            const bool first_call = std::none_of(ins.begin(), ins.begin() + static_cast<std::ptrdiff_t>(k), [](const Insn& p) { return p.is_call; });
            if (!saves_before(k)) out.push_back({std::string(kThroughPointer), {}, stack.at(k).bytes + (first_call ? prologue_pushes : 0), true, {}});
            continue;
        }
        const std::optional<std::string> callee = name_of(*key);
        std::size_t after = k + 1;
        while (after < ins.size() && ins[after].mnemonic == "nop")
            ++after;   // (OpenWatcom's `nop` after a near call)
        const Insn* nxt = after < ins.size() ? &ins[after] : nullptr;
        bool later = false;
        if (nxt && !(nxt->mnemonic == "add" && nxt->op_str.starts_with("sp, ")) && (!removes || removes(*key).value_or(0) <= 0)) {
            if (const Insn* cleanup = cleanup_from(after)) {
                nxt = cleanup;
                later = true;
            }
        }
        // (pushed and not yet taken off; not exact: counted only from a join on)
        const Pushed pushed_here = stack.contains(k) ? stack.at(k) : Pushed{};
        const std::int64_t total = pushed_here.bytes;
        TakenOff off;
        std::size_t rest = after;   // (the first instruction past the cleanup)
        if (nxt && nxt->mnemonic == "add" && nxt->op_str.starts_with("sp, ")) {
            const std::vector<std::string_view> parts = text::split(nxt->op_str, ", ");
            const std::string_view amount = parts.size() > 1 ? parts[1] : std::string_view{};
            if (const auto n = parse_signed(amount)) {
                off.bytes = *n;
            } else {
                off.kind = TakenOff::Kind::Operand;
                off.operand = std::string(amount);
            }
            if (!later) rest = after + 1;
        } else if (later) {
            off.bytes = 2;
        } else {
            // (or taken off by popping them into a register no one reads: `pop bx`, `pop cx` -- the original's way after a
            // one-word cdecl call; read as nothing, the build's `add sp, 2` after the same call "took off two bytes the
            // original did not")
            const std::size_t room = static_cast<std::size_t>(std::max<std::int64_t>(0, total / 2));
            for (std::size_t q = after; q < std::min(ins.size(), after + room); ++q) {
                if (ins[q].mnemonic == "pop" && (ins[q].op_str == "bx" || ins[q].op_str == "cx") && off.bytes < total) {
                    off.bytes += 2;
                    ++rest;
                } else {
                    break;
                }
            }
        }
        bool at_leave = false;
        if (total) {
            // (and then the frame's LEAVE, nothing touching the stack before it: SP is set back from BP whatever was taken
            // off -- Microsoft C 8 itself leaves a call's arguments there when the function ends next (SETUPX's 2:5A3C,
            // `lcall _SUFORMATMESSAGEBOX / xor ax, ax / leave`), OpenWatcom takes them off: the same. Told here; compared as
            // the same. However far away it is: LZEXPAND's 5:00D0 has forty instructions between the call and it.)
            // (over the one jump to where several calls meet, as cleanup_from: SETUPX's 25:12A2, whose C ends both its calls at a `mov sp, bp`)
            bool jumped = false;
            for (std::size_t q = rest; q < ins.size(); ++q) {
                const Insn& s = ins[q];
                if (s.mnemonic == "jmp" && s.first_is_imm && !jumped) {
                    const std::uint64_t to = static_cast<std::uint64_t>(s.first_imm) & 0xFFFF;
                    const auto there = std::find_if(ins.begin(), ins.end(), [&](const Insn& x) { return x.address == to; });
                    if (there == ins.end() || there == ins.begin()) break;
                    q = static_cast<std::size_t>(there - ins.begin()) - 1;
                    jumped = true;
                    continue;
                }
                if (s.mnemonic == "leave" || (s.mnemonic == "mov" && s.op_str == "sp, bp") ||
                    (s.mnemonic == "lea" && s.op_str.starts_with("sp, [bp"))) {   // (OpenWatcom's, before its pops)
                    at_leave = true;
                    break;
                }
                if (s.mnemonic == "push" || s.mnemonic == "pop" || s.mnemonic == "pushf" || s.mnemonic == "popf" ||
                    s.mnemonic == "enter" || s.mnemonic == "ret" || s.mnemonic == "retf" || s.is_call || s.is_jump)
                    break;
                if (!s.writes_sp || *s.writes_sp)
                    break;
            }
        }
        // (the bytes that are this call's: what the callee removes itself, else what the caller takes off after it, else
        // -- the frame's LEAVE taking them -- all still pushed; a callee that removes none and is followed by no cleanup
        // says nothing of its own)
        const std::int64_t took = removes ? removes(*key).value_or(0) : 0;
        if (!callee || callee->empty())
            continue;
        std::optional<std::int64_t> args;
        if (took > 0)
            args = took;
        else if (off.kind == TakenOff::Kind::Bytes && off.bytes > 0)
            args = off.bytes;
        else if (at_leave && !put_away) {
            // (with what the prologue seems to put away and is the first call's: DEFRAG's 4:AEF2 rebuilt, `mov bp, sp / push ds / push 0F52h / push 12h / call /
            // mov sp, bp`, "pushed four" of its six)
            const bool first_call = std::none_of(ins.begin(), ins.begin() + static_cast<std::ptrdiff_t>(k), [](const Insn& p) { return p.is_call; });
            args = total + (first_call && pushed_here.exact ? prologue_pushes : 0);
        }
        std::optional<std::int64_t> pushed;
        // (a callee whose return is not seen, a jump into 32-bit code: all that is pushed for it, as through a pointer. KRNL386's 2:564C gives 3:4194
        // three far pointers, its C gave one near one, and Windows never came up)
        // (only where every byte is accounted for: nothing says how many of them are its own)
        const std::set<std::int64_t> on_ways = ways.contains(k) ? ways.at(k) : std::set<std::int64_t>{};
        if (took < 0 && !args && pushed_here.exact && !put_away && entry_is_clear && on_ways == std::set{total} && !saves_before(k) && !pushed_for_later(k)) pushed = total;
        if (args) {
            if (*args <= total) {
                pushed = *args;
            } else if (pushed_here.exact && *args <= total + prologue_pushes) {
                pushed = *args;
            } else if (pushed_here.exact) {
                // (negative: at least that -- and none counted from a join is no count at all: USER's sub_6_1A72 jumps into
                // its call to sub_1_38E4 from three places, "pushing none")
                pushed = total;
            } else if (total) {
                pushed = -total;
            }
        }
        // (each way's: what the callee removes; what the caller takes off by a number, the same as was pushed; or, for a callee known to remove nothing, all that the
        // frame's end takes off)
        const bool as_taken_off = args && std::all_of(on_ways.begin(), on_ways.end(), [&](std::int64_t n) { return n == *args; });
        const bool by_number = off.bytes > 0 && nxt->mnemonic == "add";
        const bool at_end = off.bytes == 0 && at_leave && removes && removes(*key) == 0 && entry_is_clear && !saves_before(k);
        const bool counted = args && !put_away && (took > 0 ? as_taken_off || entry_is_clear : by_number ? as_taken_off : at_end);
        // (the first call's: COMMDLG's 3:00EE)
        const bool more_at_entry = args && pushed && *pushed >= 0 && *pushed < *args && !entry_is_clear &&
                                   std::none_of(ins.begin(), ins.begin() + static_cast<std::ptrdiff_t>(k), [](const Insn& p) { return p.is_call; });
        out.push_back({*callee, std::move(off), pushed, at_leave, counted ? on_ways : std::set<std::int64_t>{}, more_at_entry});
    }
    return out;
}

// ---- the two modules -------------------------------------------------------------------------------------------------

Place place_of(std::uint32_t address) {
    const std::int64_t selector_step = static_cast<std::int64_t>(address >> 16) - static_cast<std::int64_t>(kFirstSelector);
    return {floor_div<std::int64_t>(selector_step, 8) + 1, address & 0xFFFF};
}

DescribedFacts parse_description(std::string_view description) {
    DescribedFacts facts;
    for (const std::string_view line : text::lines(description)) {
        const std::vector<std::string_view> p = text::split(line, '\t');
        if (p.size() < 3 || (p[0] != "X" && p[0] != "F"))
            continue;
        const auto address = text::parse_int<std::uint32_t>(p[1], 16);
        if (!address)
            continue;
        facts.names[*address] = std::string(p[2]);
        if (p.size() > 3) {
            // (a count: a negative one says the function's is not known)
            if (const auto pop = parse_signed(p[3]); pop && p[3].find_first_not_of("-0123456789") == std::string_view::npos)
                facts.pops[*address] = *pop >= 0 ? std::optional<std::int64_t>(*pop) : std::nullopt;
        }
    }
    return facts;
}

namespace {

// removes(key) for `calls`: what the callee at a call's target removes, as described -- or, one the describer did not
// find (the build's functions are found as the original's are, and not all of them: USER's sub_1_2293 rebuilt at 1:5810
// was not, and every call to it "took none"), as its own nearest return says.
Removes removes_of(const Described& d, const DescribedFacts& facts) {
    return [&d, &facts](const CalleeKey& key) -> std::optional<std::int64_t> {
        const bool far = std::holds_alternative<FarCall>(key);
        const std::uint32_t va = far ? std::get<FarCall>(key).address
                                     : address_of(std::get<NearCall>(key).segment, std::get<NearCall>(key).offset);
        if (const auto it = facts.pops.find(va); it != facts.pops.end())
            return it->second.value_or(-1);   // (described, and what it removes not known)
        const Place where = place_of(va);
        if (where.segment <= 0 || !d.returns)
            return std::nullopt;
        const auto img = d.images.find(static_cast<unsigned>(where.segment));
        if (img == d.images.end())
            return std::nullopt;
        return d.returns(img->second, where.offset, far);
    };
}

// A link map's symbols: for each segment (in the order the map first names them), its (offset, name) pairs, sorted.
struct MapSymbols {
    std::vector<std::pair<std::int64_t, std::vector<std::pair<std::uint32_t, std::string>>>> by_segment;
    std::map<Place, std::string> at;   // (segment, offset) -> name; the later of two at one place wins
};

// Without the linker's decoration: "@n" at the end (the stack bytes of a __stdcall name), then a leading "_".
std::string_view undecorated(std::string_view name) {
    if (const std::size_t at = name.rfind('@'); at != std::string_view::npos && at + 1 < name.size() &&
                                                 name.find_first_not_of("0123456789", at + 1) == std::string_view::npos)
        name = name.substr(0, at);
    if (name.starts_with('_'))
        name.remove_prefix(1);
    return name;
}

// One line of the map: "ssss:oooo<non-space>*<spaces>name<spaces>", everything hex.
std::optional<std::tuple<std::int64_t, std::uint32_t, std::string>> map_line(std::string_view line) {
    if (line.size() < 10 || line[4] != ':')
        return std::nullopt;
    const auto segment = text::parse_int<std::int64_t>(line.substr(0, 4), 16);
    const auto offset = text::parse_int<std::uint32_t>(line.substr(5, 4), 16);
    if (!segment || !offset)
        return std::nullopt;
    const std::string_view rest = text::rtrim(line.substr(9));
    const std::vector<std::string_view> tokens = text::split_ws(rest);
    // "ssss:oooo" then optional attached text (a "+" flag), then spaces, then the name, and nothing after it
    std::string_view name;
    if (rest.empty())
        return std::nullopt;
    if (text::is_space(rest.front())) {
        if (tokens.size() != 1)
            return std::nullopt;
        name = tokens[0];
    } else {
        if (tokens.size() != 2)
            return std::nullopt;
        name = tokens[1];
    }
    return std::make_tuple(*segment, *offset, std::string(undecorated(name)));
}

MapSymbols read_map(std::string_view link_map) {
    MapSymbols out;
    std::map<std::int64_t, std::size_t> index;   // segment -> its place in by_segment (lookup only)
    for (const std::string_view line : text::lines(link_map)) {
        const auto parsed = map_line(line);
        if (!parsed)
            continue;
        const auto& [segment, offset, name] = *parsed;
        const auto [it, fresh] = index.try_emplace(segment, out.by_segment.size());
        if (fresh)
            out.by_segment.push_back({segment, {}});
        out.by_segment[it->second].second.emplace_back(offset, name);
    }
    for (auto& [segment, list] : out.by_segment) {
        std::sort(list.begin(), list.end());
        for (const auto& [offset, name] : list)
            out.at[{segment, offset}] = name;
    }
    return out;
}

std::string list_text(const std::set<TakenOff>& taken) {
    std::string out = "[";
    for (const TakenOff& t : taken)
        out += std::format("{}{}", out.size() > 1 ? ", " : "", t.text());
    return out + "]";
}

std::string list_text(const std::set<std::int64_t>& values) {
    std::string out = "[";
    for (std::int64_t v : values)
        out += std::format("{}{}", out.size() > 1 ? ", " : "", v);
    return out + "]";
}

}  // namespace

std::map<std::string, std::string> mismatches(const Described& original, const Described& built, std::string_view link_map,
                                              std::span<const std::string> names, const std::map<std::string, std::size_t>& lengths) {
    DescribedFacts facts_o = parse_description(original.description);
    DescribedFacts facts_u = parse_description(built.description);
    platforms::DecoderSet decoders;
    const platforms::Decoder& cs = decoders.get(platforms::Arch::X86, 16, true);

    // The original's functions: where each starts and ends, by name; and the name at each place.
    std::map<std::int64_t, std::vector<std::uint32_t>> starts;   // segment -> offsets, sorted
    for (const auto& [va, name] : original.names) {
        const Place w = place_of(va);
        starts[w.segment].push_back(w.offset);
    }
    for (auto& [segment, offsets] : starts)
        std::sort(offsets.begin(), offsets.end());
    struct Extent {
        std::int64_t segment;
        std::uint32_t offset, end;
    };
    std::map<std::string, Extent> original_fn;   // lookup only
    std::map<Place, std::string> original_at;
    for (const auto& [va, name] : original.names) {
        const Place w = place_of(va);
        const std::vector<std::uint32_t>& offsets = starts.at(w.segment);
        const auto later = std::upper_bound(offsets.begin(), offsets.end(), w.offset);
        std::uint32_t end = 0;
        if (later != offsets.end()) {
            end = *later;
        } else if (const auto img = original.images.find(static_cast<unsigned>(w.segment));
                   w.segment > 0 && img != original.images.end()) {
            end = static_cast<std::uint32_t>(img->second.size());
        }
        original_fn[name] = {w.segment, w.offset, end};
        original_at[w] = name;
    }
    const auto original_name = [&](const CalleeKey& key) -> std::optional<std::string> {
        if (const auto* far = std::get_if<FarCall>(&key)) {
            if (const auto it = facts_o.names.find(far->address); it != facts_o.names.end())
                return it->second;
            if (const auto it = original.names.find(far->address); it != original.names.end())
                return it->second;
            return std::nullopt;
        }
        const NearCall& n = std::get<NearCall>(key);
        const auto it = original_at.find(Place{n.segment, n.offset});
        return it == original_at.end() ? std::nullopt : std::optional<std::string>(it->second);
    };

    const MapSymbols symbols = read_map(link_map);
    const auto built_name = [&](const CalleeKey& key) -> std::optional<std::string> {
        if (const auto* far = std::get_if<FarCall>(&key)) {
            // (the build's own map first: the describer names a function of the build by where it is in the build --
            // SETUPX's allocator sub_24_0F1E was "sub_24_052E" there, no call to it compared, and sub_3_7E58 calling it
            // with no size was never seen. An import has no place in the map: its name is the describer's)
            if (const auto it = symbols.at.find(place_of(far->address)); it != symbols.at.end())
                return it->second;
            if (const auto it = facts_u.names.find(far->address); it != facts_u.names.end())
                return it->second;
            return std::nullopt;
        }
        const NearCall& n = std::get<NearCall>(key);
        const auto it = symbols.at.find(Place{n.segment, n.offset});
        return it == symbols.at.end() ? std::nullopt : std::optional<std::string>(it->second);
    };

    // (what a function of another module removes is a guess where that module is not there, made from what its callers here push, for each of the two modules by itself:
    // MNMTDDN's UT_READPROFINT removed sixteen bytes in the original and eighteen in the build, a local's room counted. It is one function: what they do not agree on is
    // not known)
    std::map<std::string, std::set<std::optional<std::int64_t>>> imports;
    for (const DescribedFacts* facts : {&facts_o, &facts_u})
        for (const auto& [address, removed] : facts->pops)
            if (address >= kFirstImport) imports[facts->names.at(address)].insert(removed);
    for (DescribedFacts* facts : {&facts_o, &facts_u})
        for (auto& [address, removed] : facts->pops)
            if (address >= kFirstImport && imports.at(facts->names.at(address)).size() > 1) removed.reset();
    const Removes removes_o = removes_of(original, facts_o);
    const Removes removes_u = removes_of(built, facts_u);
    const std::set<std::string_view> wanted(names.begin(), names.end());
    std::map<std::string, std::string> out;

    for (const auto& [segment, list] : symbols.by_segment) {
        const auto built_image = built.images.find(static_cast<unsigned>(segment));
        const ByteView image = built_image == built.images.end() ? ByteView{} : ByteView(built_image->second);
        for (std::size_t k = 0; k < list.size(); ++k) {
            const auto& [offset, name] = list[k];
            const auto fn = original_fn.find(name);
            if (!wanted.contains(name) || fn == original_fn.end())
                continue;
            // (not past its own object: what is linked behind it may have no name. SYSDETMG's 5:4866 was given the calls of a piece of the original's
            // instructions that no function known holds, and "took off 14 bytes" after one of them)
            const std::size_t next = k + 1 < list.size() ? list[k + 1].first : image.size();
            const auto length = lengths.find(name);
            const std::size_t hi = length == lengths.end() ? next : std::min(next, offset + length->second);
            const Extent& o = fn->second;
            const ByteView original_image = [&] {
                const auto it = original.images.find(static_cast<unsigned>(o.segment));
                return o.segment > 0 && it != original.images.end() ? ByteView(it->second) : ByteView{};
            }();

            std::map<std::string, std::set<TakenOff>> a, b;     // callee -> what the caller takes off after it
            std::map<std::string, std::set<std::int64_t>> pa, pb;   // callee -> the argument bytes pushed for it
            std::map<std::string, std::set<std::int64_t>> each_a, each_b;   // callee -> the same on each way to each call
            std::set<std::string> uncertain;                                // (the callees with a call where that is not known)
            const auto each_way = [&uncertain](std::map<std::string, std::set<std::int64_t>>& each, const Call& c) {
                if (c.on_each_way.empty()) uncertain.insert(c.callee);
                each[c.callee].insert(c.on_each_way.begin(), c.on_each_way.end());
            };
            for (const Call& c : calls(cs, original_image, static_cast<unsigned>(o.segment), o.offset, o.end, original_name,
                                       removes_o)) {
                TakenOff t = c.at_leave ? TakenOff{TakenOff::Kind::Leave, 0, {}} : c.taken_off;
                a[c.callee].insert(std::move(t));
                each_way(each_a, c);
                // (at-least counts, negative, say too little to compare)
                if (c.pushed && *c.pushed >= 0 && !c.more_at_entry)
                    pa[c.callee].insert(*c.pushed);
            }
            for (const Call& c : calls(cs, image, static_cast<unsigned>(segment), offset, hi, built_name, removes_u)) {
                TakenOff t = c.at_leave ? TakenOff{TakenOff::Kind::Leave, 0, {}} : c.taken_off;
                b[c.callee].insert(std::move(t));
                each_way(each_b, c);
                if (c.pushed && *c.pushed >= 0 && !c.more_at_entry)   // (ours counted from a join: not compared)
                    pb[c.callee].insert(*c.pushed);
            }

            for (const auto& [callee, taken_a] : a) {
                const auto in_b = b.find(callee);
                if (in_b == b.end())
                    continue;
                const std::set<TakenOff>& taken_b = in_b->second;
                if (is_in_registers(callee)) {
                    out[name] = std::format("it calls {}, which takes its arguments in registers", callee);
                    break;
                }
                // (before a LEAVE: whatever was taken off)
                const auto without_leave = [](const std::set<TakenOff>& s) {
                    std::set<TakenOff> r;
                    for (const TakenOff& t : s)
                        if (t.kind != TakenOff::Kind::Leave)
                            r.insert(t);
                    return r;
                };
                const std::set<TakenOff> ta = without_leave(taken_a), tb = without_leave(taken_b);
                // (a side with a call before its LEAVE took off there what is not seen: the other side's amounts it lacks may be that one's)
                const bool leave_a = ta.size() != taken_a.size(), leave_b = tb.size() != taken_b.size();
                const bool explained = (leave_b && std::includes(ta.begin(), ta.end(), tb.begin(), tb.end())) ||
                                       (leave_a && std::includes(tb.begin(), tb.end(), ta.begin(), ta.end())) || (leave_a && leave_b);
                if (!ta.empty() && !tb.empty() && ta != tb && !explained) {
                    out[name] = std::format("after calling {} the original takes off {} bytes, ours {}", callee,
                                            list_text(taken_a), list_text(taken_b));
                    break;
                }
                // (way by way where every one is known on both sides: DSKMAINT's 3:0664 gives wsprintf twelve bytes in one branch and fourteen in the other, its C
                // fourteen in both, and all of them together were "fourteen" on both sides. Which numbers there are, not how often: each compiler joins and repeats
                // calls in its own way)
                if (callee != kThroughPointer && !uncertain.contains(callee) && each_a[callee] != each_b[callee]) {
                    out[name] = std::format("it pushes {} argument bytes for {}, the original {}", list_text(each_b[callee]), callee, list_text(each_a[callee]));
                    break;
                }
                // (and fewer argument bytes pushed than the original pushes: SUWIN's sub_8_0634 gave sub_8_0A6A one near
                // pointer for its two far ones -- the second, a 260-byte buffer the caller never reads, dropped -- and a
                // path was written over its frame)
                // (or more: a call is the callee's, the same bytes from any caller -- unless the callee takes a varying
                // number, `...`, as wsprintf does)
                const auto push_a = pa.find(callee), push_b = pb.find(callee);
                if (push_a != pa.end() && push_b != pb.end() && !push_a->second.empty() && !push_b->second.empty()) {
                    const std::set<std::int64_t>& sa = push_a->second;
                    const std::set<std::int64_t>& sb = push_b->second;
                    const bool fewer = *sb.rbegin() < *sa.begin();
                    const bool other = sa != sb && sa.size() == 1 && sb.size() == 1 && !is_variadic(callee) && callee != kThroughPointer;
                    if (fewer || other) {
                        out[name] = std::format("it pushes {} argument bytes for {}, the original {}", list_text(sb),
                                                callee, list_text(sa));
                        break;
                    }
                }
            }
        }
    }
    return out;
}

std::map<std::string, std::size_t> lengths_in_objects(const std::filesystem::path& folder) {
    std::map<std::string, std::size_t> out;
    if (!std::filesystem::is_regular_file(folder / "m.lnk")) return out;
    const std::string link = fs::read_text(folder / "m.lnk");
    for (const std::string_view raw : text::lines(link)) {
        const std::string_view line = text::trim(raw);
        if (!line.starts_with("file ") || !line.ends_with(".obj")) continue;
        const std::filesystem::path file = folder / std::string(line.substr(5));
        if (!std::filesystem::is_regular_file(file)) continue;
        const formats::omf::Object object = formats::omf::read(fs::read_file(file));
        for (const formats::omf::Public& p : object.publics)
            for (const formats::omf::SegDef& s : object.segdefs)
                if (p.segment == s.name && p.offset < s.length) out.try_emplace(std::string(undecorated(p.name)), static_cast<std::size_t>(s.length - p.offset));
    }
    return out;
}

std::map<std::string, std::string> mismatches(const Describer& describe, const std::filesystem::path& original,
                                              const std::filesystem::path& folder, const std::filesystem::path& image,
                                              std::span<const std::string> names) {
    const Described o = describe(original);
    const Described u = describe(image);   // (a build made again: the same)
    const std::filesystem::path map = folder / "m.map";
    if (!std::filesystem::is_regular_file(map))
        return {};
    return mismatches(o, u, fs::read_text(map), names, lengths_in_objects(folder));
}

}  // namespace cb::verify::gate16::contract16
