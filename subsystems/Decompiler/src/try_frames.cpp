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
#include <utility>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "formats/pe_functions.hpp"

namespace cb::decompile::tries {

namespace {

constexpr std::size_t kMostInstructions = 20000;
constexpr Va kCells = 0x10000;   // room for the cells, before the markers' code

struct Insn {
    Va at = 0;
    std::size_t size = 0;
    std::string name;
    std::vector<std::string> operands;
    std::optional<Va> target;    // of a jump or a call to an address
    std::vector<Va> next;        // where it may go on
};

struct Scope {
    int enclosing = -1;
    Va filter = 0, handler = 0;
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
        for (const Scope& s : scopes_) {
            if (s.filter == 0) return "a __finally";
            if (filter_number(s.filter) != 1) return "a filter with code of its own";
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
            const auto mark = [&](bool enters, int level) {
                frame.markers.push_back({enters, level, cell});
                if (!enters) {
                    code.insert(code.end(), {0xC7, 0x05});
                    word(code, cell);
                    word(code, 1);
                } else {
                    code.insert(code.end(), {0x83, 0x3D});
                    word(code, cell + 4);
                    code.insert(code.end(), {0x00, 0x0F, 0x85});
                    word(code, scopes_[static_cast<std::size_t>(level)].handler - (here() + 4));
                }
                cell += 8;
            };
            code.insert(code.end(), first.begin(), first.end());
            const State& before = states_.at(site);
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

    void follow(Va from) {
        std::vector<Va> todo{from};
        while (!todo.empty() && why_.empty()) {
            const Va at = todo.back();
            todo.pop_back();
            if (code_.contains(at)) continue;
            const Bytes b = bytes(at, 32);
            const auto rows = b.size() < 32 ? std::vector<formats::pe_functions::ListingRow>{} : formats::pe_functions::disassemble_listing(b, 0);
            if (rows.size() < 2 || rows[0].text == "(bad)" || code_.size() > kMostInstructions) {
                why_ = "its code cannot be followed";
                return;
            }
            Insn i;
            i.at = at;
            i.size = rows[1].at;
            const std::string& t = rows[0].text;
            const std::size_t space = t.find(' ');
            i.name = t.substr(0, space);
            if (space != std::string::npos)
                for (const std::string_view o : text::split(std::string_view(t).substr(space + 1), ", ")) i.operands.emplace_back(o);
            const Va after = at + static_cast<Va>(i.size);
            const bool jumps = i.name.starts_with("j") || i.name.starts_with("loop");
            if ((jumps || i.name == "call") && !i.operands.empty())
                if (const auto to = number(i.operands[0])) i.target = static_cast<Va>(static_cast<std::uint32_t>(*to + at));   // (decoded as if at 0)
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
    // goes on to use would be the old one. Such a function is left alone.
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
                if (used_from(scopes_[n].handler, p)) return void(why_ = std::format("its handler uses {} that its __try changes", p.frame ? "a local" : "a global"));
            for (const Place& p : lent)
                if (used_from(scopes_[n].handler, p, true)) return void(why_ = "its handler uses a local whose address it gives away");
        }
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
            line("__except (1) {", deep);   // (EXCEPTION_EXECUTE_HANDLER)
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
                    return n.head.starts_with(name + " = ") && find_word(n.head, name, name.size()) == std::string::npos && harmless(n.head);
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
            std::string_view asks = std::string_view(block[i].head).substr(4);
            asks.remove_suffix(1);
            std::string before;
            if (asks.ends_with(")"))   // `(a != 0) && (cell == 0)`
                if (const std::size_t both = asks.rfind(" && ("); both != std::string_view::npos && closing(asks, both + 4) == asks.size() - 1) {
                    before = asks.substr(0, both);
                    asks = asks.substr(both + 5, asks.size() - both - 6);
                }
            const std::size_t op = asks.find(' ');
            if (op == std::string_view::npos || !is_cell(asks.substr(0, op), m.cell + 4)) return;
            const std::string_view compared = asks.substr(op);
            done = true;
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
    Bytes code;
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
    // (a marker that is still named was somewhere else than where one can stand)
    for (const Marker& m : frame.markers)
        for (const Va at : {m.cell, m.cell + 4})
            if (out.find(std::format("Ram{:08x}", at)) != std::string::npos) return std::nullopt;
    return out;
}

}  // namespace cb::decompile::tries
