// verify/gate16/pointer_calls16.cpp -- see pointer_calls16.hpp.
#include "verify/gate16/pointer_calls16.hpp"

#include <algorithm>
#include <format>
#include <tuple>

#include "core/text.hpp"

namespace cb::verify::gate16 {

namespace dsc = decompile::describe;
namespace w16 = emulate::windows16;
using dsc::Insn;

namespace {

bool is_call(const Insn& i) { return i.mn == "call" || i.mn == "lcall"; }
bool is_return(const Insn& i) { return i.mn.starts_with("ret") || i.mn.starts_with("iret"); }
bool through_pointer(const Insn& i) { return is_call(i) && !i.operands.empty() && i.operands[0].kind != dsc::OperandKind::Immediate; }
std::uint32_t pushed(const Insn& i) { return !i.bytes.empty() && i.bytes[0] == 0x66 ? 2 : 1; }

// The words `add sp, n` takes off (less than 0: `sub sp, n`, or an n that is negative, makes room).
std::optional<std::int32_t> taken_off(const Insn& i) {
    if ((i.mn != "add" && i.mn != "sub") || !i.op_str.starts_with("sp, ") || i.operands.size() < 2 || i.operands[1].kind != dsc::OperandKind::Immediate) return std::nullopt;
    const std::int32_t n = static_cast<std::int16_t>(i.operands[1].imm & 0xFFFF);
    return (i.mn == "add" ? n : -n) / 2;
}

// The `n` of a place [bp - n] an instruction names, 0 when it names none.
std::uint32_t below_bp(const Insn& i) {
    const std::size_t at = i.op_str.find("[bp - ");
    if (at == std::string::npos) return 0;
    const std::size_t from = at + 6, end = i.op_str.find(']', from);
    std::string_view number = std::string_view(i.op_str).substr(from, end - from);
    const bool hex = number.starts_with("0x");
    return text::parse_int<std::uint32_t>(hex ? number.substr(2) : number, hex ? 16 : 10).value_or(0);
}

bool is_scratch(std::string_view r) { return r == "ax" || r == "bx" || r == "cx" || r == "dx"; }
bool is_kept(std::string_view r) { return r == "si" || r == "di" || r == "ds"; }

struct Frame {
    bool framed = false;
    bool clear = true;            // a `leave` goes back over locals and registers popped before, no more
    std::uint32_t locals = 0;     // the words below BP that stay there to the end, without the registers put away under them
};

// Where each instruction stands.
std::map<std::int64_t, std::size_t> index_of(const std::vector<Insn>& body) {
    std::map<std::int64_t, std::size_t> out;
    for (std::size_t k = 0; k < body.size(); ++k) out.emplace(body[k].address, k);
    return out;
}

// The instructions the function comes to from its start. What lies between its last return and the next name can be another function's, with a frame of its own.
std::vector<bool> reached(const std::vector<Insn>& body, const std::map<std::int64_t, std::size_t>& index, const std::set<std::int64_t>& cases) {
    std::vector<bool> out(body.size(), false);
    std::vector<std::size_t> open{0};
    const auto to_place = [&](std::int64_t at) {
        if (const auto it = index.find(at); it != index.end()) open.push_back(it->second);
    };
    while (!open.empty()) {
        std::size_t k = open.back();
        open.pop_back();
        for (; k < body.size() && !out[k]; ++k) {
            const Insn& i = body[k];
            out[k] = true;
            if (is_return(i)) break;
            if (!i.in_group(dsc::kGroupJump)) continue;
            if (i.imm_first()) to_place(i.first_imm() & 0xFFFF);
            else if (cases.empty()) return std::vector<bool>(body.size(), true);   // (a table nobody read)
            else std::ranges::for_each(cases, to_place);
            if (i.mn == "jmp" || i.mn == "ljmp") break;
        }
    }
    return out;
}

// The frame the function's start makes: what it does up to its first jump, or the first call that is not the stack probe.
Frame frame_of(const std::vector<Insn>& body, const std::vector<bool>& own, const std::function<CalledAt(const Insn&)>& called) {
    Frame out;
    std::uint32_t depth = 0;
    std::optional<std::uint32_t> ax;
    bool begun = false;   // (something was stored: room made now is a call's)
    std::set<std::string, std::less<>> written, kept;
    for (const Insn& i : body) {
        if (i.in_group(dsc::kGroupJump) || is_return(i)) break;
        if (is_call(i)) {
            if (through_pointer(i) || !called(i).makes_room || !ax) break;
            depth += (*ax + 1) / 2;
            out.locals = depth;
            kept.clear();
            continue;
        }
        if (i.op_str == "bp, sp" && i.mn == "mov") {
            out.framed = true;
            depth = 0;
        } else if (i.mn == "enter") {
            out.framed = true;
            depth = out.locals = static_cast<std::uint32_t>(i.first_imm() & 0xFFFF) / 2;
        } else if (i.mn == "push") {
            depth += pushed(i);
            // (a register nothing was put in yet: room for a local, or an argument that came in it)
            if (is_scratch(i.op_str) && !written.contains(i.op_str)) out.locals = depth;
            else if (is_kept(i.op_str)) kept.insert(i.op_str);
        } else if (i.mn == "pop") {
            depth -= std::min(depth, pushed(i));
        } else if (const auto n = taken_off(i)) {
            if (begun || *n > 0) break;
            depth += static_cast<std::uint32_t>(-*n);
            out.locals = depth;
            kept.clear();
        } else if (!i.operands.empty() && i.operands[0].kind == dsc::OperandKind::Memory) {
            begun = true;
        }
        if (i.mn == "mov" && i.op_str.starts_with("ax, ") && i.operands.size() > 1)
            ax = i.operands[1].kind == dsc::OperandKind::Immediate ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(i.operands[1].imm & 0xFFFF)) : std::nullopt;
        if (i.mn != "push") written.insert(i.op_str.substr(0, i.op_str.find(',')));
    }
    for (std::size_t k = 0; k < body.size(); ++k) {
        const Insn& i = body[k];
        const std::uint32_t n = own[k] ? below_bp(i) : 0;
        if (n == 0 || i.op_str.starts_with("sp, ")) continue;
        const std::string_view to = std::string_view(i.op_str).substr(0, i.op_str.find(','));
        if (i.mn == "mov" && is_kept(to)) {   // (a register given back from under the locals, without a pop)
            if ((n + 1) / 2 > out.locals && kept.contains(to)) out.clear = false;
        } else {
            out.locals = std::max(out.locals, (n + 1) / 2);
        }
    }
    return out;
}

// A way on from a call: what it pushed and has not taken off, and what it took off of what was there before.
struct Way {
    std::size_t at = 0;
    std::uint32_t since = 0, before = 0;
    bool given = false;      // (the call's result is among the words pushed)
    std::uint8_t step = 0;   // (0: nothing was pushed or popped since the call; 1: words popped in registers that hold nothing; 2: more)
    std::uint32_t cleaned = 0;
    auto operator<=>(const Way&) const = default;
};

struct End {
    std::uint32_t left = 0, cleaned = 0;
    auto operator<=>(const End&) const = default;
};

}  // namespace

PointerCalls::PointerCalls(const std::vector<Insn>& body, const std::function<CalledAt(const Insn&)>& called, const std::set<std::int64_t>& cases) {
    if (std::none_of(body.begin(), body.end(), through_pointer)) return;
    const std::map<std::int64_t, std::size_t> index = index_of(body);
    const Frame frame = frame_of(body, reached(body, index, cases), called);
    framed_ = frame.framed;
    const auto after_cs = [&](std::size_t k) { return k > 0 && body[k - 1].mn == "push" && body[k - 1].op_str == "cs" && !body[k].bytes.empty() && body[k].mn == "call"; };
    const auto cleaned_after = [&](std::size_t k) { return k + 1 < body.size() && taken_off(body[k + 1]).value_or(0) > 0; };

    for (std::size_t site = 0; site < body.size(); ++site) {
        if (!through_pointer(body[site])) continue;
        constexpr std::size_t kMostWays = 4096;
        constexpr std::uint32_t kMostWords = 64;
        std::set<Way> seen;
        std::vector<Way> open;
        std::set<End> ends;
        const auto go = [&](const Way& w) {
            if (w.at < body.size() && w.since <= kMostWords && w.before <= 4 * kMostWords && seen.size() < kMostWays && seen.insert(w).second) open.push_back(w);
        };
        go({site + 1});
        while (!open.empty()) {
            Way w = open.back();
            open.pop_back();
            const std::size_t k = w.at;
            const Insn& i = body[k];
            const auto take = [&w](std::uint32_t n) {
                const std::uint32_t own = std::min(n, w.since);
                w.since -= own;
                w.before += n - own;
                if (w.since == 0) w.given = false;
            };
            w.at = k + 1;
            if (is_return(i)) {
                if (!framed_ && w.since == 0) ends.insert({w.before, w.cleaned});
                continue;
            }
            if (i.mn == "lea" && i.op_str.starts_with("sp, ")) {   // (back to the registers put away, which lie over the locals or under them)
                if (const std::uint32_t n = below_bp(i); framed_ && n != 0 && n % 2 == 0) ends.insert({std::max(frame.locals, n / 2) + w.before, w.cleaned});
                continue;
            }
            if (i.mn == "leave" || (i.mn == "mov" && i.op_str == "sp, bp")) {
                if (framed_ && frame.clear) ends.insert({frame.locals + w.before, w.cleaned});
                continue;
            }
            if (i.in_group(dsc::kGroupJump)) {
                if (i.imm_first()) {
                    Way there = w;
                    if (const auto to = index.find(i.first_imm() & 0xFFFF); to != index.end()) there.at = to->second, go(there);
                } else {
                    for (const std::int64_t to : cases) {
                        Way there = w;
                        if (const auto at = index.find(to); at != index.end()) there.at = at->second, go(there);
                    }
                }
                if (i.mn != "jmp" && i.mn != "ljmp") go(w);
                continue;
            }
            if (is_call(i)) {
                w.step = 2;
                if (after_cs(k)) take(1);   // (the return address's half, which the callee takes)
                const std::optional<std::uint32_t> removes = through_pointer(i) ? std::nullopt : called(i).removes;
                if (removes) {
                    take(*removes);
                } else if (!cleaned_after(k)) {
                    // (another callee nobody knows takes what was pushed for it. With the result of this one among that, what was pushed before can be its, too)
                    if (!through_pointer(i) || w.given) continue;
                    take(w.since);
                }
                go(w);
                continue;
            }
            if (i.mn == "push" || i.mn == "pushf") {
                w.step = 2;
                w.since += i.mn == "push" ? pushed(i) : 1;
                w.given = w.given || i.op_str == "ax" || i.op_str == "dx" || i.op_str == "eax";
            } else if (i.mn == "pop" || i.mn == "popf") {
                if (framed_ && i.op_str == "bp" && w.since == 0) {   // (the frame's end, without a `leave`)
                    ends.insert({w.before, w.cleaned});
                    continue;
                }
                if (w.step < 2 && is_scratch(i.op_str)) w.step = 1, w.cleaned += pushed(i);
                else w.step = 2;
                take(i.mn == "pop" ? pushed(i) : 1);
            } else if (const auto n = taken_off(i)) {
                if (w.step == 0 && *n > 0) w.cleaned = static_cast<std::uint32_t>(*n);
                w.step = 2;
                if (*n > 0) take(static_cast<std::uint32_t>(*n));
                else w.since += static_cast<std::uint32_t>(-*n);   // (room for a structure passed by value)
            } else if (i.mn.starts_with("pusha") || i.mn.starts_with("popa") || i.mn.starts_with("int3") || i.mn == "hlt" ||
                       (i.op_str.starts_with("sp, ") && i.mn != "cmp" && i.mn != "test")) {
                continue;   // (not followed)
            }
            go(w);
        }
        Site& s = sites_[static_cast<std::uint32_t>(body[site].address)];
        s.half = after_cs(site);
        if (ends.size() != 1 || seen.size() >= kMostWays) continue;
        s.known = true;
        s.left = ends.begin()->left;
        s.cleaned = ends.begin()->cleaned;
    }
}

std::set<std::uint32_t> PointerCalls::places() const {
    std::set<std::uint32_t> out;
    for (const auto& [at, site] : sites_) out.insert(at);
    return out;
}

std::optional<std::size_t> PointerCalls::words(const w16::PointerCall& call) const {
    const auto it = sites_.find(call.at);
    if (it == sites_.end() || !it->second.known) return std::nullopt;
    const Site& s = it->second;
    const std::uint32_t bytes = framed_ ? (call.bp - call.sp) & 0xFFFFu : call.below_entry;
    const std::uint32_t there = bytes / 2, off = s.left + (s.half ? 1u : 0u);
    if (bytes % 2 != 0 || there < off) return std::nullopt;
    const std::size_t taken = there - off;
    const std::size_t count = taken == 0 ? s.cleaned : taken;
    return count <= call.words.size() ? std::optional<std::size_t>(count) : std::nullopt;
}

namespace {

// The calls through a pointer, those between the same two other calls together.
std::map<std::size_t, std::vector<std::size_t>> between_calls(const std::vector<PointedCall>& calls) {
    std::map<std::size_t, std::vector<std::size_t>> out;
    for (std::size_t k = 0; k < calls.size(); ++k) out[calls[k].calls_before].push_back(k);
    return out;
}

// The calls of the two that are the same one and can be compared: both are known to hand on so many words.
std::vector<std::pair<std::size_t, std::size_t>> pairs(const std::vector<PointedCall>& original, const std::vector<PointedCall>& ours) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    const auto theirs = between_calls(original), mine = between_calls(ours);
    for (const auto& [before, group] : theirs) {
        const auto other = mine.find(before);
        if (other == mine.end() || other->second.size() != group.size()) continue;   // (which of them is which is not known)
        for (std::size_t k = 0; k < group.size(); ++k)
            if (original[group[k]].words && ours[other->second[k]].words) out.emplace_back(group[k], other->second[k]);
    }
    return out;
}

}  // namespace

std::optional<std::string> pointed_difference(const std::vector<PointedCall>& original, const std::vector<PointedCall>& ours, const std::set<PointedWord>& unsaid) {
    for (const auto& [x, y] : pairs(original, ours)) {
        const std::vector<std::string>&a = *original[x].words, &b = *ours[y].words;
        const std::string which = std::format("calls through a pointer: number {}", x + 1);
        if (a.size() != b.size()) return std::format("{} is handed {} words by the original, {} by ours", which, a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i)
            if (a[i] != b[i] && !unsaid.contains({x, i})) return std::format("{} is handed {} as argument {} from the last, the original {}", which, b[i], i + 1, a[i]);
    }
    return std::nullopt;
}

std::set<std::uint32_t> pointed_compared(const std::vector<PointedCall>& original, const std::vector<PointedCall>& ours) {
    std::set<std::uint32_t> out;
    for (const auto& [x, y] : pairs(original, ours)) out.insert(original[x].at);
    return out;
}

void add_unsaid(std::set<PointedWord>& unsaid, const std::vector<PointedCall>& original, const std::vector<PointedCall>& again) {
    for (std::size_t k = 0; k < original.size() && k < again.size(); ++k) {
        const auto &a = original[k].words, &b = again[k].words;
        if (!a || !b || a->size() != b->size() || original[k].calls_before != again[k].calls_before) continue;
        for (std::size_t i = 0; i < a->size(); ++i)
            if ((*a)[i] != (*b)[i]) unsaid.emplace(k, i);
    }
}

}  // namespace cb::verify::gate16
