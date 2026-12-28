// decompile/try_frames.cpp -- see try_frames.hpp.
// cb-unity: alone

#include "decompile/try_frames.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <format>
#include <functional>
#include <ranges>
#include <set>
#include <tuple>
#include <utility>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/pe_functions.hpp"

namespace cb::decompile::tries {

namespace {

constexpr std::size_t kMostInstructions = 20000;
constexpr Va kCells = 0x10000;   // room for the cells, before the markers' code
const Bytes kKeepsCode{0xC2, 0x04, 0x00, 0x90};   // kKeeps, which that begins with: ret 4

struct Insn {
    Va at = 0;
    std::size_t size = 0;
    std::string name;
    std::vector<std::string> operands;
    std::optional<Va> target;    // of a jump or a call to an address
    std::vector<Va> next;        // where it may go on
    bool jumps() const { return name.starts_with("j") || name.starts_with("loop"); }
};

struct Scope {
    int enclosing = -1;
    Va filter = 0, handler = 0;
    std::vector<Insn> asks;      // the filter's code, but its return; none for a filter that is the number 1
    std::set<Va> keeps;          // the locals its handler uses and its `__try` changes, or gives the address of away
    bool keeps_global = false;   // ... or a global
};

std::optional<Va> number(std::string_view s) {
    const bool minus = s.starts_with('-');
    if (minus) s.remove_prefix(1);
    const auto n = s.starts_with("0x") ? text::parse_int<Va>(s.substr(2), 16) : text::parse_int<Va>(s, 10);
    return n && minus ? std::optional<Va>(-*n) : n;
}

const std::array<std::string_view, 8> kRegisters{"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};

std::optional<std::size_t> register_of(std::string_view name) {
    static constexpr std::array<std::string_view, 4> kLow{"al", "cl", "dl", "bl"}, kHigh{"ah", "ch", "dh", "bh"};
    for (std::size_t i = 0; i < kRegisters.size(); ++i)
        if (name == kRegisters[i] || name == kRegisters[i].substr(1) || (i < 4 && (name == kLow[i] || name == kHigh[i]))) return i;
    return std::nullopt;
}

// `[ebp - 0x18]` or `[0xbffc1000]` in an operand: a place with a name of its own. (`ebp - 0x18` -> {true, -0x18})
struct Place {
    bool frame = false;
    Va at = 0;
    Va bytes = 4;
    auto operator<=>(const Place&) const = default;
    bool meets(const Place& o) const { return frame == o.frame && at < o.at + o.bytes && o.at < at + bytes; }
};

std::optional<Place> place_of(std::string_view operand) {
    const std::size_t open = operand.find('['), close = operand.rfind(']');
    if (open == std::string_view::npos || close == std::string_view::npos || operand.substr(0, open).find("fs:") != std::string_view::npos) return std::nullopt;
    std::string_view in = operand.substr(open + 1, close - open - 1);
    Place out;
    if (operand.starts_with("byte")) out.bytes = 1;
    else if (operand.starts_with("word")) out.bytes = 2;
    else if (operand.starts_with("qword")) out.bytes = 8;
    else if (operand.starts_with("xword") || operand.starts_with("tbyte")) out.bytes = 10;
    if (in.starts_with("ebp - ") || in.starts_with("ebp + ")) {
        const auto n = number(in.substr(6));
        if (!n) return std::nullopt;   // (an index as well)
        out.frame = true;
        out.at = in[4] == '-' ? -*n : *n;
        return out;
    }
    const auto n = number(in);
    if (!n) return std::nullopt;
    out.at = *n;
    return out;
}

bool only_reads(std::string_view name) {
    return name == "cmp" || name == "test" || name == "push" || name == "call" || name.starts_with("j") || name == "fld" || name == "fild" || name.starts_with("fcom") ||
           name.starts_with("fmul") || name.starts_with("fadd") || name.starts_with("fsub") || name.starts_with("fdiv") || name == "mul" || name == "div" || name == "idiv" || name == "bt";
}
bool only_writes(std::string_view name) { return name == "mov" || name == "pop" || name.starts_with("set") || name == "fstp" || name == "fst" || name == "fistp" || name == "fist"; }

// What is known where an instruction begins: the `__try` it is in, and the registers that hold a number.
struct State {
    std::set<int> levels{-1};   // (more than one where a handler goes on into the end of its `__try`)
    std::array<std::optional<Va>, 8> registers;
    bool operator==(const State&) const = default;
};

class Function {
public:
    Function(const formats::pe::Image& image, Va base, Va start) : image_(image), base_(base), start_(start) {}

    // "" when its frame is one that can be shown
    std::string read() {
        if (!head()) return "not a frame of this form";
        follow(start_);
        for (const Scope& s : scopes_) follow(s.handler);
        if (!why_.empty()) return why_;
        levels();
        if (!why_.empty()) return why_;
        for (Scope& s : scopes_) {
            if (s.filter == 0) return "a __finally";
            if (filter_number(s.filter) != 1 && !filter_code(s)) return "a filter with code of its own";
        }
        kept_values();
        return why_;
    }

    std::set<Va> filters_and_handlers() {
        std::set<Va> out;
        if (!head()) return out;
        for (const Scope& s : scopes_) {
            if (s.filter != 0) out.insert(s.filter);
            out.insert(s.handler);
        }
        return out;
    }

    // The bytes shown in place of its own ({address: bytes}); its markers, whose code goes to `code`, which is at `code_at`.
    bool patch(std::map<Va, Bytes>& out, Bytes& code, Va code_at, Va& cell, Frame& frame) {
        for (const Scope& s : scopes_) frame.enclosing.push_back(s.enclosing);
        std::set<Va> targets;
        for (const auto& [va, i] : code_) {
            if (i.target) targets.insert(*i.target);
            if (i.next.size() > 2 || (i.name == "jmp" && !i.target)) targets.insert(i.next.begin(), i.next.end());
        }
        for (const Scope& s : scopes_) targets.insert(s.handler);
        std::map<Va, Bytes> mine;
        const auto nops = [&](Va at, std::size_t size) { mine[at] = Bytes(size, 0x90); };
        for (const auto& [va, i] : code_) {
            if (i.name != "mov" || i.operands.size() != 2) continue;
            if (i.operands[1].find("fs:[0]") != std::string::npos) {   // `mov eax, fs:[0]`: the frame before this one
                if (i.operands[0] != "eax") return false;
                nops(va, i.size);
                mine[va][0] = 0x31, mine[va][1] = 0xC0;
            } else if (i.operands[0].find("fs:[0]") != std::string::npos || (i.operands[0] == "dword ptr [ebp - 0x18]" && i.operands[1] == "esp") ||
                       (i.operands[0] == "esp" && i.operands[1] == "dword ptr [ebp - 0x18]")) {
                nops(va, i.size);
            }
        }
        std::set<Va> taken;
        struct Asked {
            std::size_t jump_end;   // in `code`
            const Scope* scope;
            Va info;
        };
        std::vector<Asked> asked;   // the filters of the `__try` that begin at the marker
        for (const auto& [site, to] : sites_) {
            Va va = site;
            std::size_t size = code_.at(site).size;
            Bytes first, moved;
            const auto along = [&](Va at, Bytes& where, bool front) {   // the instruction at `at`, moved to the marker
                const auto it = code_.find(at);
                if (it == code_.end() || it->second.target || it->second.next.size() != 1 || it->second.name == "call" || sites_.contains(at) || taken.contains(at)) return false;
                const Bytes own = mine.contains(at) ? mine.at(at) : bytes(at, it->second.size);
                where.insert(front ? where.begin() : where.end(), own.begin(), own.end());
                mine.erase(at);
                taken.insert(at);
                size += own.size();
                return true;
            };
            while (size < 5) {   // (`mov [ebp - 4], ebx` is 3 bytes: what follows goes along, or what comes before)
                const Va after = va + static_cast<Va>(size);
                if (!targets.contains(after) && along(after, moved, false)) continue;
                const auto here = code_.find(va);
                if (here == code_.begin() || targets.contains(va)) return false;
                const auto before = std::prev(here);
                if (before->first + static_cast<Va>(before->second.size) != va || !along(before->first, first, true)) return false;
                va = before->first;
            }
            nops(va, size);
            const auto here = [&] { return code_at + static_cast<Va>(code.size()); };
            const auto word = [](Bytes& b, Va v) { for (int k = 0; k < 4; ++k) b.push_back(static_cast<std::uint8_t>(v >> (8 * k))); };
            Bytes jump{0xE9};
            word(jump, here() - (va + 5));
            std::ranges::copy(jump, mine[va].begin());
            const auto keep = [&](const Scope& scope) {
                for (const Va local : scope.keeps) {   // lea eax, [ebp + ...] / push eax / call kKeeps
                    code.insert(code.end(), {0x8D, 0x85});
                    word(code, local);
                    code.insert(code.end(), {0x50, 0xE8});
                    word(code, code_at - (here() + 4));
                }
            };
            const auto mark = [&](bool enters, int level) {
                const Scope& scope = scopes_[static_cast<std::size_t>(level)];
                const bool filters = enters && !scope.asks.empty();
                frame.markers.push_back({enters, level, cell, filters});
                if (!enters) {
                    if (!scope.keeps.empty()) {
                        code.insert(code.end(), {0x50, 0x51, 0x52});   // (push eax, ecx, edx: they may hold something)
                        keep(scope);
                        code.insert(code.end(), {0x5A, 0x59, 0x58});
                    }
                    code.insert(code.end(), {0xC7, 0x05});
                    word(code, cell);
                    word(code, 1);
                } else {
                    code.insert(code.end(), {0x83, 0x3D});
                    word(code, cell + 4);
                    code.insert(code.end(), {0x00, 0x0F, 0x85});
                    const bool first = filters || scope.keeps_global || !scope.keeps.empty();
                    word(code, first ? 0 : scope.handler - (here() + 4));
                    if (first) asked.push_back({code.size(), &scope, cell});
                }
                cell += filters ? 16 : 8;
            };
            code.insert(code.end(), first.begin(), first.end());
            const State& before = states_.at(site);
            asked.clear();
            const std::vector<int> into = around(to);
            for (int l = static_cast<int>(scopes_.size()) - 1; l >= 0; --l)   // (one inside another has the greater number)
                if (within(before, l) != 0 && std::ranges::find(into, l) == into.end()) mark(false, l);
            for (const int l : into | std::views::reverse) {
                const std::size_t in = within(before, l);
                if (in == 0) mark(true, l);
                else if (in != before.levels.size()) return false;
            }
            code.insert(code.end(), moved.begin(), moved.end());
            code.push_back(0xE9);
            word(code, va + static_cast<Va>(size) - (here() + 4));
            for (const auto& [jump_end, scope, info] : asked) {   // what is kept, the filter, its answer stored, and the handler
                Bytes away;
                word(away, here() - (code_at + static_cast<Va>(jump_end)));
                std::ranges::copy(away, code.begin() + static_cast<std::ptrdiff_t>(jump_end) - 4);
                keep(*scope);
                if (scope->keeps_global) {   // push 0 / call kKeeps
                    code.insert(code.end(), {0x6A, 0x00, 0xE8});
                    word(code, code_at - (here() + 4));
                }
                for (const Insn& i : scope->asks) {
                    const Bytes own = bytes(i.at, i.size);
                    if (told(i)) {   // (`[ebp - 14h]`, by its address)
                        code.insert(code.end(), {own[0], static_cast<std::uint8_t>((own[1] & 0x38) | 0x05)});
                        word(code, info);
                    } else if (i.name == "call" && i.target) {
                        code.push_back(0xE8);
                        word(code, *i.target - (here() + 4));
                    } else {
                        append(code, own);
                    }
                }
                if (!scope->asks.empty()) {
                    code.push_back(0xA3);   // mov [...], eax
                    word(code, info + 8);
                }
                code.push_back(0xE9);
                word(code, scope->handler - (here() + 4));
            }
        }
        out.merge(mine);
        return true;
    }

private:
    Bytes bytes(Va at, std::size_t n) const {
        const auto got = image_.read_rva(static_cast<std::uint64_t>(at - base_), n);
        return got ? Bytes(got->begin(), got->end()) : Bytes();
    }
    std::optional<Va> word(Va at) const {
        const Bytes b = bytes(at, 4);
        if (b.size() < 4) return std::nullopt;
        return static_cast<Va>(b[0]) | static_cast<Va>(b[1]) << 8 | static_cast<Va>(b[2]) << 16 | static_cast<Va>(b[3]) << 24;
    }
    // a `__try` and those around it, the innermost first
    std::vector<int> around(int level) const {
        std::vector<int> out;
        for (; level >= 0; level = scopes_[static_cast<std::size_t>(level)].enclosing) out.push_back(level);
        return out;
    }

    // How many of the ways to a place are in a `__try`.
    std::size_t within(const State& s, int level) const {
        return static_cast<std::size_t>(std::ranges::count_if(s.levels, [&](int l) {
            const std::vector<int> in = around(l);
            return std::ranges::find(in, level) != in.end();
        }));
    }

    // `push -1 / push <table> / push <handler>` near the start, with `mov eax, fs:[0]`: the table's rows
    bool head() {
        const Bytes b = bytes(start_, 48);
        for (std::size_t i = 0; i + 12 <= b.size() && i < 24; ++i) {
            if (b[i] != 0x6A || b[i + 1] != 0xFF || b[i + 2] != 0x68 || b[i + 7] != 0x68) continue;
            const Va table = *word(start_ + static_cast<Va>(i) + 3);
            while (scopes_.size() < 64) {
                const Va row = table + static_cast<Va>(scopes_.size()) * 12;
                const auto enclosing = word(row), filter = word(row + 4), handler = word(row + 8);
                if (!enclosing || !filter || !handler) break;
                const int around = static_cast<int>(static_cast<std::int32_t>(*enclosing));
                const auto near = [&](Va v) { return v > start_ && v < start_ + 0x8000; };
                if (around < -1 || around >= static_cast<int>(scopes_.size()) || !near(*handler) || (*filter != 0 && !near(*filter))) break;
                scopes_.push_back({around, *filter, *handler});
            }
            return !scopes_.empty();
        }
        return false;
    }

    std::optional<Insn> instruction(Va at) const {
        const Bytes b = bytes(at, 32);
        const auto rows = b.size() < 32 ? std::vector<formats::pe_functions::ListingRow>{} : formats::pe_functions::disassemble_listing(b, 0);
        if (rows.size() < 2 || rows[0].text == "(bad)") return std::nullopt;
        Insn i;
        i.at = at;
        i.size = rows[1].at;
        const std::string& t = rows[0].text;
        const std::size_t space = t.find(' ');
        i.name = t.substr(0, space);
        if (space != std::string::npos)
            for (const std::string_view o : text::split(std::string_view(t).substr(space + 1), ", ")) i.operands.emplace_back(o);
        if ((i.jumps() || i.name == "call") && !i.operands.empty())
            if (const auto to = number(i.operands[0])) i.target = static_cast<Va>(static_cast<std::uint32_t>(*to + at));   // (decoded as if at 0)
        return i;
    }

    // A filter that is one piece of code without a jump, and that uses its frame for what it is told of the exception ([ebp - 14h]) and for locals.
    bool filter_code(Scope& s) const {
        std::vector<Insn> code;
        for (Va at = s.filter; code.size() < 32;) {
            std::optional<Insn> i = instruction(at);
            if (!i || i->jumps()) return false;
            if (i->name.starts_with("ret")) {
                s.asks = std::move(code);
                return i->operands.empty() && !s.asks.empty();
            }
            for (const std::string& o : i->operands)
                if (o.find("ebp") != std::string::npos && !told(*i)) {
                    const auto p = place_of(o);
                    if (!p || !p->frame || (p->at < 0 && p->at + p->bytes > -0x18 && p->at >= -0x18)) return false;
                }
            if (i->name.starts_with("int") || std::ranges::any_of(i->operands, [](const std::string& o) { return o == "esp" || o.find("fs:") != std::string::npos; })) {
                if (i->name != "add") return false;   // (`add esp, 4`: behind a call)
            }
            at += static_cast<Va>(i->size);
            code.push_back(std::move(*i));
        }
        return false;
    }
    // `mov eax, [ebp - 14h]`, `push [ebp - 14h]`: the address of what the system tells
    bool told(const Insn& i) const {
        const Bytes b = bytes(i.at, 3);
        return i.size == 3 && b.size() == 3 && b[2] == 0xEC && ((b[0] == 0x8B && (b[1] & 0xC7) == 0x45) || (b[0] == 0xFF && b[1] == 0x75));
    }

    void follow(Va from) {
        std::vector<Va> todo{from};
        while (!todo.empty() && why_.empty()) {
            const Va at = todo.back();
            todo.pop_back();
            if (code_.contains(at)) continue;
            std::optional<Insn> read = instruction(at);
            if (!read || code_.size() > kMostInstructions) {
                why_ = "its code cannot be followed";
                return;
            }
            Insn& i = *read;
            const Va after = at + static_cast<Va>(i.size);
            const bool jumps = i.jumps();
            if (i.name == "jmp" && !i.target) {
                const std::string& o = i.operands.at(0);
                const std::size_t scaled = o.find("*4 + 0x");
                if (scaled == std::string::npos) {
                    why_ = "it goes on at a place that nothing says";
                    return;
                }
                const Va table = number(std::string_view(o).substr(scaled + 5, o.find(']') - scaled - 5)).value_or(0);
                for (Va k = 0; k < 256; ++k) {
                    const auto to = word(table + 4 * k);
                    if (!to || *to <= start_ || *to > start_ + 0x8000) break;
                    i.next.push_back(*to);
                }
            } else if (jumps && i.target) {
                i.next.push_back(*i.target);
                if (i.name != "jmp") i.next.push_back(after);
            } else if (!i.name.starts_with("ret") && !i.name.starts_with("int")) {
                i.next.push_back(after);
            }
            todo.insert(todo.end(), i.next.begin(), i.next.end());
            code_.emplace(at, std::move(i));
        }
    }

    // The `__try` each instruction is in, and where that changes.
    void levels() {
        std::deque<Va> todo;
        const auto reach = [&](Va at, const State& s) {
            const auto [had, fresh] = states_.try_emplace(at, s);
            if (fresh) return todo.push_back(at);
            State& now = had->second;
            bool changed = !std::ranges::includes(now.levels, s.levels);
            now.levels.insert(s.levels.begin(), s.levels.end());
            for (std::size_t r = 0; r < now.registers.size(); ++r)
                if (now.registers[r] && now.registers[r] != s.registers[r]) now.registers[r].reset(), changed = true;
            if (changed) todo.push_back(at);
        };
        reach(start_, {});
        while (!todo.empty() && why_.empty()) {
            const Va at = todo.front();
            todo.pop_front();
            const Insn& i = code_.at(at);
            State s = states_.at(at);
            if (i.name == "mov" && i.operands.size() == 2 && i.operands[0] == "dword ptr [ebp - 4]") {
                const auto r = register_of(i.operands[1]);
                const std::optional<Va> to = r ? s.registers[*r] : number(i.operands[1]);
                const int level = to ? static_cast<int>(static_cast<std::int32_t>(*to)) : -2;
                if (level < -1 || level >= static_cast<int>(scopes_.size())) {
                    why_ = "the number of a __try that nothing says";
                    return;
                }
                sites_[at] = level;
                s.levels = {level};
                for (const int l : around(level)) {   // (its handler runs in the one around it, with registers that hold anything)
                    State h;
                    h.levels = {scopes_[static_cast<std::size_t>(l)].enclosing};
                    reach(scopes_[static_cast<std::size_t>(l)].handler, h);
                }
            } else {
                // (the frame's own words, used in another way: a call of the runtime's unwinder)
                for (const std::string& o : i.operands)
                    if (const auto p = place_of(o); p && p->frame && p->at < 0 && p->at + p->bytes > -0x18 - 4 && p->at >= -0x18 && !frames_own(i)) {
                        why_ = "it uses its frame's own words";
                        return;
                    }
                change(i, s);
            }
            for (const Va to : i.next) reach(to, s);
        }
    }
    static bool frames_own(const Insn& i) {
        return i.name == "mov" && i.operands.size() == 2 &&
               (i.operands[0] == "dword ptr [ebp - 0x18]" || i.operands[1] == "dword ptr [ebp - 0x18]" || i.operands[1] == "dword ptr [ebp - 0x10]");
    }
    static void change(const Insn& i, State& s) {
        const auto forget = [&](std::initializer_list<std::size_t> which) { for (const std::size_t r : which) s.registers[r].reset(); };
        if (i.name == "call") return forget({0, 1, 2});
        if (i.name.starts_with("rep") || i.name.starts_with("movs") || i.name.starts_with("stos") || i.name.starts_with("lods") || i.name.starts_with("scas") || i.name.starts_with("cmps") ||
            i.name.starts_with("loop") || i.name.starts_with("popa") || i.name == "xchg" || i.name == "cpuid")
            return forget({0, 1, 2, 3, 6, 7});
        if (i.name == "cdq" || i.name == "mul" || i.name == "div" || i.name == "idiv" || (i.name == "imul" && i.operands.size() == 1) || i.name == "cwde" || i.name == "lahf" || i.name.starts_with("in"))
            forget({0, 2});
        if (i.operands.empty() || i.name == "cmp" || i.name == "test" || i.name == "push") return;
        const auto r = register_of(i.operands[0]);
        if (!r) return;
        s.registers[*r].reset();
        if (i.operands[0] != kRegisters[*r] || i.operands.size() != 2) return;
        if (i.name == "xor" && i.operands[1] == i.operands[0]) s.registers[*r] = 0;
        else if (i.name == "mov") s.registers[*r] = number(i.operands[1]);
    }

    std::optional<Va> filter_number(Va filter) const {
        const Bytes b = bytes(filter, 6);
        if (b.size() == 6 && b[0] == 0xB8 && b[5] == 0xC3) return word(filter + 1);
        if (b.size() == 6 && b[0] == 0x33 && b[1] == 0xC0 && b[2] == 0xC3) return 0;
        if (b.size() == 6 && b[0] == 0x33 && b[1] == 0xC0 && b[2] == 0x40 && b[3] == 0xC3) return 1;
        return std::nullopt;
    }

    // The decompiler sees a way to a handler from where its `__try` begins, not from the middle: a value that changes in between and that the handler
    // goes on to use would be the old one. Such a local is kept (kKeeps); a function in which that cannot be done is left alone.
    void kept_values() {
        std::set<Va> own;   // where the function's locals and arguments begin, by its own uses of them: what is lent ends at the next
        for (const auto& [at, i] : code_)
            for (const std::string& o : i.operands)
                if (const auto p = place_of(o); p && p->frame) own.insert(p->at);
        const auto extent = [&](Va at) {
            const auto next = own.upper_bound(at);
            return next != own.end() ? *next - at : at < 0 ? -at : Va{4};
        };
        for (std::size_t n = 0; n < scopes_.size(); ++n) {
            std::vector<Place> changed, lent;
            for (const auto& [at, i] : code_) {
                const auto state = states_.find(at);
                if (state == states_.end() || i.operands.empty()) continue;
                const bool inside = within(state->second, static_cast<int>(n)) != 0;
                if (i.name == "lea") {
                    if (const auto p = place_of(i.operands.back()); p && p->frame) lent.push_back({true, p->at, extent(p->at)});
                } else if (!only_reads(i.name)) {
                    if (const auto p = place_of(i.operands[0]); p && !sites_.contains(at) && (inside || !p->frame)) changed.push_back(*p);
                }
            }
            for (const Place& p : changed)
                if (used_by(scopes_[n], p)) {
                    if (!p.frame) scopes_[n].keeps_global = true;
                    else if (p.at < -0x18 && apart(p) && every_store_shows(static_cast<int>(n), p)) scopes_[n].keeps.insert(p.at);
                    else return void(why_ = "its handler uses a local that its __try changes");
                }
            for (const Place& p : lent)
                if (used_by(scopes_[n], p, true)) {
                    if (p.at >= -0x18) return void(why_ = "its handler uses a local whose address it gives away");
                    scopes_[n].keeps.insert(p.at);
                }
        }
    }
    // Whether a local is one thing: whatever uses it begins where it does.
    bool apart(const Place& p) const {
        return std::ranges::none_of(code_, [&](const auto& c) {
            return std::ranges::any_of(c.second.operands, [&](const std::string& o) {
                const auto q = place_of(o);
                return q && q->meets(p) && q->at != p.at;
            });
        });
    }
    // Whether the C has every value a `__try` gives a local that an exception could leave there. (Of two stores with no call between, the C has the last
    // one alone: what lies between must not raise anything.)
    bool every_store_shows(int level, const Place& p) const {
        const auto stores = [&](const Insn& i) {
            const auto q = i.operands.empty() || only_reads(i.name) ? std::nullopt : place_of(i.operands[0]);
            return q && q->meets(p);
        };
        for (const auto& [at, i] : code_) {
            const auto state = states_.find(at);
            if (state == states_.end() || !stores(i) || within(state->second, level) == 0) continue;
            std::set<std::pair<Va, bool>> seen;
            std::vector<std::pair<Va, bool>> todo;   // (whether something on the way there can raise an exception)
            for (const Va to : i.next) todo.emplace_back(to, false);
            while (!todo.empty()) {
                const auto [here, raises] = todo.back();
                todo.pop_back();
                if (!seen.emplace(here, raises).second) continue;
                const Insn& now = code_.at(here);
                if (now.name == "call" || sites_.contains(here)) continue;
                if (stores(now)) {
                    if (raises) return false;
                    continue;
                }
                const bool memory = now.name.find("div") != std::string::npos || now.name.starts_with("rep") || std::ranges::any_of(now.operands, [](const std::string& o) {
                    const auto q = place_of(o);
                    return o.find('[') != std::string::npos && !(q && q->frame);
                });
                for (const Va to : now.next) todo.emplace_back(to, raises || (memory && now.name != "lea"));
            }
        }
        return true;
    }
    bool used_by(const Scope& s, const Place& p, bool any = false) const {
        for (const Insn& i : s.asks)   // its filter comes first
            for (std::size_t k = 0; k < i.operands.size(); ++k) {
                const auto q = place_of(i.operands[k]);
                if (!q || !q->meets(p)) continue;
                if (k != 0 || !only_writes(i.name)) return true;
                if (!any && q->at <= p.at && q->at + q->bytes >= p.at + p.bytes) return false;
            }
        return used_from(s.handler, p, any);
    }
    bool used_from(Va from, const Place& p, bool any = false) const {
        std::set<Va> seen;
        std::vector<Va> todo{from};
        while (!todo.empty()) {
            const Va at = todo.back();
            todo.pop_back();
            if (!seen.insert(at).second) continue;
            const Insn& i = code_.at(at);
            bool stored = false;
            for (std::size_t k = 0; k < i.operands.size() && !frames_own(i) && !sites_.contains(at); ++k) {
                const auto q = place_of(i.operands[k]);
                if (!q || !q->meets(p)) continue;
                if (k == 0 && only_writes(i.name)) stored = !any && q->at <= p.at && q->at + q->bytes >= p.at + p.bytes;
                else return true;
            }
            if (!stored) todo.insert(todo.end(), i.next.begin(), i.next.end());
        }
        return false;
    }

    const formats::pe::Image& image_;
    Va base_, start_;
    std::vector<Scope> scopes_;
    std::map<Va, Insn> code_;
    std::map<Va, State> states_;
    std::map<Va, int> sites_;   // where [ebp - 4] is given a number, and the number
    std::string why_;
};

// ---- the C ---------------------------------------------------------------------------------------------------------------

// A function's C as statements, by its lines: the back end writes one to a line, with every block in braces.
struct Node {
    enum class Kind { Plain, If, Loop, Do, Switch, Try };
    Kind kind = Kind::Plain;
    std::string head;          // the statement; `if (...)`, `while (...)`, `switch (...)`
    std::vector<Node> body, other;   // (other: what `else` holds, or `__except`)
    std::string foot;          // of a `do`: `while (...);`
    int level = -1;            // of a Try
    std::string filter = "1";  // ... (EXCEPTION_EXECUTE_HANDLER)
};
using Nodes = std::vector<Node>;

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Where the parenthesis that opens at `at` is closed.
std::size_t closing(std::string_view s, std::size_t at) {
    int deep = 0;
    char quote = 0;
    for (std::size_t i = at; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') quote = c;
        else if (c == '(') ++deep;
        else if (c == ')' && --deep == 0) return i;
    }
    return std::string_view::npos;
}

class Reader {
public:
    explicit Reader(std::string_view text) {
        for (const std::string_view l : text::split(text, '\n')) lines_.push_back(trimmed(l));
    }
    // The statements up to the `}` that ends their block; false when a line is not of a form known here.
    bool block(Nodes& out) {
        while (at_ < lines_.size()) {
            if (lines_[at_].starts_with("}")) return true;
            if (lines_[at_].empty()) {
                ++at_;
                continue;
            }
            Node n;
            if (!statement(n)) return false;
            out.push_back(std::move(n));
        }
        return false;
    }
    bool at_end() {
        if (at_ >= lines_.size() || lines_[at_] != "}") return false;
        for (++at_; at_ < lines_.size(); ++at_)
            if (!lines_[at_].empty()) return false;
        return true;
    }

private:
    bool close(std::string_view with = "}") {
        if (at_ >= lines_.size() || lines_[at_] != with) return false;
        ++at_;
        return true;
    }
    bool statement(Node& n) {
        std::string s(lines_[at_++]);
        const auto whole = [&] { return s.ends_with(";") || s.ends_with("{") || s.ends_with(":") || s.ends_with("*/"); };
        while (!whole() && at_ < lines_.size()) s += " " + std::string(lines_[at_++]);
        if (s == "do {") {
            n.kind = Node::Kind::Do;
            if (!block(n.body) || !lines_[at_].starts_with("} while (")) return false;
            n.foot = lines_[at_++].substr(2);
            while (!n.foot.ends_with(";") && at_ < lines_.size()) n.foot += " " + std::string(lines_[at_++]);
            return true;
        }
        const bool is_if = s.starts_with("if (");
        if (!is_if && !s.starts_with("while (") && !s.starts_with("for (") && !s.starts_with("switch (") && !s.starts_with("switch(")) {
            n.head = std::move(s);
            return !n.head.ends_with("{");
        }
        n.kind = is_if ? Node::Kind::If : s.starts_with("switch") ? Node::Kind::Switch : Node::Kind::Loop;
        const std::size_t end = closing(s, s.find('('));
        if (end == std::string::npos) return false;
        n.head = s.substr(0, end + 1);
        const std::string rest(trimmed(std::string_view(s).substr(end + 1)));
        if (rest != "{") {   // `if (x) break;`
            if (rest.empty() || rest.ends_with("{")) return false;
            if (rest != ";") n.body.push_back({.head = rest});
            return true;
        }
        if (!block(n.body) || !close()) return false;
        if (!is_if || at_ >= lines_.size() || !lines_[at_].starts_with("else")) return true;
        if (lines_[at_] == "else {") {
            ++at_;
            return block(n.other) && close();
        }
        if (!lines_[at_].starts_with("else if (")) return false;
        lines_[at_].remove_prefix(5);
        n.other.emplace_back();
        return statement(n.other.back());
    }
    std::vector<std::string_view> lines_;
    std::size_t at_ = 0;
};

void write(std::string& out, const Nodes& block, std::size_t deep) {
    const auto line = [&](std::string_view s, std::size_t in) { out += std::string(in * 2, ' ') + std::string(s) + "\n"; };
    for (const Node& n : block) {
        std::string head = n.head;
        const Node* now = &n;
        switch (n.kind) {
        case Node::Kind::Plain: line(n.head, n.head.ends_with(":") && !n.head.starts_with("case ") && n.head != "default:" ? 0 : deep); continue;
        case Node::Kind::Do:
            line("do {", deep);
            write(out, n.body, deep + 1);
            line("} " + n.foot, deep);
            continue;
        case Node::Kind::Try:
            line("__try {", deep);
            write(out, n.body, deep + 1);
            line("}", deep);
            line("__except (" + n.filter + ") {", deep);
            write(out, n.other, deep + 1);
            line("}", deep);
            continue;
        default: break;
        }
        while (true) {
            line(head + " {", deep);
            write(out, now->body, deep + 1);
            line("}", deep);
            if (now->other.empty()) break;
            if (now->other.size() == 1 && now->other[0].kind == Node::Kind::If) {
                now = &now->other[0];
                head = "else " + now->head;
                continue;
            }
            line("else {", deep);
            write(out, now->other, deep + 1);
            line("}", deep);
            break;
        }
    }
}

bool is_goto(std::string_view s) { return s.starts_with("goto "); }
std::string label_of(std::string_view s) { return std::string(s.substr(5, s.size() - 6)); }
bool is_label(std::string_view s) { return s.ends_with(":") && !s.starts_with("case ") && s != "default:"; }

// Whether the end of a block is never reached.
bool leaves(const Nodes& block) {
    if (block.empty()) return false;
    const Node& n = block.back();
    if (n.kind == Node::Kind::If) return !n.other.empty() && leaves(n.body) && leaves(n.other);
    return n.kind == Node::Kind::Plain && (n.head.starts_with("return") || is_goto(n.head));
}

// One value (a set of bits; 0: never reached) carried through the statements. `step` gives what a statement or a condition makes of it; `caught` what
// a `__try`'s handler begins with.
class Walk {
public:
    std::function<unsigned(const std::string&, unsigned)> step;
    std::function<unsigned(const Node&, unsigned)> entering = [](const Node&, unsigned v) { return v; };
    std::function<unsigned(const Node&, unsigned)> caught = [](const Node&, unsigned v) { return v; };

    unsigned over(const Nodes& block, unsigned v) {
        unsigned end = 0;
        for (int round = 0; round < 40; ++round) {
            const std::map<std::string, unsigned> before = labels_;
            end = run(block, v);
            if (labels_ == before) break;
        }
        return end;
    }

private:
    unsigned run(const Nodes& block, unsigned v) {
        for (const Node& n : block) v = one(n, v);
        return v;
    }
    unsigned one(const Node& n, unsigned v) {
        const auto say = [&](const std::string& s, unsigned x) { return x ? step(s, x) : 0u; };
        switch (n.kind) {
        case Node::Kind::Plain:
            if (is_label(n.head)) return v | labels_[n.head.substr(0, n.head.size() - 1)];
            if (n.head.starts_with("case ") || n.head == "default:") return v | cases_;
            if (is_goto(n.head)) return labels_[label_of(n.head)] |= v, 0;
            if (n.head == "break;") return breaks_ |= v, 0;
            if (n.head == "continue;") return again_ |= v, 0;
            v = say(n.head, v);
            return n.head.starts_with("return") ? 0 : v;
        case Node::Kind::If: {
            v = say(n.head, v);
            const unsigned a = run(n.body, v);
            return a | run(n.other, v);
        }
        case Node::Kind::Try: {
            const unsigned a = run(n.body, entering(n, v));
            return a | run(n.other, v ? caught(n, v) : 0);
        }
        case Node::Kind::Switch: {
            v = say(n.head, v);
            const unsigned kept_breaks = std::exchange(breaks_, 0), kept_cases = std::exchange(cases_, v);
            const unsigned a = run(n.body, 0);
            cases_ = kept_cases;
            return a | std::exchange(breaks_, kept_breaks) | v;
        }
        case Node::Kind::Loop:
        case Node::Kind::Do: {
            const unsigned kept_breaks = std::exchange(breaks_, 0), kept_again = std::exchange(again_, 0);
            unsigned head = v, end = 0;
            for (int round = 0; round < 8; ++round) {
                const unsigned in = n.kind == Node::Kind::Loop ? say(n.head, head) : head;
                unsigned out = run(n.body, in) | again_;
                if (n.kind == Node::Kind::Do) out = say(n.foot, out);
                end = n.kind == Node::Kind::Do ? out : in;
                if ((head | out) == head) break;
                head |= out;
            }
            again_ = kept_again;
            return end | std::exchange(breaks_, kept_breaks);
        }
        }
        return v;
    }
    std::map<std::string, unsigned> labels_;
    unsigned breaks_ = 0, again_ = 0, cases_ = 0;
};

bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
std::size_t find_word(std::string_view s, std::string_view w, std::size_t from = 0) {
    for (std::size_t i = s.find(w, from); i != std::string_view::npos; i = s.find(w, i + 1))
        if ((i == 0 || !word_char(s[i - 1])) && (i + w.size() == s.size() || !word_char(s[i + w.size()]))) return i;
    return std::string_view::npos;
}

// Whether a statement can raise nothing: it calls nothing, divides by nothing and reads or writes no memory but by a variable's name.
bool harmless(std::string_view s) {
    if (s.find("->") != std::string_view::npos || s.find_first_of("[/%") != std::string_view::npos) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '*' && i + 1 < s.size() && s[i + 1] != ')' && s[i + 1] != '*') return false;   // (`(char *)p` is a cast)
        if (s[i] != '(' || i == 0 || !word_char(s[i - 1])) continue;
        std::size_t from = i;
        while (from > 0 && word_char(s[from - 1])) --from;
        const std::string_view name = s.substr(from, i - from);
        if (std::ranges::any_of(name, [](char c) { return c >= 'a' && c <= 'z'; })) return false;   // (SUB42 and its like only take a value apart)
    }
    return true;
}

template <class F> void every(Nodes& block, const F& f) {
    for (std::size_t i = 0; i < block.size(); ++i) {
        f(block, i);
        if (i >= block.size()) break;
        every(block[i].body, f);
        every(block[i].other, f);
    }
}
void strings(const Nodes& block, std::set<const std::string*>& out) {
    for (const Node& n : block) {
        out.insert({&n.head, &n.foot});
        strings(n.body, out);
        strings(n.other, out);
    }
}

class Writer {
public:
    Writer(Nodes& root, const Frame& frame) : root_(root), frame_(frame) {}

    bool run() {
        if (!keeps()) return false;
        for (const Marker& m : frame_.markers)
            if (m.enters && !begin(m)) return false;
        std::vector<const Node*> tries;
        gather(root_, tries);
        for (std::size_t level = 0; level < frame_.enclosing.size(); ++level)
            if (!level_agrees(static_cast<int>(level), tries)) return false;
        for (const Node* t : tries)
            if (!closed(*t) || !values_kept(*t)) return false;
        every(root_, [&](Nodes& block, std::size_t i) {
            while (i < block.size() && ends(block[i])) block.erase(block.begin() + static_cast<std::ptrdiff_t>(i));
        });
        drop_own_words();
        return true;
    }

private:
    static bool is_frame(const Node& n) { return n.kind == Node::Kind::Plain && (n.head.starts_with("struct {") || n.head.starts_with("volatile struct {")) && n.head.find("} _f;") != std::string::npos; }

    // `kKeeps(&local);` taken out, and the local declared `volatile`: the handler finds it as the `__try` left it.
    bool keeps() {
        bool fine = true;
        const std::string call = std::string(kKeeps) + "(";
        every(root_, [&](Nodes& block, std::size_t i) {
            while (i < block.size() && block[i].kind == Node::Kind::Plain && block[i].head.starts_with(call)) {
                std::string_view given = std::string_view(block[i].head).substr(call.size());
                if (!given.ends_with(");")) return void(fine = false);
                given.remove_suffix(2);
                while (given.starts_with("(")) {   // (a cast)
                    const std::size_t end = closing(given, 0);
                    if (end == std::string_view::npos || end + 1 >= given.size()) break;
                    given.remove_prefix(end + 1);
                }
                if (given.starts_with("&")) given.remove_prefix(1);
                if (given.starts_with("_f.")) given = "_f";   // (the structure the frame's locals are in)
                if (given.empty() || !std::ranges::all_of(given, word_char)) return void(fine = false);
                if (given != "0") kept_.emplace(given);
                block.erase(block.begin() + static_cast<std::ptrdiff_t>(i));
            }
        });
        for (const std::string& name : kept_) {
            const auto declares = [&](const Node& n) {   // `int4 iStack_20;`, `int4 *piStack_20;`, `uint1 auStack_30 [16];`, `struct { ... } _f;`
                if (name == "_f") return is_frame(n);
                const std::size_t at = find_word(n.head, name);
                return n.kind == Node::Kind::Plain && at != std::string::npos && at != 0 && !n.head.starts_with("return") && n.head.find_first_of("=(") == std::string::npos &&
                       (n.head[at + name.size()] == ';' || n.head.substr(at + name.size(), 2) == " [");
            };
            const auto found = std::ranges::find_if(root_, declares);
            if (found == root_.end()) return false;
            const std::size_t at = find_word(found->head, name);
            if (found->head[at - 1] == '*') found->head.insert(at, " volatile ");
            else found->head.insert(0, "volatile ");
        }
        return fine;
    }

    // The name a cell has in the C (`iRamc0010004`), at `at`.
    static bool is_cell(std::string_view name, Va cell) {
        const std::size_t ram = name.find("Ram");
        if (ram == std::string_view::npos || !std::ranges::all_of(name, word_char)) return false;
        std::string_view digits = name.substr(ram + 3);
        digits = digits.substr(0, digits.find('_'));
        return text::parse_int<Va>(digits, 16) == cell;
    }
    std::optional<int> ends(const Node& n) const {
        if (n.kind != Node::Kind::Plain) return std::nullopt;
        const std::size_t equals = n.head.find(" = ");
        if (equals == std::string::npos) return std::nullopt;
        for (const Marker& m : frame_.markers)
            if (!m.enters && is_cell(std::string_view(n.head).substr(0, equals), m.cell)) return m.level;
        return std::nullopt;
    }

    // The frame's own four words (the level, the table, the handler, the frame before), which the C has as locals that are only set: `__try` makes them.
    void drop_own_words() {
        for (const std::string_view at : {"Stack_8", "Stack_c", "Stack_10", "Stack_14"}) {
            std::set<const std::string*> all;
            strings(root_, all);
            for (const Node& n : root_)
                if (is_frame(n)) all.erase(&n.head);   // (the structure keeps its form)
            std::set<std::string> names;
            for (const std::string* s : all)
                for (std::size_t i = s->find(at); i != std::string::npos; i = s->find(at, i + 1)) {
                    std::size_t from = i, to = i + at.size();
                    while (from > 0 && word_char((*s)[from - 1])) --from;
                    if (to == s->size() || !word_char((*s)[to])) names.insert(s->substr(from, to - from));
                }
            for (const std::string& name : names) {
                const auto only_set = [&](const Node& n) {   // `xStack_8 = 0xffffffff;`, `xunknown4 xStack_8;`
                    if (n.kind != Node::Kind::Plain || find_word(n.head, name) == std::string::npos) return false;
                    if (n.head.ends_with(" " + name + ";") && n.head.find_first_of("=(") == std::string::npos && !n.head.starts_with("return")) return true;
                    const std::string_view set = std::string_view(n.head).substr(n.head.starts_with("_f.") ? 3 : 0);
                    return set.starts_with(name + " = ") && find_word(set, name, name.size()) == std::string::npos && harmless(set);
                };
                if (static_cast<std::size_t>(std::ranges::count_if(all, [&](const std::string* s) { return find_word(*s, name) != std::string::npos; })) !=
                    static_cast<std::size_t>(std::ranges::count_if(root_, only_set)))
                    continue;
                std::erase_if(root_, only_set);
            }
        }
    }

    // The `if` that asks whether the handler runs, made a `__try`.
    bool begin(const Marker& m) {
        bool done = false, fine = true;
        every(root_, [&](Nodes& block, std::size_t i) {
            if (done || block[i].kind != Node::Kind::If) return;
            const std::string head = block[i].head.substr(4, block[i].head.size() - 5);
            const auto asked = [&](std::string_view s) {
                const std::size_t op = s.find(' ');
                return op != std::string_view::npos && is_cell(s.substr(0, op), m.cell + 4) ? s.substr(op) : std::string_view();
            };
            std::string_view asks = head;
            std::string before, after;   // `before && (cell == 0) && after`
            bool either = false;         // `before || (cell != 0)`
            if (asked(asks).empty()) {
                for (const std::string_view with : {" && ", " || "}) {
                    std::vector<std::string_view> parts;
                    parts_of(head, with, parts);
                    const auto at = std::ranges::find_if(parts, [&](std::string_view p) { return !asked(p).empty(); });
                    if (at == parts.end()) continue;
                    for (auto p = parts.begin(); p != parts.end(); ++p) {
                        std::string& to = p < at ? before : after;
                        if (p != at) to += (to.empty() ? "" : std::string(with)) + "(" + std::string(*p) + ")";
                    }
                    either = with == " || ";
                    asks = *at;
                    break;
                }
            }
            const std::string_view compared = asked(asks);
            if (compared.empty()) return;
            done = true;
            if (either) {   // what the handler does is done without an exception too: it is short, and is said twice
                if (compared != " != 0" || !after.empty() || !shorter(block[i].body, 4) || block[i].other.empty()) return void(fine = false);
                Node t{.kind = Node::Kind::Try, .level = m.level};
                t.body = std::move(block[i].other);
                t.other = block[i].body;
                if (m.filters && (!filter(t, m))) return void(fine = false);
                block[i].head = "if (" + plain(before) + ")";
                block[i].other.clear();
                block[i].other.push_back(std::move(t));
                split(block[i].other, 0);
                return;
            }
            if (!after.empty()) {
                if (compared != " == 0" || !block[i].other.empty()) return void(fine = false);
                Node rest{.kind = Node::Kind::If, .head = "if (" + plain(after) + ")"};
                rest.body = std::move(block[i].body);
                block[i].body.clear();
                block[i].body.push_back(std::move(rest));
            }
            if (compared != " == 0" && compared != " != 0") return void(fine = false);
            Node t{.kind = Node::Kind::Try, .level = m.level};
            t.body = std::move(block[i].body);
            t.other = std::move(block[i].other);
            if (compared == " != 0") {
                std::swap(t.body, t.other);
                if (t.body.empty()) {   // `if (caught) { ...; return; }`: what follows is the body
                    if (!leaves(t.other)) return void(fine = false);
                    t.body.assign(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.end()));
                    block.resize(i + 1);
                }
            }
            if (m.filters && !filter(t, m)) return void(fine = false);
            if (!before.empty()) {
                if (compared != " == 0" || !t.other.empty()) return void(fine = false);
                Node around{.kind = Node::Kind::If, .head = "if (" + plain(before) + ")"};
                around.body.push_back(std::move(t));
                block[i] = std::move(around);
                split(block[i].body, 0);
            } else {
                block[i] = std::move(t);
                split(block, i);
            }
        });
        return done && fine;
    }
    // The filter's statements, which the way to the handler begins with, made the `__except`'s expression.
    static bool filter(Node& t, const Marker& m) {
        every(t.other, [&](Nodes& block, std::size_t i) { say_code(block[i].head, m.cell), say_code(block[i].foot, m.cell); });
        std::vector<std::string> parts;
        Nodes saved;   // `code = _exception_code();`: the handler can ask for itself
        for (std::size_t i = 0; i < t.other.size(); ++i) {
            const Node& n = t.other[i];
            if (n.kind != Node::Kind::Plain || !n.head.ends_with(";") || n.head.starts_with("return") || is_goto(n.head) || n.head == "break;" || n.head == "continue;") return false;
            std::string s = n.head.substr(0, n.head.size() - 1);
            const std::size_t equals = s.find(" = ");
            if (equals != std::string::npos && is_cell(std::string_view(s).substr(0, equals), m.cell + 8)) {
                parts.push_back(s.substr(equals + 3));
                t.filter.clear();
                for (std::string& p : parts) {
                    say_told(p, m.cell);
                    t.filter += (t.filter.empty() ? "" : ",") + p;
                }
                t.other.erase(t.other.begin(), t.other.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                t.other.insert(t.other.begin(), std::make_move_iterator(saved.begin()), std::make_move_iterator(saved.end()));
                return true;
            }
            if (equals == std::string::npos) parts.push_back(std::move(s));
            else if (std::ranges::all_of(s.substr(0, equals), [](char c) { return word_char(c) || c == '.'; }) && s.substr(equals + 3) == "_exception_code()") saved.push_back(n);
            else return false;   // (a filter that gives a local a value: the handler would not find it there)
        }
        return false;
    }
    // Each `**cell`, however it is cast -- the first word of the first thing the exception's pointers lead to -- is its code.
    static void say_code(std::string& s, Va cell) {
        for (std::size_t from = 0;;) {
            const auto [at, end] = cell_in(s, cell, from);
            if (at == std::string::npos) return;
            from = end;
            std::size_t start = at;
            int stars = 0;
            while (start > 0 && stars < 2) {
                if (s[start - 1] == '*') {
                    ++stars, --start;
                } else if (s[start - 1] == ')') {
                    const std::size_t open = s.rfind('(', start - 1);
                    if (open == std::string::npos || !std::ranges::all_of(s.substr(open + 1, start - open - 2), [](char c) { return word_char(c) || c == ' ' || c == '*'; })) break;
                    start = open;
                } else {
                    break;
                }
            }
            if (stars != 2 || (end < s.size() && (s[end] == '[' || s[end] == '-'))) continue;
            s.replace(start, end - start, "_exception_code()");
            from = start;
        }
    }
    static void say_told(std::string& s, Va cell) {
        for (auto [at, end] = cell_in(s, cell, 0); at != std::string::npos; std::tie(at, end) = cell_in(s, cell, 0)) s.replace(at, end - at, "(int4)_exception_info()");
    }
    static std::pair<std::size_t, std::size_t> cell_in(std::string_view s, Va cell, std::size_t from) {
        for (std::size_t i = from; i < s.size();) {
            if (!word_char(s[i])) {
                ++i;
                continue;
            }
            std::size_t end = i;
            while (end < s.size() && word_char(s[end])) ++end;
            if (is_cell(s.substr(i, end - i), cell)) return {i, end};
            i = end;
        }
        return {std::string_view::npos, 0};
    }
    // The operands of a condition's `&&` or `||`, those of one inside another with them, without their parentheses.
    static void parts_of(std::string_view s, std::string_view with, std::vector<std::string_view>& out) {
        while (s.starts_with("(") && closing(s, 0) == s.size() - 1) s = s.substr(1, s.size() - 2);
        std::size_t from = 0;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '(') {
                i = closing(s, i);
                if (i == std::string_view::npos) break;
            } else if (s.substr(i).starts_with(with)) {
                parts_of(s.substr(from, i - from), with, out);
                from = i + with.size();
                i = from - 1;
            }
        }
        if (from == 0) out.push_back(s);
        else parts_of(s.substr(from), with, out);
    }
    // Whether a block is a few statements and nothing else.
    static bool shorter(const Nodes& block, std::size_t most) {
        return block.size() <= most && std::ranges::all_of(block, [](const Node& n) { return n.kind == Node::Kind::Plain && !is_label(n.head); });
    }
    static std::string plain(const std::string& s) { return s.starts_with("(") && closing(s, 0) == s.size() - 1 ? s.substr(1, s.size() - 2) : s; }

    // What follows the end of the `__try` in its body, moved behind it when it could raise something.
    void split(Nodes& block, std::size_t i) {
        Node& t = block[i];
        const auto end = std::ranges::find_if(t.body, [&](const Node& n) { return ends(n) == t.level; });
        if (end == t.body.end()) return;
        Nodes tail(std::make_move_iterator(end + 1), std::make_move_iterator(t.body.end()));
        t.body.erase(end + 1, t.body.end());
        std::set<const std::string*> all;
        strings(tail, all);
        if (std::ranges::all_of(all, [&](const std::string* s) { return harmless(*s) && !is_goto(*s) && *s != "break;" && *s != "continue;"; })) {
            t.body.insert(t.body.end(), std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
            return;
        }
        Nodes rest(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.end()));
        block.resize(i + 1);
        Node& now = block[i];
        const bool joins = !leaves(now.other);   // (the handler goes on with what is behind the whole)
        std::string label;
        if (joins && leaves(tail) && leaves(rest) && std::ranges::none_of(rest, [](const Node& n) { return is_label(n.head); })) {
            now.other.insert(now.other.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
            rest.clear();
        } else if (joins) {
            label = std::format("after_try_{}", ++labels_);
            now.other.push_back({.head = "goto " + label + ";"});
        }
        block.insert(block.end(), std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
        if (!label.empty()) block.push_back({.head = label + ":"}), block.push_back({.head = ";"});
        block.insert(block.end(), std::make_move_iterator(rest.begin()), std::make_move_iterator(rest.end()));
    }

    static void gather(const Nodes& block, std::vector<const Node*>& out) {
        for (const Node& n : block) {
            if (n.kind == Node::Kind::Try) out.push_back(&n);
            gather(n.body, out);
            gather(n.other, out);
        }
    }

    // Whatever can raise something is inside the words `__try { }` exactly where the original was in that `__try`.
    bool level_agrees(int level, const std::vector<const Node*>& tries) const {
        std::set<const std::string*> inside;
        for (const Node* t : tries)
            if (t->level == level) strings(t->body, inside);
        bool agrees = true;
        Walk walk;
        walk.entering = [&](const Node& t, unsigned v) { return t.level == level && v ? 2u : v; };
        walk.caught = [&](const Node& t, unsigned v) { return t.level == level ? 1u : v; };
        walk.step = [&](const std::string& s, unsigned v) {
            if (ends(Node{.head = s}) == level) return 1u;
            if (v != (inside.contains(&s) ? 2u : 1u) && !harmless(s)) agrees = false;
            return v;
        };
        walk.over(root_, 1);
        return agrees;
    }

    // Nothing jumps into or out of the `__try` or its handler, but for the handler's way out. (OpenWatcom leaves the `__try` it jumps out of in force.)
    bool closed(const Node& t) const {
        const auto jumps = [](const Nodes& block, std::set<std::string>& to, std::set<std::string>& here) {
            const auto go = [&](const auto& self, const Nodes& b, bool loop, bool either) -> bool {
                for (const Node& n : b) {
                    if (n.kind == Node::Kind::Plain) {
                        if (is_goto(n.head)) to.insert(label_of(n.head));
                        else if (is_label(n.head)) here.insert(n.head.substr(0, n.head.size() - 1));
                        else if ((n.head == "break;" && !either) || (n.head == "continue;" && !loop)) return false;
                    }
                    const bool l = loop || n.kind == Node::Kind::Loop || n.kind == Node::Kind::Do;
                    if (!self(self, n.body, l, either || l || n.kind == Node::Kind::Switch) || !self(self, n.other, loop, either)) return false;
                }
                return true;
            };
            return go(go, block, false, false);
        };
        std::set<std::string> to, here, handler_to, handler, all_to, all;
        if (!jumps(t.body, to, here)) return false;
        (void)jumps(t.other, handler_to, handler);
        (void)jumps(root_, all_to, all);
        if (std::ranges::any_of(to, [&](const std::string& l) { return !here.contains(l); })) return false;
        // (a label of either that something elsewhere names)
        return count(root_, here) == count(t.body, here) && count(root_, handler) == count(t.other, handler);
    }
    static std::size_t count(const Nodes& block, const std::set<std::string>& labels) {
        std::set<const std::string*> all;
        strings(block, all);
        return static_cast<std::size_t>(std::ranges::count_if(all, [&](const std::string* s) { return is_goto(*s) && labels.contains(label_of(*s)); }));
    }

    // The decompiler has the handler begin with the values from before the `__try`: a variable the body gives another, and that is used from the handler
    // on, would have the wrong one there.
    bool values_kept(const Node& t) const {
        std::set<const std::string*> body;
        strings(t.body, body);
        std::set<std::string> given;
        for (const std::string* s : body)
            for (std::size_t at = s->find(" = "); at != std::string::npos; at = s->find(" = ", at + 1)) {
                std::size_t from = at;
                while (from > 0 && word_char((*s)[from - 1])) --from;
                if (from < at && (from == 0 || (*s)[from - 1] == '(' || (*s)[from - 1] == ' ')) given.insert(s->substr(from, at - from));
            }
        for (const std::string& v : given) {
            if (kept_.contains(v)) continue;
            if (find_word(t.filter, v) != std::string::npos) return false;
            if (v.find("Ram") != std::string::npos) continue;   // (a global is where it was)
            bool used = false;
            Walk walk;
            walk.caught = [&](const Node& n, unsigned now) { return &n == &t ? now | 1u : now; };
            walk.step = [&](const std::string& s, unsigned now) {
                if (!(now & 1u) || find_word(s, v) == std::string::npos) return now;
                if (s.starts_with(v + " = ") && find_word(s, v, v.size()) == std::string::npos) return 2u;
                used = true;
                return now;
            };
            walk.over(root_, 2);
            if (used) return false;
        }
        return true;
    }

    Nodes& root_;
    const Frame& frame_;
    int labels_ = 0;
    std::set<std::string> kept_;   // the locals that are given to kKeeps
};

}  // namespace

Shown show(const formats::pe::Image& image, std::span<const Va> functions, const std::filesystem::path& outdir) {
    Shown out;
    const Va base = static_cast<Va>(image.header().image_base);
    Va end = 0;
    for (const formats::pe::Section& s : image.sections()) end = std::max(end, base + static_cast<Va>(s.virtual_address) + static_cast<Va>(std::max(s.virtual_size, s.raw_size)));
    const Va cells = (end + 0xFFFFF) & ~Va{0xFFFF}, code_at = cells + kCells;
    if (code_at + 0x100000 >= 0xE0000000) return out;   // (the decompiler keeps the imports there)
    Va cell = cells;
    Bytes code = kKeepsCode;
    std::map<Va, Bytes> shown;
    for (const Va va : functions) {
        Function f(image, base, va);
        std::string why = f.read();
        if (why == "not a frame of this form") continue;
        if (why.empty()) {
            Frame frame;
            Bytes with = code;
            Va next = cell;
            if (!f.patch(shown, with, code_at, next, frame)) why = "a store of its __try's number is where a jump does not fit";
            else if (frame.markers.empty()) why = "it is never in one of its __try";
            else if (next < code_at) {
                code = std::move(with);
                cell = next;
                out.frames.emplace(va, std::move(frame));
            } else {
                break;
            }
        }
        if (!why.empty()) out.refused.emplace(va, std::move(why));
    }
    if (out.frames.empty()) return out;
    const std::filesystem::path file = outdir / "tries.bin";
    Bytes all;
    const auto line = [&](Va at, const Bytes& b) {
        out.lines.push_back(std::format("bytes\t{:x}\t{}\t{:x}\t{:x}", at, fs::to_text(std::filesystem::absolute(file).lexically_normal().make_preferred()), all.size(), b.size()));
        all.insert(all.end(), b.begin(), b.end());
    };
    for (const auto& [at, b] : shown) line(at, b);
    line(cells, Bytes(static_cast<std::size_t>(cell - cells), 0));
    line(code_at, code);
    out.lines.push_back(std::format("F\t{:x}\t{}\t4", code_at, kKeeps));
    fs::write_file(file, all);
    return out;
}

std::set<Va> inside(const formats::pe::Image& image, Va function) {
    return Function(image, static_cast<Va>(image.header().image_base), function).filters_and_handlers();
}

std::optional<std::string> written(std::string_view text, const Frame& frame) {
    const std::size_t open = text.find("\n{");
    if (open == std::string_view::npos) return std::nullopt;
    Reader reader(text.substr(open + 2));
    Nodes root;
    if (!reader.block(root) || !reader.at_end()) return std::nullopt;
    Writer writer(root, frame);
    if (!writer.run()) return std::nullopt;
    std::string out(text.substr(0, open + 2));
    out += "\n";
    write(out, root, 1);
    out += "}";
    if (out.find(kKeeps) != std::string::npos) return std::nullopt;
    // (a marker that is still named was somewhere else than where one can stand)
    for (const Marker& m : frame.markers)
        for (const Va at : {m.cell, m.cell + 4, m.cell + (m.filters ? 8 : 0)})
            if (out.find(std::format("Ram{:08x}", at)) != std::string::npos) return std::nullopt;
    return out;
}

}  // namespace cb::decompile::tries
