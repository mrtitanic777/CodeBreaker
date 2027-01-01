// build/module_scan.cpp -- the passes over the original's instructions that decide which functions of a 16-bit module cannot
// be rebuilt from C: C has no way to say what the original does with a register, with DS or with a pointer to code.

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "build/module_internal.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/regex.hpp"
#include "core/text.hpp"
#include "core/ascii.hpp"
#include "decompile/describe.hpp"

namespace cb::build::module::internal {

namespace desc = decompile::describe;

namespace {

bool is_ax(std::uint16_t reg) {
    const std::string name = desc::register_name16(reg);
    return name == "ah" || name == "al" || name == "ax" || name == "eax";
}

// The registers a C function's text reads as they come in, by the whole register they are part of.
const std::map<std::string, std::string, std::less<>>& whole_register() {
    static const std::map<std::string, std::string, std::less<>> m = {
        {"al", "a"}, {"ah", "a"}, {"ax", "a"}, {"eax", "a"}, {"bl", "b"}, {"bh", "b"}, {"bx", "b"}, {"ebx", "b"}, {"cl", "c"}, {"ch", "c"},
        {"cx", "c"}, {"ecx", "c"}, {"dl", "d"}, {"dh", "d"}, {"dx", "d"}, {"edx", "d"}, {"si", "si"}, {"esi", "si"}, {"di", "di"}, {"edi", "di"}};
    return m;
}

// The text before the first comma of an instruction's operands, trimmed: the register it writes.
std::string first_operand(std::string_view op_str) {
    return std::string(text::trim(op_str.substr(0, op_str.find(','))));
}

}  // namespace

// Whether a function's instructions load DS and do not put it back: a `mov ds, x` from anything but a copy taken of DS (`mov dx, ds`),
// with no `pop ds` or restoring `mov ds` after it. `own_data_loads`: the addresses of the `mov ax, imm` instructions whose immediate
// the loader fixes to the module's own automatic data segment -- `mov ax, DGROUP / mov ds, ax` (USER's sub_1_5D4F, which every USER
// function that calls it has already done): the caller's DS is that segment already, so nothing is left changed.
bool leaves_ds(const std::vector<desc::Insn>& ins, const std::set<std::int64_t>& own_data_loads) {
    std::set<std::string> saved;
    bool changed = false;
    std::optional<bool> at_return;
    bool ax_is_own_data = false;
    for (const desc::Insn& x : ins) {
        const bool copy_of_ds = x.mn == "mov" && x.op_str.size() > 4 && x.op_str.ends_with(", ds") &&
                                x.op_str.find(',') == x.op_str.size() - 4;   // (a register, or a place in its frame: NETDI's 27:03EC)
        if (x.mn == "mov" && x.op_str.starts_with("ax,") && own_data_loads.contains(x.address)) {
            ax_is_own_data = true;
            continue;
        }
        if (copy_of_ds) {
            saved.insert(x.op_str.substr(0, x.op_str.find(',')));
        } else if (x.mn == "mov" && x.op_str.starts_with("ds,")) {
            const std::string_view source = text::trim(std::string_view(x.op_str).substr(x.op_str.find(',') + 1));
            changed = !saved.contains(std::string(source)) && !(ax_is_own_data && source == "ax");
        } else if (x.mn == "pop" && x.op_str == "ds") {
            changed = false;
        } else if (x.mn == "lds") {
            changed = true;
        }
        if (x.mn != "push" && first_operand(x.op_str) == "ax") ax_is_own_data = false;   // (any other write of AX)
        if (x.mn == "call" || x.mn == "lcall") ax_is_own_data = false;
        if (x.mn == "ret" || x.mn == "retf") at_return = changed;
    }
    return at_return.value_or(changed);   // (what lies after its last return -- a table, another's start -- is not its own)
}

// The same question answered along the ways through the function, from `start` to every return: read from top to bottom, the numbers of a jump
// table are taken for instructions and the `pop ds` behind it is lost (USER's 1:5D4F, OLECLI's 4:28A8: `jmp cs:[bx+table]`), and a start that
// jumps into the code of the function behind it (SETUPX's 1:05B8) never comes to its own return. Nothing where a way cannot be followed.
std::optional<bool> leaves_ds_on_a_way(ByteView code, std::uint32_t start, const std::set<std::int64_t>& own_data_loads) {
    struct Way {
        std::int64_t at = 0;
        bool changed = false;
        bool ax_is_own_data = false;
        std::set<std::string> saved;   // (where a copy of the caller's DS is: a register, or a place in the frame)
        std::string pushed;            // (what the instruction before this one pushed)
    };
    std::set<std::string> seen;
    std::set<std::int64_t> known;   // (where its jumps go: a jump table ends before the first of them behind it)
    std::vector<Way> work{{static_cast<std::int64_t>(start), false, false, {}, {}}};
    bool returns = false, left = false;
    while (!work.empty()) {
        Way way = std::move(work.back());
        work.pop_back();
        for (;;) {
            std::string state = std::format("{:x}{}{}{}", way.at, way.changed ? "c" : "-", way.ax_is_own_data ? "o" : "-", way.pushed);
            for (const std::string& place : way.saved) state += "|" + place;
            if (!seen.insert(std::move(state)).second) break;
            if (seen.size() > 20000 || way.at < 0 || way.at >= static_cast<std::int64_t>(code.size())) return std::nullopt;
            const std::size_t from = static_cast<std::size_t>(way.at);
            const std::vector<desc::Insn> here = desc::decode16(code.subspan(from, std::min<std::size_t>(16, code.size() - from)), static_cast<std::uint32_t>(way.at), true);
            if (here.empty()) return std::nullopt;
            const desc::Insn& x = here.front();
            const std::string first = first_operand(x.op_str);
            const std::string second = x.op_str.find(',') == std::string::npos ? std::string() : std::string(text::trim(std::string_view(x.op_str).substr(x.op_str.find(',') + 1)));
            const std::string pushed = std::exchange(way.pushed, {});
            const auto forget = [&](std::string_view name) {   // (a register written: no copy any more, nor its halves' whole)
                const auto whole = whole_register().find(name);
                if (whole == whole_register().end()) {
                    way.saved.erase(std::string(name));
                    return;
                }
                for (const auto& [part, of] : whole_register())
                    if (of == whole->second) way.saved.erase(part);
            };
            if (x.mn == "ret" || x.mn == "retf" || x.mn == "iret") {
                returns = true;
                left = left || way.changed;
                break;
            }
            if (x.mn == "ljmp" || x.mn == "hlt") return std::nullopt;   // (on into another function)
            if (x.mn == "jmp" && !x.imm_first()) {
                // (jmp cs:[bx+table]: near offsets, up to the first place one of them goes to)
                const desc::Operand* m = x.operands.empty() || x.operands[0].kind != desc::OperandKind::Memory ? nullptr : &x.operands[0];
                if (m == nullptr || x.op_str.find("cs:") == std::string::npos || m->base == 0) return std::nullopt;
                std::size_t row = static_cast<std::size_t>(m->disp & 0xFFFF), last = code.size(), rows = 0;
                if (const auto behind = known.upper_bound(static_cast<std::int64_t>(row)); behind != known.end()) last = std::min<std::size_t>(last, static_cast<std::size_t>(*behind));
                for (; row + 2 <= last && rows < 512; row += 2, ++rows) {
                    const std::uint32_t to = static_cast<std::uint32_t>(code[row] | code[row + 1] << 8);
                    if (to >= code.size()) return std::nullopt;
                    if (to > row) last = std::min<std::size_t>(last, to);
                    Way next = way;
                    next.at = to;
                    work.push_back(std::move(next));
                }
                if (rows == 0) return std::nullopt;
                break;
            }
            if (x.in_group(desc::kGroupJump) || x.mn.starts_with("loop")) {
                if (!x.imm_first()) return std::nullopt;
                Way next = way;
                next.at = x.first_imm() & 0xFFFF;
                known.insert(next.at);
                if (x.mn == "jmp") {
                    way = std::move(next);
                    continue;
                }
                work.push_back(std::move(next));
            } else if (x.mn == "call" || x.mn == "lcall") {
                for (const std::string_view name : {"ax", "bx", "cx", "dx", "es"}) forget(name);
                way.ax_is_own_data = false;
            } else if (x.mn == "push") {
                way.pushed = first;
            } else if (x.mn == "pop" && first == "ds") {
                // (what was pushed just before it, or the DS its prologue pushed; `push ss / pop ds` is how a program compiled with DS = SS
                // puts its DS back: DIALER's 4:218A)
                way.changed = !pushed.empty() && pushed != "ss" && (pushed == "ds" ? way.changed : !way.saved.contains(pushed));
            } else if (x.mn == "lds") {
                way.changed = true;
                forget(first);
                if (first == "ax") way.ax_is_own_data = false;
            } else if (x.mn == "mov" && first == "ds") {
                way.changed = !way.saved.contains(second) && !(way.ax_is_own_data && second == "ax");
            } else {
                const bool copy = !way.changed && ((x.mn == "mov" && second == "ds") || (x.mn == "pop" && pushed == "ds"));
                if (x.mn != "cmp" && x.mn != "test") {
                    forget(first);
                    if (whole_register().contains(first) && whole_register().find(first)->second == "a") way.ax_is_own_data = false;
                }
                if (x.mn == "mov" && first == "ax" && own_data_loads.contains(x.address)) way.ax_is_own_data = true;
                if (copy) way.saved.insert(first);
            }
            way.at = x.address + x.size;
        }
    }
    if (!returns) return std::nullopt;
    return left;
}

// Whether, before instruction `k`, the function has loaded DS from the module's own data segment (`mov ax, DGROUP / mov ds, ax`): its DS
// is then that segment, and a callee that loads the same one changes nothing for the rest of it.
bool loads_own_ds_before(const std::vector<desc::Insn>& ins, std::size_t k, const std::set<std::int64_t>& own_data_loads) {
    bool ax_is_own_data = false;
    for (std::size_t j = 0; j < k && j < ins.size(); ++j) {
        const desc::Insn& x = ins[j];
        if (x.mn == "mov" && x.op_str.starts_with("ax,") && own_data_loads.contains(x.address)) {
            ax_is_own_data = true;
            continue;
        }
        if (x.mn == "mov" && x.op_str == "ds, ax" && ax_is_own_data) return true;
        if (x.mn != "push" && first_operand(x.op_str) == "ax") ax_is_own_data = false;
        if (x.mn == "call" || x.mn == "lcall") ax_is_own_data = false;
    }
    return false;
}


std::optional<std::uint32_t> result_in_ax(ByteView code, std::uint32_t start, std::uint32_t end) {
    const std::size_t to = std::min<std::size_t>(end, code.size());
    const std::vector<desc::Insn> ins = desc::function_code(code, start, static_cast<std::int64_t>(to), true);
    std::int64_t prologue = start;
    for (std::size_t i = 0; i < std::min<std::size_t>(6, ins.size()); ++i) {
        if (ins[i].mn == "mov" && ins[i].op_str == "ds, ax") {
            prologue = ins[i].address + ins[i].size;
            break;
        }
    }
    std::set<std::int64_t> targets;
    for (const desc::Insn& i : ins) {
        if (i.in_group(desc::kGroupJump) && i.imm_first()) targets.insert(i.first_imm());
    }
    for (std::size_t k = 0; k < ins.size(); ++k) {
        if (ins[k].mn != "ret" && ins[k].mn != "retf") continue;
        for (std::size_t j = k; j-- > 0;) {
            const desc::Insn& p = ins[j];
            if (p.in_group(desc::kGroupCall) && p.address >= prologue) return static_cast<std::uint32_t>(p.address);   // the callee's result, passed on as it came
            if (p.address < prologue || p.mn == "jmp" || p.mn == "ret" || p.mn == "retf") break;
            if (std::any_of(p.regs_write.begin(), p.regs_write.end(), is_ax)) {
                if (p.mn != "pop") return static_cast<std::uint32_t>(p.address);
                break;
            }
            if (targets.contains(p.address)) break;
        }
    }
    return std::nullopt;
}

std::string beyond_c(ByteView code, std::uint32_t start, std::uint32_t end) {
    const std::vector<desc::Insn> ins = desc::function_code(code, start, end, true);
    for (std::size_t k = 0; k < ins.size(); ++k) {
        if (ins[k].mn == "cli" || ins[k].mn == "sti") return std::format("turns interrupts off or on ({} at {:04x}), which its C does not say", ins[k].mn, ins[k].address);
        if (k + 1 < ins.size() && ins[k].in_group(desc::kGroupCall) && !ins[k].imm_first() &&
            (ins[k + 1].mn == "jb" || ins[k + 1].mn == "jae" || ins[k + 1].mn == "jc" || ins[k + 1].mn == "jnc"))
            return std::format("a routine it calls through a pointer answers in the carry ({:04x})", ins[k].address);
    }
    return {};
}

bool segment_number_fixups(const formats::ne::Module& ne) {
    bool seen = false;
    for (const formats::ne::Segment& s : decompile::describe::segments_read(ne)) {
        if (!(s.flags & formats::ne::kRelocInfo) || s.file_offset == 0) continue;
        for (const formats::ne::Relocation& r : ne.relocations(s)) {
            if ((r.flags & 3) != 0) continue;   // not a place of the module's own
            seen = true;
            const auto* own = std::get_if<formats::ne::InternalRef>(&r.target);
            if ((own != nullptr && own->segment == 0xFF) || r.source != 2) return false;
        }
    }
    return seen;
}

bool entry_offset_fixups(const formats::ne::Module& ne) {
    for (const formats::ne::Segment& s : decompile::describe::segments_read(ne)) {
        if (!(s.flags & formats::ne::kRelocInfo) || s.file_offset == 0) continue;
        for (const formats::ne::Relocation& r : ne.relocations(s)) {
            const auto* own = std::get_if<formats::ne::InternalRef>(&r.target);
            if ((r.flags & 3) == 0 && own != nullptr && own->segment == 0xFF && r.source == 5) return true;
        }
    }
    return false;
}

std::optional<std::uint32_t> resident_limit_of(ByteView code) {
    // mov cx, N / push cs / push dx / push cx / push dx
    static constexpr std::uint8_t kTail[5] = {0x0E, 0x52, 0x51, 0x52, 0x0E};
    for (std::size_t at = 0; at + 8 < code.size(); ++at) {
        if (code[at] == 0xB9 && std::equal(std::begin(kTail), std::end(kTail), code.begin() + static_cast<std::ptrdiff_t>(at + 3)))
            return static_cast<std::uint32_t>(code[at + 1]) | static_cast<std::uint32_t>(code[at + 2]) << 8;
    }
    return std::nullopt;
}

// Whether a body's C reads the AX (and DX) it came with only to hand it back as its result: every statement that names in_AX or in_DX, or a
// variable made from them, sets one of those or returns it, or declares it. USER's LEFTRIGHTCLMPAINT (`for (..) in_AX = TOPBOTPAINT(..);
// return in_AX;` -- a loop that may not run, so AX goes back as it came), sub_1_350D (`iVar1 = MAKELONG(in_AX,in_DX)`, then only set and
// returned), sub_12_2111 (`in_AX = MAKEWORD((char)a1,(char)((WORD)in_AX >> 8))`: AH carried through). Their callers are compiled code that
// never reads such a result: they pass it nothing.
bool ax_only_handed_back(std::string_view body) {
    std::vector<std::string> pieces;   // the statements, cut at ; { and }
    std::string piece;
    for (const char c : body) {
        if (c == ';' || c == '{' || c == '}') {
            pieces.push_back(std::string(text::trim(piece)));
            piece.clear();
        } else {
            piece += c == '\n' || c == '\r' || c == '\t' ? ' ' : c;
        }
    }
    pieces.push_back(std::string(text::trim(piece)));
    const auto ident = cb::text::is_word;
    const auto names = [&](const std::string& s, const std::string& n) {
        for (std::size_t at = s.find(n); at != std::string::npos; at = s.find(n, at + 1)) {
            const bool before = at == 0 || !ident(s[at - 1]), after = at + n.size() >= s.size() || !ident(s[at + n.size()]);
            if (before && after) return true;
        }
        return false;
    };
    const auto assigned = [&](const std::string& s) -> std::string {   // the variable a plain `v = ...` sets, or ""
        std::size_t k = 0;
        while (k < s.size() && ident(s[k])) ++k;
        std::size_t e = k;
        while (e < s.size() && s[e] == ' ') ++e;
        if (k == 0 || e + 1 >= s.size() || s[e] != '=' || s[e + 1] == '=') return "";
        return s.substr(0, k);
    };
    // (a call that is not one of the macros that put words together: `in_AX = f(in_AX)` passes AX to f)
    const auto calls_with = [&](const std::string& s) {
        static const std::set<std::string, std::less<>> kJoins = {"MAKEWORD", "MAKELONG", "LOWORD", "HIWORD", "LOBYTE", "HIBYTE", "CONCAT11", "CONCAT22"};
        const std::size_t eq = s.find('=');
        for (std::size_t p = s.find('(', eq); p != std::string::npos; p = s.find('(', p + 1)) {
            std::size_t b = p;
            while (b > 0 && ident(s[b - 1])) --b;
            if (b < p && !kJoins.contains(std::string_view(s).substr(b, p - b))) return true;
        }
        return false;
    };
    std::set<std::string> flows = {"in_AX", "in_DX"};
    bool any = false;
    std::set<std::string> locals;   // (only a local the body declares carries them on: a store to a global is a use)
    for (const std::string& s : pieces) {
        const std::size_t last = s.find_last_of(" *");
        if (last != std::string::npos && s.find('(') == std::string::npos && s.find('=') == std::string::npos && last + 1 < s.size()) locals.insert(s.substr(last + 1));
    }
    for (bool grew = true; grew;) {   // the variables made from them
        grew = false;
        for (const std::string& s : pieces) {
            const std::string v = assigned(s);
            if (v.empty() || flows.contains(v) || !locals.contains(v)) continue;
            if (std::any_of(flows.begin(), flows.end(), [&](const std::string& f) { return names(s, f); })) grew = flows.insert(v).second || grew;
        }
    }
    for (const std::string& s : pieces) {
        const bool mentions = std::any_of(flows.begin(), flows.end(), [&](const std::string& f) { return names(s, f); });
        if (!mentions) continue;
        if (names(s, "in_AX") || names(s, "in_DX")) any = true;
        if (const std::string v = assigned(s); flows.contains(v)) {
            const std::string rhs = s.substr(s.find('=') + 1);
            const bool reads = std::any_of(flows.begin(), flows.end(), [&](const std::string& f) { return names(rhs, f); });
            if (!reads || !calls_with(s)) continue;
            return false;
        }
        if (s.starts_with("return ") && flows.contains(std::string(text::trim(s.substr(7))))) continue;
        // a declaration: `type name` or `type *name`, the name one of them
        const std::size_t last = s.find_last_of(" *");
        if (last != std::string::npos && flows.contains(s.substr(last + 1)) && s.find('(') == std::string::npos && s.find('=') == std::string::npos) continue;
        return false;
    }
    return any;
}

// {(segment, where its far address is stored): the place in this module that address is} -- from the fix-ups: in the file a far call holds the
// loader's chain (where the next one of the same target is), not where it goes.
static std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<std::uint32_t, std::uint32_t>> far_places(const formats::ne::Module& ne) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::pair<std::uint32_t, std::uint32_t>> out;
    for (const formats::ne::Segment& s : decompile::describe::segments_read(ne))
        for (const formats::ne::InternalPlace& p : ne.internal_places(s))
            if (p.source != 5) out[{s.index, p.site}] = {p.segment, p.offset};
    return out;
}

// The first place a function's C names past the end of a byte array of its own frame (`axStackY_96 + 0x90`, 128 bytes), "" for none: a local the decompiler
// did not tell from another one. WINOA386's sub_2_1695 clears four bytes at [bp-4] and gives them to ToAscii; its C gave an address among its own arguments.
std::string past_its_array(const std::string& text) {
    static const Regex array(R"((?:^|\n)\s*(?:BYTE|char|u?int1|xunknown1|undefined1) (\w+) ?\[(\d+)\];)");
    std::string found;
    array.for_each_match(text, [&](const RegexMatch& m) {
        const std::string name(m.group(1));
        const std::uint64_t size = std::stoull(std::string(m.group(2)));
        for (std::size_t p = text.find(name + " + 0x"); p != std::string::npos; p = text.find(name + " + 0x", p + 1)) {
            if (p > 0 && (std::isalnum(static_cast<unsigned char>(text[p - 1])) || text[p - 1] == '_' || text[p - 1] == '.')) continue;   // another name, a member
            const std::size_t digits = p + name.size() + 5;
            std::size_t end = digits;
            while (end < text.size() && end < digits + 8 && std::isxdigit(static_cast<unsigned char>(text[end]))) ++end;
            if (end == digits || std::stoull(text.substr(digits, end - digits), nullptr, 16) <= size) continue;
            found = text.substr(p, end - p);
            return false;
        }
        return true;
    });
    return found;
}

// Functions whose C cannot say what the original passes or returns in a register.
//  - It sets a register just before calling one that reads that register as it comes in (USER's CallMsgFilter, sub_1_80CD: `mov bx, 6` /
//    `mov bx, -1`, then the hook caller sub_1_800A, which takes the hook type in BX; the C passed no BX, the caller looked up a hook record
//    at 1 and jumped to a selector D400 -- a GP on Setup's License page).
//  - It returns a word, but the original sets DX just before it returns: a DX:AX result (sub_1_81C8 returns es:[38h]:1Eh, the C 1Eh alone).
std::map<std::string, std::string> registers_c_cannot_carry(const formats::ne::Module& ne, const Segments& segs, const Places& at, const std::set<std::string>& unread,
                                                            const std::map<std::string, std::string>& texts) {
    static const Regex register_in(R"(\b(?:in|unaff)_(AL|AH|AX|BL|BH|BX|CL|CH|CX|DL|DH|DX|SI|DI)\b)");
    static const Regex wide_result(R"(\b(?:int4|uint4|xunknown4|undefined4)\b|__far\s*\*)");
    static const Regex reads_es(R"(\bes\b)");
    static const Regex es_first(R"(\s*es\s*,)");
    std::map<std::uint32_t, std::vector<std::uint32_t>> starts;                    // segment -> offsets
    std::map<std::string, std::set<std::string>> takes;                              // who takes registers in -> which
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> by_place;         // (segment, offset) -> name
    const auto far = far_places(ne);
    for (const auto& [place, name] : at) {
        starts[place.seg].push_back(place.off);
        by_place[{place.seg, place.off}] = name;
        std::set<std::string> regs;
        const auto text = texts.find(name);
        const std::string_view body = text == texts.end() ? std::string_view() : after_brace(text->second);
        register_in.for_each_match(body, [&](const RegexMatch& m) {
            const std::string whole = whole_register().find(text::lower(m.group(1)))->second;
            if (!((whole == "a" || whole == "d") && ax_only_handed_back(body))) regs.insert(whole);   // ("a", "d": AX, DX by the whole register)
            return true;
        });
        if (!regs.empty()) takes[name] = regs;
    }
    for (auto& [seg, offsets] : starts) std::sort(offsets.begin(), offsets.end());
    std::map<std::uint32_t, Bytes> images;
    std::map<std::string, std::string> out;
    std::set<std::string> leaving_ds, leaving_own;
    std::set<std::pair<std::string, std::string>> own_ds_ready;   // {callee, caller}: the caller had its own data in DS before the call
    // (the places where the loader makes a `mov ax, imm` the module's own automatic data segment, by segment)
    std::map<std::uint32_t, std::set<std::uint32_t>> own_data_offsets;
    const auto own_data_loads_of = [&](std::uint32_t sg, const Bytes& code, const std::vector<desc::Insn>& ins) {
        auto found = own_data_offsets.find(sg);
        if (found == own_data_offsets.end()) {
            std::set<std::uint32_t> offsets;
            if (const auto it = segs.find(sg); it != segs.end() && ne.header().autodata_segment != 0) {
                for (const formats::ne::Relocation& r : ne.relocations(it->second)) {
                    const auto* ref = std::get_if<formats::ne::InternalRef>(&r.target);
                    if (r.source != 2 || ref == nullptr || ref->segment != ne.header().autodata_segment) continue;
                    // (a fix-up that is not additive names the first place only: the stored word at it is the offset of the next, 0xFFFF the last)
                    std::uint32_t at_site = r.offset;
                    for (int hops = 0; hops < 65536 && at_site + 1 < code.size(); ++hops) {
                        offsets.insert(at_site);
                        if (r.additive()) break;
                        const std::uint32_t next = static_cast<std::uint32_t>(code[at_site]) | static_cast<std::uint32_t>(code[at_site + 1]) << 8;
                        if (next == 0xFFFF || offsets.contains(next)) break;
                        at_site = next;
                    }
                }
            }
            found = own_data_offsets.emplace(sg, std::move(offsets)).first;
        }
        std::set<std::int64_t> loads;
        for (const desc::Insn& x : ins) {
            if (x.mn == "mov" && x.op_str.starts_with("ax,") && found->second.contains(static_cast<std::uint32_t>(x.address + 1))) loads.insert(x.address);
        }
        return loads;
    };
    // (it reads a 32-bit register as it comes in: neither its C nor its callers' says the upper half. WINOA386's sub_2_25C8 handed sub_1_1F90 the low word
    // of a virtual machine's handle, the upper half of EBX was what the last call left, and a DOS window that opened and closed fast took Windows down)
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> wide_in;
    std::map<std::uint32_t, desc::Code16> codes;
    const auto takes_wide = [&](std::pair<std::uint32_t, std::uint32_t> to) {
        const auto known = wide_in.find(to);
        if (known != wide_in.end()) return known->second;
        const auto seg = segs.find(to.first);
        if (seg == segs.end()) return false;
        auto code = codes.find(to.first);
        if (code == codes.end()) {
            const ByteView data = ne.data();
            const std::size_t from = std::min<std::size_t>(seg->second.file_offset, data.size());
            const std::size_t end = std::min<std::size_t>(from + seg->second.length, data.size());
            code = codes.emplace(to.first, desc::Code16(Bytes(data.begin() + static_cast<std::ptrdiff_t>(from), data.begin() + static_cast<std::ptrdiff_t>(end)))).first;
        }
        return wide_in[to] = desc::register_argument_bits(code->second, to.second).wide;
    };
    std::map<std::string, std::set<std::string>> calls_of;   // (and who calls each: a caller of one that leaves DS changed counts on that too)
    const auto setdefault = [&](const std::string& k, std::string v) { out.emplace(k, std::move(v)); };
    for (const auto& [place, n] : at) {
        const std::uint32_t sg = place.seg, o = place.off;
        const auto text = texts.find(n);
        const auto seg = segs.find(sg);
        if (text == texts.end() || seg == segs.end()) continue;
        if (!images.contains(sg)) {
            const ByteView data = ne.data();
            const formats::ne::Segment& s = seg->second;
            const std::size_t from = std::min<std::size_t>(s.file_offset, data.size());
            images[sg] = Bytes(data.begin() + static_cast<std::ptrdiff_t>(from),
                               data.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(from + s.length, data.size())));
        }
        const Bytes& code = images.at(sg);
        std::uint32_t stop = static_cast<std::uint32_t>(code.size());
        for (std::uint32_t x : starts.at(sg)) {
            if (x > o) {
                stop = x;
                break;
            }
        }
        // (with their operands: without them no call has a target, and every rule on calls below was silent)
        const std::vector<desc::Insn> ins = desc::function_code(ByteView(code), o, stop, true);
        const bool wide = wide_result.test(std::string_view(text->second).substr(0, text->second.find('(')));
        // (it loads DS and never puts it back: it leaves the caller another DS -- sub_1_222B's `mov ds, ax; ret`, KERNEL's sub_2_0170
        // `mov ds, cs:[16Eh]; ret`. Not USER's copy helper sub_1_39E2: `mov dx, ds` ... `mov ds, dx` puts it back)
        const std::set<std::int64_t> own_loads = own_data_loads_of(sg, code, ins);
        if (takes_wide({sg, o})) setdefault(n, "it takes a 32-bit register");
        // (the ways can only clear it: one that returns to an address it pushed itself, USER's SETWINDOWTEXT, puts DS back where they do not go)
        if (leaves_ds(ins) && leaves_ds_on_a_way(code, o).value_or(true)) {
            leaving_ds.insert(n);
            setdefault(n, "it leaves DS changed for its caller");
            // (A callee that leaves only the module's own data segment, for a caller that has loaded it itself before the call, changes
            // nothing -- `leaves_ds(ins, own_loads)` and `loads_own_ds_before` say so, and are tested -- but USER's callers of sub_1_5D4F
            // rebuilt as C on that reading: two of the six break the all-15 boot (BEAR306, sub_25_0429: kept as assembly in
            // config/build/kept_as_asm.txt), four pass.)
            if (!leaves_ds(ins, own_loads) || !leaves_ds_on_a_way(code, o, own_loads).value_or(true)) leaving_own.insert(n);
        }
        for (std::size_t k = 0; k < ins.size(); ++k) {
            const desc::Insn& i = ins[k];
            const std::size_t first_prev = k >= 4 ? k - 4 : 0;   // ins[max(0, k - 4):k]
            if (i.mn == "call" || i.mn == "lcall") {
                if (i.operands.empty() || i.operands[0].kind != desc::OperandKind::Immediate) continue;
                std::pair<std::uint32_t, std::uint32_t> target{sg, static_cast<std::uint32_t>(i.operands[0].imm & 0xFFFF)};
                if (i.mn == "lcall") {   // (matched by the offset in the file alone, NETDI's far calls were taken for calls of 2:0000)
                    const auto goes = far.find({sg, static_cast<std::uint32_t>(i.address + 1)});
                    if (goes == far.end()) continue;   // another module's function
                    target = goes->second;
                }
                if (takes_wide(target)) setdefault(n, std::format("it passes a 32-bit register to {}:{:04x} ({:04x})", target.first, target.second, i.address));
                const auto bo = by_place.find(target);
                if (bo != by_place.end() && bo->second != n) {
                    const std::string& callee = bo->second;
                    calls_of[callee].insert(n);
                    if (loads_own_ds_before(ins, k, own_loads)) own_ds_ready.emplace(callee, n);
                    if (const auto tk = takes.find(callee); tk != takes.end()) {
                        // (by the whole register: SUWIN's 7:0056 `mov ax, es:[si]` / `call 0`, and 7:0000 compares AL with the character
                        // looked for -- the C passed no AL, found no dot, and Setup set MSDOS.SYS aside as WINBOOT.---: Windows never started)
                        const desc::Insn* last_set = nullptr;
                        for (std::size_t pi = k - first_prev > 3 ? k - 3 : first_prev; pi < k; ++pi) {
                            const desc::Insn& p = ins[pi];
                            const auto w = whole_register().find(first_operand(p.op_str));
                            if (w != whole_register().end() && tk->second.contains(w->second) &&
                                (p.mn == "mov" || p.mn == "xor" || p.mn == "sub" || p.mn == "lea" || p.mn == "les" || p.mn == "lds" ||
                                 p.mn == "add" || (p.mn == "or" && p.op_str != first_operand(p.op_str) + ", " + first_operand(p.op_str))))   // (`or ax, ax` sets nothing: a test)
                                last_set = &p;
                            // (pushed after it was set: an argument on the stack as any other -- NETDI's `lea ax, [bp-4Eh] / push ss / push ax / call 53:064E`)
                            if (last_set != nullptr && p.mn == "push" && whole_register().contains(p.op_str) &&
                                whole_register().find(p.op_str)->second == whole_register().find(first_operand(last_set->op_str))->second)
                                last_set = nullptr;
                        }
                        if (last_set != nullptr) {
                            setdefault(n, std::format("it passes {} to {} in a register ({:04x})", text::upper(first_operand(last_set->op_str)),
                                                      callee, i.address));
                        }
                    }
                }
                const desc::Insn* next = k + 1 < ins.size() ? &ins[k + 1] : nullptr;
                // ... and the caller branches on the flags the callee leaves: a result no C returns, and a test no C can write (USER's
                // sub_1_222B: `or ax, ax; ret`, its callers `call 222B; je` -- the C returned nothing, its callers tested AX left from elsewhere)
                if (next != nullptr && !next->mn.empty() && next->mn[0] == 'j' && next->mn != "jmp" && next->mn != "jcxz" && next->mn != "jecxz" &&
                    bo != by_place.end() && bo->second != n) {
                    setdefault(bo->second, std::format("it returns in the flags ({} branches on them, {:04x})", n, next->address));
                    setdefault(n, std::format("it branches on the flags {} leaves ({:04x})", bo->second, next->address));
                }
                // ... and the caller reads ES the callee left: an ES result no C returns (USER's sub_1_281C leaves ES = the task's queue, and
                // its caller clears a flag at es:[30h]; the C left ES at another segment, the flag stayed set and Setup sat idle on its Options page)
                if (next != nullptr && reads_es.test(next->op_str) && !es_first.match(next->op_str) && next->mn != "les" && next->mn != "pop" &&
                    bo != by_place.end() && bo->second != n) {
                    setdefault(bo->second, std::format("its callers read the ES it returns ({}, {:04x})", n, next->address));
                }
            } else if ((i.mn == "ret" || i.mn == "retf") && !wide) {
                bool dx = false;
                for (std::size_t pi = first_prev; pi < k; ++pi) {
                    const desc::Insn& p = ins[pi];
                    // (set for a call, or on a way that jumps elsewhere before the return: no result -- NETDI's 35:0446 `mov dx, 8 / call / xor ax, ax /
                    // leave / ret`, SETUPX's 36:06A4 `mov dx, es:[bx+0Ah] / jmp back / mov sp, bp`)
                    // (or asked with AX whether the far pointer is null, `or dx, ax / jne`: no result either, as result_bytes reads it)
                    if (p.mn == "call" || p.mn == "lcall" || p.mn == "jmp" || (p.mn == "or" && p.op_str == "dx, ax")) dx = false;
                    if (((p.mn == "mov" || p.mn == "xor" || p.mn == "sub" || p.mn == "les" || p.mn == "lds") && p.op_str.starts_with("dx,")) || p.mn == "cwd")
                        dx = true;
                }
                if (dx && !unread.contains(n)) setdefault(n, std::format("it returns DX:AX where its C returns a word ({:04x})", i.address));
            }
        }
    }
    // (a caller of one that leaves DS changed: the original puts its own DS back after it -- KERNEL's sub_2_2437 `push ds; call 0170 ...
    // pop ds`; its C kept the kernel's DS and the caller after it faulted, "Invalid DPMI return from 0367:2BC3")
    // (a caller that had the module's own data segment in DS before the call, of a callee that loads only that segment, is left as C;
    // CB_NO_DS_OWN=1 turns this off. The callers whose C stops the all-15 boot are in config/build/kept_as_asm.txt)
    const bool excuse_own_ds = !env::flag("CB_NO_DS_OWN");
    for (const std::string& callee : leaving_ds) {
        const auto it = calls_of.find(callee);
        if (it == calls_of.end()) continue;
        for (const std::string& caller : it->second) {
            if (excuse_own_ds && leaving_own.contains(callee) && own_ds_ready.contains({callee, caller})) continue;
            setdefault(caller, "it calls " + callee + ", which leaves DS changed");
        }
    }
    return out;
}

std::optional<std::uint32_t> calls_on_another_ds(const std::vector<desc::Insn>& ins) {
    std::string stack;     // (the register that holds SS)
    bool other = false;    // (DS is another segment)
    std::map<std::int64_t, bool> jumped;   // (a place jumped to from before it: whether DS was then)
    for (std::size_t k = 0; k < ins.size(); ++k) {
        const desc::Insn& i = ins[k];
        if (const auto from = jumped.find(i.address); from != jumped.end()) other = other || from->second;
        const std::string to = first_operand(i.op_str);
        if (i.mn == "mov" && to == "ds") {
            other = !stack.empty() && i.op_str == "ds, " + stack;
        } else if (i.mn == "lds") {
            other = true;
        } else if (i.mn == "pop" && to == "ds") {
            other = k > 0 && ins[k - 1].mn == "push" && ins[k - 1].op_str == "ss";
        } else if (i.mn == "call" || i.mn == "lcall") {
            if (other) return static_cast<std::uint32_t>(i.address);
            stack.clear();
        } else if (i.mn == "ret" || i.mn == "retf" || i.in_group(desc::kGroupJump)) {
            if (i.in_group(desc::kGroupJump) && i.imm_first()) jumped[i.first_imm() & 0xFFFF] |= other;
            if (i.mn == "ret" || i.mn == "retf" || i.mn == "jmp") other = false;   // (what follows is reached from elsewhere)
        }
        if (i.mn == "mov" && i.op_str == to + ", ss") stack = to;
        else if (!stack.empty() && to == stack && i.mn != "push" && i.mn != "cmp" && i.mn != "test") stack.clear();
    }
    return std::nullopt;
}

std::map<std::string, std::uint32_t> other_ds_calls(const formats::ne::Module& ne, const Places& at) {
    std::map<std::string, std::uint32_t> out;
    const ByteView file = ne.data();
    for (const formats::ne::Segment& s : decompile::describe::segments_read(ne)) {
        if (s.file_offset == 0) continue;
        const std::size_t from = std::min<std::size_t>(s.file_offset, file.size());
        const ByteView code = file.subspan(from, std::min<std::size_t>(s.length, file.size() - from));
        for (auto it = at.begin(); it != at.end(); ++it) {
            if (it->first.seg != s.index) continue;
            const auto next = std::next(it);
            const std::size_t off = it->first.off, end = next != at.end() && next->first.seg == it->first.seg ? next->first.off : code.size();
            if (end > code.size() || off >= end) continue;
            if (const auto call = calls_on_another_ds(desc::function_code(code, static_cast<std::int64_t>(off), static_cast<std::int64_t>(end), false))) out[it->second] = *call;
        }
    }
    return out;
}

std::optional<std::uint32_t> loaded_for_a_call(const std::vector<desc::Insn>& ins) {
    static const Regex registers(R"(\be?[abcd][xlh]\b)");
    static const Regex through_data(R"(\[(?:[c-gs]s:)?(?:0x[0-9a-f]+|[0-9]+)\]$)");
    std::set<std::string> unread;   // (AX, BX, CX, DX loaded, and nothing has read what they hold)
    for (const desc::Insn& i : ins) {
        const auto whole = [](std::string_view name) { return whole_register().find(name)->second; };
        if (i.mn == "call" || i.mn == "lcall") {
            if (!i.imm_first() && !unread.empty() && through_data.test(i.op_str)) return static_cast<std::uint32_t>(i.address);
            unread.clear();
            continue;
        }
        if (i.mn == "ret" || i.mn == "retf" || i.mn == "int" || i.in_group(desc::kGroupJump)) {
            unread.clear();
            continue;
        }
        const std::string to = first_operand(i.op_str);
        const auto written = whole_register().find(to);
        const bool loads = i.mn == "mov" || i.mn == "lea" || i.mn == "les" || i.mn == "lds" || i.mn == "movzx" || i.mn == "movsx";
        const bool zeroes = (i.mn == "xor" || i.mn == "sub") && i.op_str == to + ", " + to;
        if (written != whole_register().end() && (loads || zeroes)) {
            if (loads) registers.for_each_match(std::string_view(i.op_str).substr(to.size()), [&](const RegexMatch& m) {
                unread.erase(whole(m.group(0)));
                return true;
            });
            if (written->second.size() == 1) unread.insert(written->second);   // (not SI, DI: a compiler keeps variables in them across calls)
        } else if (registers.test(i.op_str)) {
            registers.for_each_match(i.op_str, [&](const RegexMatch& m) {
                unread.erase(whole(m.group(0)));
                return true;
            });
        } else if (i.mn != "push" && i.mn != "pop" && i.mn != "nop" && i.op_str.find(',') == std::string::npos) {
            unread.clear();   // (one that may use registers it does not name: CBW, MUL, a string instruction)
        }
    }
    return std::nullopt;
}

std::set<std::string> register_argument_calls(const formats::ne::Module& ne, const Places& at) {
    std::map<std::uint32_t, formats::ne::Segment> segs;
    for (const formats::ne::Segment& s : decompile::describe::segments_read(ne)) segs[s.index] = s;
    std::map<std::uint32_t, std::vector<std::pair<std::uint32_t, std::string>>> by_seg;
    for (const auto& [place, name] : at) by_seg[place.seg].emplace_back(place.off, name);   // (offsets in order, as `at` is)
    std::set<std::string> out;
    const ByteView file = ne.data();
    for (const auto& [sg, functions] : by_seg) {
        const auto seg = segs.find(sg);
        if (seg == segs.end() || seg->second.file_offset == 0) continue;
        const std::size_t from = std::min<std::size_t>(seg->second.file_offset, file.size());
        const ByteView code = file.subspan(from, std::min<std::size_t>(seg->second.length, file.size() - from));
        for (std::size_t k = 0; k < functions.size(); ++k) {
            const std::uint32_t off = functions[k].first;
            const std::size_t end = k + 1 < functions.size() ? functions[k + 1].first : code.size();
            if (off > code.size() || end > code.size() || off > end) continue;
            const desc::Insn* prev = nullptr;
            const std::vector<desc::Insn> ins = desc::function_code(code, static_cast<std::int64_t>(off), static_cast<std::int64_t>(end), false);
            if (loaded_for_a_call(ins)) out.insert(functions[k].second);
            for (const desc::Insn& i : ins) {
                if (i.mn == "lcall" && i.op_str.starts_with("[bp - ") && prev != nullptr && prev->mn == "mov" &&
                    prev->op_str.starts_with("ax, word ptr [bp - ")) {
                    out.insert(functions[k].second);
                    break;
                }
                prev = &i;
            }
        }
    }
    return out;
}

}  // namespace cb::build::module::internal
