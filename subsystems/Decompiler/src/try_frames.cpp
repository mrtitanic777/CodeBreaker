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
    bool away = false;           // `jmp dword ptr [an import]`: a call and a return in one
    bool pushes_way = false;     // `push <address>` in front of the code of a `__finally`, whose `ret` goes there: a call in code made small
    bool unwinds = false;        // `push N / lea eax, [ebp - 10h] / push eax / call __local_unwind2 / add esp, 8`, taken for the `mov [ebp - 4], N` it comes to
    bool jumps() const { return name.starts_with("j") || name.starts_with("loop"); }
    bool ends() const { return away || name.starts_with("ret"); }
};

struct Scope {
    int enclosing = -1;
    Va filter = 0, handler = 0;
    std::vector<Insn> asks;      // the filter's code, one piece after the other, with a jump of no bytes where one goes on in another; none for a filter that is the number 1
    std::set<Va> keeps;          // the locals its handler uses and its `__try` changes, or gives the address of away
    bool keeps_global = false;   // ... or a global
    std::vector<Insn> block;     // the code of a `__finally`
    Va called = 0;               // ... and where it is called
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
        // (nothing says where the table ends, and the next function's may be right behind it: the rows are those whose number the code gives)
        const std::vector<Scope> rows = scopes_;
        rows_ = rows.size();
        for (std::size_t most = 1; most != 0; most = std::exchange(wanted_, 0)) {
            scopes_.assign(rows.begin(), rows.begin() + static_cast<std::ptrdiff_t>(most));
            code_.clear(), states_.clear(), sites_.clear();
            follow(start_);
            for (const Scope& s : scopes_) follow(s.handler);
            if (!why_.empty()) return why_;
            levels();
        }
        if (!why_.empty()) return why_;
        for (Scope& s : scopes_) {
            if (s.filter == 0) {
                if (const std::string why = finally_block(s); !why.empty()) return why;
                continue;
            }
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

    // What the code before the end of a `__try` at `site` has only read: a register it loads from memory and uses for nothing (`mov al, [ecx]`: whether the
    // place can be read is all that is asked). The value is given to kKeeps, or the decompiler would leave the read out, and nothing could raise an exception.
    struct Read { std::uint8_t reg = 0; int size = 4; };
    std::vector<Read> only_read(Va site, const std::set<Va>& targets, const std::set<Va>& kept) const {
        static constexpr std::array<std::array<std::string_view, 3>, 8> kNames = {{{"eax", "ax", "al"}, {"ecx", "cx", "cl"}, {"edx", "dx", "dl"}, {"ebx", "bx", "bl"}, {"esp", "sp", "-"},
                                                                                     {"ebp", "bp", "-"}, {"esi", "si", "-"}, {"edi", "di", "-"}}};
        const auto named = [](std::string_view text, std::size_t r) {
            const auto word = [&](std::string_view w) {
                for (std::size_t i = text.find(w); i != std::string_view::npos; i = text.find(w, i + 1)) {
                    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
                    if ((i == 0 || !letter(text[i - 1])) && (i + w.size() == text.size() || !letter(text[i + w.size()]))) return true;
                }
                return false;
            };
            return word(kNames[r][0]) || word(kNames[r][1]) || word(kNames[r][2]) || (r < 4 && word(std::string(1, kNames[r][1][0]) + "h"));
        };
        std::vector<Read> out;
        std::set<std::size_t> used;   // (or known)
        auto at = code_.find(site);
        for (int steps = 0; steps < 12 && at != code_.begin() && at != code_.end() && !targets.contains(at->first); ++steps) {
            const auto before = std::prev(at);
            if (before->first + static_cast<Va>(before->second.size) != at->first) break;
            at = before;
            const Insn& in = at->second;
            if (in.jumps() || in.name == "call" || in.next.size() != 1) break;
            const bool loads = in.name == "mov" && in.operands.size() == 2 && in.operands[1].find('[') != std::string::npos && in.operands[1].find("[ebp") == std::string::npos &&
                               in.operands[1].find(':') == std::string::npos && in.operands[0].find('[') == std::string::npos;
            const auto into = in.name == "mov" && in.operands.size() == 2 ? place_of(in.operands[0]) : std::nullopt;
            const bool puts_away = into && into->frame && into->at < 0 && !kept.contains(into->at);   // (in a local; one the handler uses is kept by itself)
            for (std::size_t r = 0; r < kNames.size(); ++r) {
                if (loads && !used.contains(r))
                    for (int k = 0; k < 3; ++k)
                        if (in.operands[0] == kNames[r][static_cast<std::size_t>(k)]) out.push_back({static_cast<std::uint8_t>(r), 4 >> k}), used.insert(r);
                if (!puts_away && std::ranges::any_of(in.operands, [&](const std::string& o) { return named(o, r); })) used.insert(r);
            }
        }
        return out;
    }

    // The bytes shown in place of its own ({address: bytes}); its markers, whose code goes to `code`, which is at `code_at`.
    bool patch(std::map<Va, Bytes>& out, Bytes& code, Va code_at, Va& cell, Frame& frame) {
        for (const Scope& s : scopes_) {
            frame.enclosing.push_back(s.enclosing);
            if (!s.block.empty()) frame.finals.insert(s.handler);
        }
        std::set<Va> targets;
        for (const auto& [va, i] : code_) {
            if (i.target) targets.insert(*i.target);
            if (i.next.size() > 2 || (i.name == "jmp" && !i.target && !i.away)) targets.insert(i.next.begin(), i.next.end());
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
        // Each `__finally`, copied behind the markers: its `ret` is a marker of its end, and then the way to behind its call.
        std::vector<Va> handlers;   // (where the way to each handler goes)
        for (std::size_t n = 0; n < scopes_.size(); ++n) {
            const Scope& s = scopes_[n];
            handlers.push_back(s.block.empty() ? s.handler : code_at + static_cast<Va>(code.size()));
            if (s.block.empty()) continue;
            const auto word = [](Bytes& b, Va v) { for (int k = 0; k < 4; ++k) b.push_back(static_cast<std::uint8_t>(v >> (8 * k))); };
            const auto size_of = [](const Insn& i) { return i.ends() ? std::size_t{i.away ? 21u : 15u} : i.name == "jmp" ? std::size_t{5} : i.jumps() ? std::size_t{6} : i.size; };
            std::map<Va, Va> places;
            Va to = handlers.back();
            for (const Insn& i : s.block) places.emplace(i.at, to), to += static_cast<Va>(size_of(i));
            for (const Insn& i : s.block) {
                const Va behind = places.at(i.at) + static_cast<Va>(size_of(i));
                const Bytes own = bytes(i.at, i.size);
                if (i.ends()) {
                    if (i.away) {   // (FF 25: jmp; FF 15: call)
                        append(code, own);
                        code[code.size() - 5] = 0x15;
                    }
                    frame.markers.push_back({.level = static_cast<int>(n), .cell = cell, .done = true});
                    code.insert(code.end(), {0xC7, 0x05});
                    word(code, cell);
                    word(code, 1);
                    code.push_back(0xE9);
                    word(code, code_.at(s.called).next.front() - behind);
                    cell += 8;
                } else if (i.jumps()) {
                    if (i.name == "jmp") code.push_back(0xE9);
                    else code.insert(code.end(), {0x0F, static_cast<std::uint8_t>(0x80 | (own[own[0] == 0x0F ? 1 : 0] & 0x0F))});
                    word(code, places.at(*i.target) - behind);
                } else if (i.name == "call" && i.target) {
                    code.push_back(0xE8);
                    word(code, *i.target - behind);
                } else {
                    append(code, own);
                }
            }
            Bytes jump{0xE9};
            word(jump, handlers.back() - (s.called + 5));
            mine[s.called] = jump;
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
            if (code_.at(site).unwinds && code_.upper_bound(site) != code_.end() && code_.upper_bound(site)->first < site + static_cast<Va>(size)) return false;   // (something goes into the middle of it)
            struct Piece {
                Bytes own;
                std::optional<Va> calls;   // `call` with an address: said from where it goes to
            };
            std::vector<Piece> first, moved;
            const auto along = [&](Va at, std::vector<Piece>& where, bool front) {   // the instruction at `at`, moved to the marker
                const auto it = code_.find(at);
                if (it == code_.end() || (it->second.target && it->second.name != "call") || it->second.next.size() != 1 || sites_.contains(at) || taken.contains(at)) return false;
                if ((it->second.name == "call" && mine.contains(at)) || it->second.pushes_way) return false;   // (the way to a `__finally`)
                const Bytes own = mine.contains(at) ? mine.at(at) : bytes(at, it->second.size);
                where.insert(front ? where.begin() : where.end(), Piece{own, it->second.target});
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
            const auto place = [&](const std::vector<Piece>& pieces) {
                for (const Piece& p : pieces) {
                    if (!p.calls) {
                        append(code, p.own);
                        continue;
                    }
                    code.push_back(0xE8);
                    word(code, *p.calls - (here() + 4));
                }
            };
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
                frame.markers.push_back({.enters = enters, .level = level, .cell = cell, .filters = filters, .unwinds = code_.at(site).unwinds});
                if (!enters) {
                    const std::vector<Read> reads = only_read(site, targets, scope.keeps);
                    if (!scope.keeps.empty() || !reads.empty()) {
                        code.insert(code.end(), {0x50, 0x51, 0x52});   // (push eax, ecx, edx: they may hold something)
                        for (const Read& r : reads) {   // movzx eax, r / push eax / call kKeeps
                            if (r.reg != 0 && r.size == 4) code.insert(code.end(), {0x8B, static_cast<std::uint8_t>(0xC0 | r.reg)});
                            if (r.size != 4) code.insert(code.end(), {0x0F, static_cast<std::uint8_t>(r.size == 1 ? 0xB6 : 0xB7), static_cast<std::uint8_t>(0xC0 | r.reg)});
                            code.insert(code.end(), {0x50, 0xE8});
                            word(code, code_at - (here() + 4));
                            code.insert(code.end(), {0x8B, 0x54, 0x24, 0x00, 0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x44, 0x24, 0x08});   // mov edx, [esp] / mov ecx, [esp + 4] / mov eax, [esp + 8]
                        }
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
                    word(code, first ? 0 : handlers[static_cast<std::size_t>(level)] - (here() + 4));
                    if (first) asked.push_back({code.size(), &scope, cell});
                }
                cell += filters ? 16 : 8;
            };
            place(first);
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
            place(moved);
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
                std::map<Va, Va> places;   // (of the filter's instructions, where they are put)
                Va end_of_it = here();
                const auto size_of = [&](std::size_t k) {
                    const Insn& i = scope->asks[k];
                    return i.ends() ? std::size_t{k + 1 == scope->asks.size() ? 0u : 5u} : i.name == "jmp" ? std::size_t{5} : i.jumps() || told(i) ? std::size_t{6} : i.size;
                };
                for (std::size_t k = 0; k < scope->asks.size(); ++k) {
                    if (scope->asks[k].size != 0) places.emplace(scope->asks[k].at, end_of_it);
                    end_of_it += static_cast<Va>(size_of(k));
                }
                for (std::size_t k = 0; k < scope->asks.size(); ++k) {
                    const Insn& i = scope->asks[k];
                    const Bytes own = bytes(i.at, i.size);
                    if (i.ends()) {   // (where its answer is stored)
                        if (size_of(k) == 0) continue;
                        code.push_back(0xE9);
                        word(code, end_of_it - (here() + 4));
                    } else if (i.jumps()) {
                        if (i.name == "jmp") code.push_back(0xE9);
                        else code.insert(code.end(), {0x0F, static_cast<std::uint8_t>(0x80 | (own[own[0] == 0x0F ? 1 : 0] & 0x0F))});
                        word(code, places.at(*i.target) - (here() + 4));
                    } else if (told(i)) {   // (`[ebp - 14h]`, by its address)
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
                word(code, handlers[static_cast<std::size_t>(scope - scopes_.data())] - (here() + 4));
            }
        }
        // A store that a later one hides, with something between them that may raise an exception: the local is given to kKeeps behind it.
        for (const auto& [store, locals] : hidden_) {
            if (taken.contains(store)) continue;   // (at a marker, where the local is given to it)
            if (sites_.contains(store) || mine.contains(store)) return false;
            if (std::ranges::any_of(scopes_, [&](const Scope& s) { return std::ranges::any_of(s.block, [&](const Insn& i) { return i.at == store; }); })) return false;
            const auto fits = [&](Va at) {
                const auto it = code_.find(at);
                return it != code_.end() && !it->second.jumps() && !it->second.pushes_way && it->second.next.size() == 1 && !sites_.contains(at) && !taken.contains(at) && !mine.contains(at);
            };
            std::vector<Va> moved{store};
            Va from = store, end = store + static_cast<Va>(code_.at(store).size);
            while (end - from < 5) {
                if (!targets.contains(end) && fits(end)) {
                    moved.push_back(end);
                    end += static_cast<Va>(code_.at(end).size);
                    continue;
                }
                const auto here = code_.find(from);
                if (here == code_.begin() || targets.contains(from)) return false;
                const auto before = std::prev(here);
                if (before->first + static_cast<Va>(before->second.size) != from || !fits(before->first)) return false;
                from = before->first;
                moved.insert(moved.begin(), from);
            }
            static constexpr std::array<std::string_view, 9> kFlags{"cmp", "test", "and", "or", "xor", "add", "sub", "inc", "dec"};
            const auto last = std::ranges::find_if(moved | std::views::reverse, [&](Va at) { return hidden_.contains(at); }).base();
            if (const auto next = code_.find(end); next != code_.end() && next->second.jumps() && next->second.name != "jmp" &&
                                                   std::none_of(last, moved.end(), [&](Va at) { return std::ranges::find(kFlags, code_.at(at).name) != kFlags.end(); }))
                return false;   // (it asks for flags that the call of kKeeps does not leave)
            const auto here = [&] { return code_at + static_cast<Va>(code.size()); };
            const auto word = [](Bytes& b, Va v) { for (int k = 0; k < 4; ++k) b.push_back(static_cast<std::uint8_t>(v >> (8 * k))); };
            nops(from, static_cast<std::size_t>(end - from));
            Bytes jump{0xE9};
            word(jump, here() - (from + 5));
            std::ranges::copy(jump, mine[from].begin());
            for (const Va at : moved) {
                const Insn& i = code_.at(at);
                taken.insert(at);
                if (i.name == "call" && i.target) {
                    code.push_back(0xE8);
                    word(code, *i.target - (here() + 4));
                } else {
                    append(code, bytes(at, i.size));
                }
                const auto own = hidden_.find(at);
                if (own == hidden_.end()) continue;
                code.insert(code.end(), {0x50, 0x51, 0x52});
                for (const Va local : own->second) {
                    code.insert(code.end(), {0x8D, 0x85});
                    word(code, local);
                    code.insert(code.end(), {0x50, 0xE8});
                    word(code, code_at - (here() + 4));
                }
                code.insert(code.end(), {0x5A, 0x59, 0x58});
            }
            code.push_back(0xE9);
            word(code, end - (here() + 4));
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
    // Whether an address is of code. (A function's need not be near it: Windows NT has what seldom runs at the end of the program, in FASTFAT 8E72h behind.)
    bool in_code(Va v) const {
        return std::ranges::any_of(image_.sections(), [&](const formats::pe::Section& s) {
            const Va at = base_ + static_cast<Va>(s.virtual_address);
            return s.is_code() && v >= at && v < at + static_cast<Va>(std::max(s.virtual_size, s.raw_size));
        });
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
            for (Va at = start_; at < start_ + static_cast<Va>(i);) {   // (not the next function's, behind one of a few bytes)
                const std::optional<Insn> before = instruction(at);
                if (!before || before->ends() || before->name == "jmp" || before->name.starts_with("int")) return false;
                at += static_cast<Va>(before->size);
            }
            const Va table = *word(start_ + static_cast<Va>(i) + 3);
            while (scopes_.size() < 64) {
                const Va row = table + static_cast<Va>(scopes_.size()) * 12;
                const auto enclosing = word(row), filter = word(row + 4), handler = word(row + 8);
                if (!enclosing || !filter || !handler) break;
                const int around = static_cast<int>(static_cast<std::int32_t>(*enclosing));
                if (around < -1 || around >= static_cast<int>(scopes_.size()) || !in_code(*handler) || (*filter != 0 && !in_code(*filter))) break;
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

    // A filter that uses its frame for what it is told of the exception ([ebp - 14h]) and for locals. It may choose (`code == a || code == b`: every function of
    // the services that a remote call reaches), and its end may be another's (code made small: `jmp` to a `mov eax, 1 / ret`).
    bool filter_code(Scope& s) const {
        std::vector<Insn> code;
        std::set<Va> done;
        std::vector<Va> todo{s.filter};
        bool answers = false;   // (something before its return)
        while (!todo.empty()) {
            Va at = todo.back();
            todo.pop_back();
            bool on = !done.contains(at);
            while (on) {   // one piece
                if (done.contains(at)) {   // (it goes on in one that is there)
                    Insn jump{.at = at, .name = "jmp"};
                    jump.target = at;
                    code.push_back(std::move(jump));
                    break;
                }
                std::optional<Insn> i = instruction(at);
                if (!i || code.size() > 64) return false;
                done.insert(at);
                at += static_cast<Va>(i->size);
                if (i->name.starts_with("ret")) {
                    if (!i->operands.empty()) return false;
                    on = false;
                } else if (i->jumps()) {
                    if (!i->target || i->name.starts_with("loop") || i->name.ends_with("cxz")) return false;
                    todo.push_back(*i->target);
                    on = i->name != "jmp";
                } else {
                    for (const std::string& o : i->operands)
                        if (o.find("ebp") != std::string::npos && !told(*i)) {
                            const auto p = place_of(o);
                            if (!p || !p->frame || (p->at < 0 && p->at + p->bytes > -0x18 && p->at >= -0x18)) return false;
                        }
                    if (i->name.starts_with("int") || std::ranges::any_of(i->operands, [](const std::string& o) { return o == "esp" || o.find("fs:[0]") != std::string::npos; })) {
                        if (i->name != "add") return false;   // (`add esp, 4`: behind a call)
                    }
                    answers = true;
                }
                code.push_back(std::move(*i));
            }
        }
        s.asks = std::move(code);
        return answers;
    }
    // The code of a `__finally`: one piece that ends with a `ret`, called at one place, which nothing else goes into and which goes nowhere else. "" when it is.
    std::string finally_block(Scope& s) const {
        std::set<Va> own;
        std::vector<Va> todo{s.handler};
        while (!todo.empty()) {
            const Va at = todo.back();
            todo.pop_back();
            if (!own.insert(at).second) continue;
            todo.insert(todo.end(), code_.at(at).next.begin(), code_.at(at).next.end());
        }
        const auto ends_or_starts = [&](Va at) { return std::ranges::any_of(scopes_, [&](const Scope& o) { return o.handler == at || o.filter == at; }); };
        for (const Va at : own) {
            const Insn& i = code_.at(at);
            const Va after = at + static_cast<Va>(i.size);
            const bool ret = i.ends();
            if (sites_.contains(at) || (i.target && !i.jumps() && ends_or_starts(*i.target)) || (at != s.handler && ends_or_starts(at))) return "a __finally with a __try in it";
            if ((ret && !i.away && !i.operands.empty()) || (i.jumps() && !i.away && (!i.target || i.name.starts_with("loop") || i.name.ends_with("cxz"))) || i.name.starts_with("int") ||
                std::ranges::any_of(i.operands, [](const std::string& o) { return o.find("fs:[0]") != std::string::npos; }) || (!ret && i.name != "jmp" && !own.contains(after)))
                return "a __finally whose code cannot be moved";
            s.block.push_back(i);
        }
        if (std::ranges::none_of(s.block, [](const Insn& i) { return i.ends(); })) return "a __finally that does not end";
        // (its instructions one behind the other: what lies between two of them would have to come along)
        for (std::size_t k = 0; k + 1 < s.block.size(); ++k)
            if (const Insn& i = s.block[k]; i.name != "jmp" && !i.ends() && s.block[k + 1].at != i.at + static_cast<Va>(i.size)) return "a __finally whose code cannot be moved";
        for (const auto& [at, i] : code_) {
            if (own.contains(at)) continue;
            if ((i.name == "call" && i.target == s.handler) || (i.pushes_way && at + static_cast<Va>(i.size) == s.handler)) {
                if (s.called != 0 || i.size != 5) return "a __finally called at more than one place";
                s.called = at;
            } else if (std::ranges::any_of(i.next, [&](Va to) { return own.contains(to); })) {
                return "a __finally that its function goes on into";
            }
        }
        return s.called == 0 ? "a __finally that nothing but the system calls" : "";
    }
    // `mov eax, [ebp - 14h]`, `push [ebp - 14h]`: the address of what the system tells
    bool told(const Insn& i) const {
        const Bytes b = bytes(i.at, 3);
        return i.size == 3 && b.size() == 3 && b[2] == 0xEC && ((b[0] == 0x8B && (b[1] & 0xC7) == 0x45) || (b[0] == 0xFF && b[1] == 0x75));
    }

    // `return` (or a jump) out of a `__try` with a `__finally`: the runtime is called with the frame and the number of the `__try` it goes back to, and runs what is
    // left. Its bytes and that number; 0 bytes for anything else. (62 functions of Windows NT 4.0's KERNEL32, OLEAUT32, kernel and others.)
    std::pair<std::size_t, int> leaves_by_the_runtime(Va at) const {
        const Bytes b = bytes(at, 15);
        if (b.size() < 15 || b[0] != 0x6A || b[2] != 0x8D || b[3] != 0x45 || b[4] != 0xF0 || b[5] != 0x50) return {};
        const std::size_t call = b[6] == 0xE8 ? 5 : b[6] == 0xFF && b[7] == 0x15 ? 6 : 0;
        if (call == 0 || b[6 + call] != 0x83 || b[7 + call] != 0xC4) return {};
        const std::size_t size = 9 + call;
        return bytes(at + static_cast<Va>(size) - 1, 1) == Bytes{8} ? std::pair{size, static_cast<int>(static_cast<std::int8_t>(b[1]))} : std::pair<std::size_t, int>{};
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
            if (const auto [size, level] = leaves_by_the_runtime(at); size != 0) i = Insn{.at = at, .size = size, .name = "mov", .operands = {"dword ptr [ebp - 4]", std::to_string(level)}, .unwinds = true};
            const Va after = at + static_cast<Va>(i.size);
            const bool jumps = i.jumps();
            if (i.name == "jmp" && !i.target) {
                const std::string& o = i.operands.at(0);
                const std::size_t scaled = std::min(o.find("*4 + 0x"), o.find("*4 - 0x"));   // (less: the table of a kernel's program, above 80000000h)
                if (const auto p = place_of(o); p && !p->frame && i.size == 6) {
                    i.away = true;
                    code_.emplace(at, std::move(i));
                    continue;
                }
                if (scaled == std::string::npos) {
                    why_ = "it goes on at a place that nothing says";
                    return;
                }
                const Va table = number(std::string_view(o).substr(scaled + 5, o.find(']') - scaled - 5)).value_or(0) * (o[scaled + 3] == '-' ? -1 : 1);
                for (Va k = 0; k < 256; ++k) {
                    const auto to = word(table + 4 * k);
                    if (!to || !in_code(*to)) break;
                    i.next.push_back(*to);
                }
            } else if (jumps && i.target) {
                i.next.push_back(*i.target);
                if (i.name != "jmp") i.next.push_back(after);
            } else if (i.name == "push" && i.size == 5 && std::ranges::any_of(scopes_, [&](const Scope& s) { return s.filter == 0 && s.handler == after; }) &&
                       in_code(number(i.operands.at(0)).value_or(0))) {
                i.pushes_way = true;
                i.next.push_back(*number(i.operands[0]));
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
        std::set<Va> targets;
        for (const auto& [at, i] : code_)
            if (i.target) targets.insert(*i.target);
        // `test eax, eax / jne`: EAX is 0 where it does not go (and `je`: where it does)
        const auto no_more = [&](const Insn& i, const State& s, Va to) -> std::optional<std::size_t> {
            if ((i.name != "jne" && i.name != "je") || !i.target || targets.contains(i.at)) return std::nullopt;
            if ((to == *i.target) != (i.name == "je") || *i.target == i.at + static_cast<Va>(i.size)) return std::nullopt;
            const auto here = code_.find(i.at);
            if (here == code_.begin()) return std::nullopt;
            const Insn& asks = std::prev(here)->second;
            if (asks.at + static_cast<Va>(asks.size) != i.at || asks.operands.size() != 2) return std::nullopt;
            const auto r = register_of(asks.operands[0]);
            if (!r || asks.operands[0] != kRegisters[*r]) return std::nullopt;
            if ((asks.name == "test" || asks.name == "or") && asks.operands[1] == asks.operands[0]) return r;
            if (asks.name != "cmp") return std::nullopt;
            const auto other = register_of(asks.operands[1]);
            const auto value = other && asks.operands[1] == kRegisters[*other] ? s.registers[*other] : asks.operands[1].find('[') == std::string::npos ? number(asks.operands[1]) : std::nullopt;
            return value == Va{0} ? r : std::nullopt;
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
                if (level >= static_cast<int>(scopes_.size()) && level < static_cast<int>(rows_)) return void(wanted_ = static_cast<std::size_t>(level) + 1);
                if (level < -1 || level >= static_cast<int>(scopes_.size())) {
                    why_ = "the number of a __try that nothing says";
                    return;
                }
                sites_[at] = level;
                s.levels = {level};
                if (i.unwinds) s.registers[0].reset(), s.registers[1].reset(), s.registers[2].reset();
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
            for (const Va to : i.next) {
                State there = s;
                if (const auto zero = no_more(i, s, to)) there.registers[*zero] = 0;
                reach(to, there);
            }
        }
    }
    static bool frames_own(const Insn& i) {
        return i.name == "mov" && i.operands.size() == 2 &&
               (i.operands[0] == "dword ptr [ebp - 0x18]" || i.operands[1] == "dword ptr [ebp - 0x18]" || i.operands[1] == "dword ptr [ebp - 0x10]");
    }
    static void change(const Insn& i, State& s) {
        const auto forget = [&](std::initializer_list<std::size_t> which) { for (const std::size_t r : which) s.registers[r].reset(); };
        if (i.name == "call" || i.pushes_way) return forget({0, 1, 2});
        const auto begins = [&](std::initializer_list<std::string_view> names) { return std::ranges::any_of(names, [&](std::string_view n) { return i.name.starts_with(n); }); };
        if (const std::string_view what = i.name.starts_with("rep") && !i.operands.empty() ? std::string_view(i.operands[0]) : std::string_view(i.name);
            (what.starts_with("movs") && !what.starts_with("movsx")) || what.starts_with("stos") || what.starts_with("lods") || what.starts_with("scas") || what.starts_with("cmps")) {
            const bool counts = i.name.starts_with("rep"), to_the_end = counts && (what.starts_with("movs") || what.starts_with("stos"));
            if (!what.starts_with("stos") && !what.starts_with("scas")) forget({6});
            if (!what.starts_with("lods")) forget({7});
            else forget({0});
            if (counts) s.registers[1] = to_the_end ? std::optional<Va>(0) : std::nullopt;
            return;
        }
        if (begins({"rep", "loop"})) return forget({0, 1, 6, 7});
        if (begins({"popa", "cpuid"}) || i.name == "xchg") return forget({0, 1, 2, 3, 6, 7});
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
                    else if ((p.at < -0x18 || p.at >= 8) && apart(p)) hidden_stores(static_cast<int>(n), p), scopes_[n].keeps.insert(p.at);
                    else return void(why_ = std::format("its handler uses a local that its __try changes (at {}{:x}h{})", p.at < 0 ? "-" : "+", p.at < 0 ? -p.at : p.at,
                                                        p.at >= -0x18 && p.at < 8 ? "" : ", read in pieces"));
                }
            for (const Place& p : lent)
                if (used_by(scopes_[n], p, true)) {
                    if (p.at >= -0x18 && p.at < 8) return void(why_ = "its handler uses a local whose address it gives away");
                    scopes_[n].keeps.insert(p.at);
                }
        }
    }
    // Whether a local is one thing: whatever uses it begins where it does. (`push [ebp - 1Ch]` of a word, and the address of a byte, say nothing of those behind it.)
    bool apart(const Place& p) const {
        return std::ranges::none_of(code_, [&](const auto& c) {
            return std::ranges::any_of(c.second.operands, [&](const std::string& o) {
                const auto q = place_of(o);
                return q && q->meets(p) && q->at != p.at && !(q->at < p.at && (c.second.name == "lea" || c.second.name == "push"));
            });
        });
    }
    // The stores of a `__try` to a local that the C would not have, though an exception could leave their value there. (Of two with no call between, it has the
    // last one alone; where what lies between raises nothing, nobody sees the first.)
    void hidden_stores(int level, const Place& p) {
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
                    if (raises) hidden_[at].insert(p.at);
                    continue;
                }
                const bool memory = now.name.find("div") != std::string::npos || now.name.starts_with("rep") || std::ranges::any_of(now.operands, [](const std::string& o) {
                    const auto q = place_of(o);
                    return o.find('[') != std::string::npos && !(q && q->frame);
                });
                for (const Va to : now.next) todo.emplace_back(to, raises || (memory && now.name != "lea"));
            }
        }
    }
    bool used_by(const Scope& s, const Place& p, bool any = false) const {
        const bool chooses = std::ranges::any_of(s.asks, [](const Insn& i) { return i.jumps(); });
        for (const Insn& i : s.asks)   // its filter comes first
            for (std::size_t k = 0; k < i.operands.size(); ++k) {
                const auto q = place_of(i.operands[k]);
                if (!q || !q->meets(p)) continue;
                if (k != 0 || !only_writes(i.name)) return true;
                if (!any && !chooses && q->at <= p.at && q->at + q->bytes >= p.at + p.bytes) return false;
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
    std::size_t rows_ = 0, wanted_ = 0;   // of its table: those that may be its own, and how many it is known to use
    std::map<Va, Insn> code_;
    std::map<Va, State> states_;
    std::map<Va, int> sites_;   // where [ebp - 4] is given a number, and the number
    std::map<Va, std::set<Va>> hidden_;   // the stores behind which their locals are given to kKeeps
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
    std::set<std::string> gone;   // ... the variables that only its filter's code gave a value
    bool finally = false;      // ... with a `__finally`, in `other`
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
            // (`L:;`, a label at the end of a block: the label and nothing. SETUPAPI's SelectOEMDriver jumped back into its `__try` from behind it)
            const bool empty = n.kind == Node::Kind::Plain && n.head.ends_with(":;");
            if (empty) n.head.pop_back();
            out.push_back(std::move(n));
            if (empty) out.push_back({.head = ";"});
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
        const auto whole = [&] {
            if (s.starts_with("for (") && closing(s, 4) == std::string_view::npos) return false;   // (a `;` inside its parentheses)
            return s.ends_with(";") || s.ends_with("{") || s.ends_with(":") || s.ends_with("*/");
        };
        while (!whole() && at_ < lines_.size()) s += " " + std::string(lines_[at_++]);
        if (s == "do {") {
            n.kind = Node::Kind::Do;
            if (!block(n.body) || !lines_[at_].starts_with("} while")) return false;
            n.foot = lines_[at_++].substr(2);
            while (!n.foot.ends_with(";") && at_ < lines_.size()) n.foot += " " + std::string(lines_[at_++]);
            return true;
        }
        const bool is_if = s.starts_with("if (");
        if (!is_if && !s.starts_with("while (") && !s.starts_with("while( ") && !s.starts_with("for (") && !s.starts_with("switch (") && !s.starts_with("switch(")) {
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
            line(n.finally ? std::string("__finally {") : "__except (" + n.filter + ") {", deep);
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

// ... or goes on at another place of the loop around it.
bool goes_away(const Nodes& block) {
    if (leaves(block)) return true;
    if (block.empty()) return false;
    const Node& n = block.back();
    if (n.kind == Node::Kind::If) return !n.other.empty() && goes_away(n.body) && goes_away(n.other);
    return n.kind == Node::Kind::Plain && (n.head == "break;" || n.head == "continue;");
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
            const unsigned b = run(n.other, v ? caught(n, v) : 0);
            return n.finally ? run(n.other, a) : a | b;   // (what an exception brings to a `__finally` goes no further)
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
        f(block, i);   // (which may say, by its `i`, that what it looked at is further on now)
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
    Writer(Nodes& root, const Frame& frame, std::string_view heading) : root_(root), frame_(frame), heading_(heading) {}

    bool run() {
        const auto no = [&](std::string reason) { return why = std::move(reason), false; };
        say_answers_first();
        if (!keeps()) return no("a local its handler uses has no place of its own");
        every(root_, [](Nodes& block, std::size_t i) { asks_nothing(block[i].head), asks_nothing(block[i].foot); });
        for (const Marker& m : frame_.markers)
            if (m.enters && is_final(m.level)) join_exits(m);
        for (const Marker& m : frame_.markers)
            if (m.enters && !joined_.contains(m.level) && !begin(m)) return no(asked_ ? "where it begins has a form without words" : "nothing asks where it begins");
        every(root_, [&](Nodes& block, std::size_t i) { enters_at_the_end(block, i); });
        std::vector<const Node*> tries;
        gather(root_, tries);
        for (std::size_t level = 0; level < frame_.enclosing.size(); ++level)
            if (!level_agrees(static_cast<int>(level), tries)) return no("something is in it on one way and not on another");
        every(root_, [&](Nodes& block, std::size_t& i) { jumps_behind(block, i); });
        tries.clear();
        gather(root_, tries);
        for (const Node* t : tries) {
            if (!closed(*t)) return no("the code jumps into it or out of it");
            if (!t->finally && std::ranges::all_of(t->body, [&](const Node& n) { return n.kind == Node::Kind::Plain && (n.head == ";" || is_label(n.head) || ends(n) >= 0); }))
                return no("what it guards is somewhere else");   // (a read that only asks whether there is memory, made one with a later read)
        }
        if (!values_kept(root_)) return no("its handler uses a value it changes: " + changed_);
        every(root_, [&](Nodes& block, std::size_t i) {
            while (i < block.size() && (ends(block[i]) || goes_out(block[i]))) block.erase(block.begin() + static_cast<std::ptrdiff_t>(i));
            if (i > 0 && i == block.size() && block.back().kind == Node::Kind::Plain && is_label(block.back().head)) block.push_back({.head = ";"});   // (a label stands before something)
        });
        drop_own_words();
        return true;
    }

    std::string why;   // (run's `false`)

private:
    static bool is_frame(const Node& n) { return n.kind == Node::Kind::Plain && (n.head.starts_with("struct {") || n.head.starts_with("volatile struct {")) && n.head.find("} _f;") != std::string::npos; }

    // `kKeeps(&local);` taken out, and the local declared `volatile`: the handler finds it as the `__try` left it.
    bool keeps() {
        bool fine = true;
        const std::string call = std::string(kKeeps) + "(";
        every(root_, [&](Nodes& block, std::size_t i) {
            if (block[i].kind == Node::Kind::Plain)   // (`iVar1 = keeps(...);`: what was in EAX, which the handler gives no value)
                if (const std::size_t at = block[i].head.find(" = " + call); at != std::string::npos) {
                    const std::string name = block[i].head.substr(0, at);
                    block[i].head.erase(0, at + 3);
                    block.insert(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, Node{.head = name + " = 0;"});
                }
            while (i < block.size() && block[i].kind == Node::Kind::Plain && block[i].head.starts_with(call)) {
                std::string_view given = std::string_view(block[i].head).substr(call.size());
                if (!given.ends_with(");")) return void(fine = false);
                given.remove_suffix(2);
                while (given.starts_with("(")) {   // (a cast)
                    const std::size_t end = closing(given, 0);
                    if (end == std::string_view::npos || end + 1 >= given.size()) break;
                    given.remove_prefix(end + 1);
                }
                if (!given.starts_with("&") && (!harmless(given) || given.find('*') != std::string_view::npos)) {   // (only_read's: a place that is read, and nothing done with it)
                    if (added_.empty() || !added_.front().head.ends_with(" only_read;")) added_.insert(added_.begin(), Node{.head = "volatile int4 only_read;"});
                    block[i].head = "only_read = (int4)" + std::string(given) + ";";
                    return;
                }
                if (given.starts_with("&")) given.remove_prefix(1);
                if (given.starts_with("_f.")) given = "_f";   // (the structure the frame's locals are in)
                if (given.empty() || !std::ranges::all_of(given, word_char)) return void(fine = false);
                // (a parameter is kept where its address is given away alone: no compiler takes it for unchanged behind a call)
                if (given != "0") (is_parameter(given) ? kept_parameters_ : kept_).emplace(given);
                block.erase(block.begin() + static_cast<std::ptrdiff_t>(i));
            }
        });
        for (const std::string& name : kept_)
            if (!make_volatile(name)) return false;
        return fine;
    }

    // Where a local is declared (`int4 iStack_20;`), in the function's first statements.
    Node* declared(const std::string& name) {
        const auto here = [&](const Node& n) {   // `int4 iStack_20;`, `int4 *piStack_20;`, `uint1 auStack_30 [16];`, `struct { ... } _f;`
                if (name == "_f") return is_frame(n);
                const std::size_t at = find_word(n.head, name);
                return n.kind == Node::Kind::Plain && at != std::string::npos && at != 0 && !n.head.starts_with("return") && n.head.find_first_of("=(") == std::string::npos &&
                       (n.head[at + name.size()] == ';' || n.head.substr(at + name.size(), 2) == " [");
        };
        for (Nodes* in : {&added_, &root_})
            if (const auto at = std::ranges::find_if(*in, here); at != in->end()) return &*at;
        return nullptr;
    }
    bool make_volatile(const std::string& name) {
        Node* const found = declared(name);
        if (found == nullptr) return false;
        if (find_word(found->head, "volatile") != std::string::npos) return true;
        const std::size_t at = find_word(found->head, name);
        if (found->head[at - 1] == '*') found->head.insert(at, " volatile ");
        else found->head.insert(0, "volatile ");
        return true;
    }

    bool is_parameter(std::string_view name) const {
        for (std::size_t at = heading_.find('('); at != std::string_view::npos && (at = find_word(heading_, name, at)) != std::string_view::npos; at += name.size())
            if (const std::size_t end = at + name.size(); end < heading_.size() && (heading_[end] == ',' || heading_[end] == ')')) return true;
        return false;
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
            if (!m.enters && !m.done && !m.unwinds && is_cell(std::string_view(n.head).substr(0, equals), m.cell)) return m.level;
        return std::nullopt;
    }
    // ... or is where the code goes out of it in the middle: in the C the `return` or the jump behind it says so by itself.
    std::optional<int> goes_out(const Node& n) const {
        if (n.kind != Node::Kind::Plain) return std::nullopt;
        const std::size_t equals = n.head.find(" = ");
        if (equals == std::string::npos) return std::nullopt;
        for (const Marker& m : frame_.markers)
            if (m.unwinds && is_cell(std::string_view(n.head).substr(0, equals), m.cell)) return m.level;
        return std::nullopt;
    }
    bool is_left_in_the_middle(int level) const { return std::ranges::any_of(frame_.markers, [&](const Marker& m) { return m.unwinds && m.level == level; }); }
    bool is_final(int level) const { return std::ranges::any_of(frame_.markers, [&](const Marker& m) { return m.done && m.level == level; }); }

    // `_abnormal_termination(0x13818)`, which takes nothing: what is pushed there is the way back from a `__finally` the code runs into.
    static void asks_nothing(std::string& s) {
        static constexpr std::string_view kAsks = "_abnormal_termination(";
        for (std::size_t at = s.find(kAsks); at != std::string::npos; at = s.find(kAsks, at + 1)) {
            const std::size_t open = at + kAsks.size(), end = s.find(')', open);
            if (end != std::string::npos && std::ranges::all_of(s.substr(open, end - open), word_char)) s.erase(open, end - open);
        }
    }

    // Whether a statement marks the end of a level's `__finally`.
    bool finishes(const Node& n, int level) const {
        const std::size_t equals = n.kind == Node::Kind::Plain ? n.head.find(" = ") : std::string::npos;
        return equals != std::string::npos && std::ranges::any_of(frame_.markers, [&](const Marker& m) { return m.done && m.level == level && is_cell(std::string_view(n.head).substr(0, equals), m.cell); });
    }
    static std::string text_of(Nodes::const_iterator from, Nodes::const_iterator to) {
        std::string out;
        write(out, Nodes(from, to), 0);
        return out;
    }

    // `if (caught) { X; end of the __finally; return r; }  ...  if (a) { end of the __try; X; end of the __finally; return r; }  ...`: a function that leaves its
    // `__try` in several places has its `__finally`, X, at each of them. Where all of them say the same, X is said once and they go to the end of the `__try`.
    void join_exits(const Marker& m) {
        bool looked = false;
        every(root_, [&](Nodes& block, std::size_t i) {
            if (looked || block[i].kind != Node::Kind::If) return;
            const std::string head = block[i].head.substr(4, block[i].head.size() - 5);
            const std::size_t op = head.find(' ');
            if (op == std::string::npos || !is_cell(std::string_view(head).substr(0, op), m.cell + 4)) return;
            looked = true;
            if (join_exits(m, block, i, head.substr(op))) joined_.insert(m.level);
            else join_ends(block, i + 1, m.level);
        });
    }
    bool join_exits(const Marker& m, Nodes& block, std::size_t i, std::string_view asked) {
        const bool caught_first = asked == " != 0";
        if (!caught_first && asked != " == 0") return false;
        const auto done = [&](const Node& n) { return finishes(n, m.level); };
        const Nodes& handler = caught_first ? block[i].body : block[i].other;
        const auto last = std::ranges::find_if(handler, done);
        if (last == handler.end() || !leaves(handler)) return false;
        const std::string own = text_of(handler.begin(), last);
        Nodes body = caught_first ? block[i].other : block[i].body;
        body.insert(body.end(), block.begin() + static_cast<std::ptrdiff_t>(i) + 1, block.end());
        std::size_t exits = 0;
        bool same = true;
        std::string after;
        Nodes behind;
        const std::string label = std::format("leave_try_{}", labels_ + 1);
        every(body, [&](Nodes& b, std::size_t k) {
            if (!same || ends(b[k]) != m.level) return;
            same = false;
            const auto end = std::find_if(b.begin() + static_cast<std::ptrdiff_t>(k) + 1, b.end(), done);
            if (end == b.end() || !leaves(b)) return;
            auto from = b.begin() + static_cast<std::ptrdiff_t>(k) + 1;   // (`end of the __try; r = 0; X`: what gives a local its value first belongs to the `__try` as well)
            while (from != end && text_of(from, end) != own) {
                if (from->kind != Node::Kind::Plain || !harmless(from->head) || is_goto(from->head) || is_label(from->head)) return;
                ++from;
            }
            if (text_of(from, end) != own) return;
            const std::string rest = text_of(end + 1, b.end());
            if (exits++ != 0 && rest != after) return;
            after = rest;
            behind.assign(end + 1, b.end());
            b.erase(from, b.end());
            b.erase(b.begin() + static_cast<std::ptrdiff_t>(k));
            b.push_back({.head = "goto " + label + ";"});
            same = true;
        });
        if (!same || exits == 0) return false;
        ++labels_;
        // (the last way out just ends there, and with no other the place needs no name)
        if (body.back().head == "goto " + label + ";") body.pop_back();
        if (count(body, {label}) != 0) body.push_back({.head = label + ":"});
        const auto stops = std::ranges::find_if(frame_.markers, [&](const Marker& e) { return !e.enters && !e.done && e.level == m.level; });
        body.push_back({.head = std::format("xRam{:08x} = 1;", stops->cell)});
        Node t{.kind = Node::Kind::Try, .level = m.level, .finally = true};
        t.other.assign(handler.begin(), last);
        t.body = std::move(body);
        t.other.push_back({.head = std::format("xRam{:08x} = 1;", m.cell)});   // (its end, for join_ends)
        t.other.insert(t.other.end(), behind.begin(), behind.end());
        join_ends(t.other, 0, m.level, m.cell);
        t.other.resize(t.other.size() - behind.size() - 1);
        block.resize(i);
        block.push_back(std::move(t));
        block.insert(block.end(), std::make_move_iterator(behind.begin()), std::make_move_iterator(behind.end()));
        return true;
    }

    // `if (a) { end of the __finally; return r; }  ...  end of the __finally; return r;`: the first is a jump to the second.
    void join_ends(Nodes& block, std::size_t from, int level, std::optional<Va> end = {}) {
        const auto last = std::find_if(block.begin() + static_cast<std::ptrdiff_t>(from), block.end(), [&](const Node& n) {
            return finishes(n, level) || (end && n.kind == Node::Kind::Plain && is_cell(std::string_view(n.head).substr(0, n.head.find(" = ")), *end));
        });
        if (last == block.end() || !leaves(block)) return;
        const std::string after = text_of(last + 1, block.end()), label = std::format("leave_finally_{}", labels_ + 1);
        const std::ptrdiff_t at = last - block.begin();
        std::size_t joined = 0;
        for (std::ptrdiff_t i = static_cast<std::ptrdiff_t>(from); i < at; ++i)
            for (Nodes* inner : {&block[static_cast<std::size_t>(i)].body, &block[static_cast<std::size_t>(i)].other})
                every(*inner, [&](Nodes& b, std::size_t k) {
                    if (!finishes(b[k], level) || text_of(b.begin() + static_cast<std::ptrdiff_t>(k) + 1, b.end()) != after) return;
                    b.resize(k);
                    b.push_back({.head = "goto " + label + ";"});
                    ++joined;
                });
        if (joined == 0) return;
        ++labels_;
        block.insert(block.begin() + at, {Node{.head = label + ":"}, Node{.head = ";"}});
    }

    // What follows a `__try` up to the marker of its `__finally`'s end, made that block.
    bool finish(Nodes& block, std::size_t i) const {
        Node& t = block[i];
        t.finally = true;
        // (`if (caught) goto last; ...; last: ...`: the block's beginning has a label, which only the way of an exception names)
        if (t.other.size() == 1 && is_goto(t.other[0].head)) {
            const std::string label = label_of(t.other[0].head);
            t.other.clear();
            const auto there = [&](const Node& n) { return n.kind == Node::Kind::Plain && n.head == label + ":"; };
            if (count(root_, {label}) != 0) return false;
            if (const auto at = std::ranges::find_if(t.body, there); at != t.body.end()) {
                Nodes tail(std::make_move_iterator(at + 1), std::make_move_iterator(t.body.end()));
                t.body.erase(at, t.body.end());
                block.insert(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
            }
        }
        Node& now = block[i];
        const auto end = std::ranges::find_if(now.body, [&](const Node& n) { return ends(n) == now.level; });
        if (end != now.body.end()) {
            for (auto n = end + 1; n != now.body.end(); ++n)
                if (n->kind != Node::Kind::Plain || !harmless(n->head) || is_goto(n->head) || is_label(n->head) || n->head == "break;" || n->head == "continue;") return false;
        }
        const auto last = std::ranges::find_if(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, block.end(), [&](const Node& n) {
            const std::size_t equals = n.kind == Node::Kind::Plain ? n.head.find(" = ") : std::string::npos;
            return equals != std::string::npos && std::ranges::any_of(frame_.markers, [&](const Marker& m) { return m.done && m.level == now.level && is_cell(std::string_view(n.head).substr(0, equals), m.cell); });
        });
        if (last == block.end()) return false;
        Nodes own(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(last));
        block.erase(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, last + 1);
        std::set<const std::string*> all;
        strings(own, all);
        for (const Node& n : block[i].other) {   // (`iVar1 = 0;` where an exception comes: for what is behind the block, where none goes)
            const std::size_t equals = n.kind == Node::Kind::Plain ? n.head.find(" = ") : std::string::npos;
            if (equals == std::string::npos || !harmless(n.head)) return false;
            const std::string name = n.head.substr(n.head.starts_with("_f.") ? 3 : 0, equals - (n.head.starts_with("_f.") ? 3 : 0));
            if (!std::ranges::all_of(name, word_char) || std::ranges::any_of(all, [&](const std::string* s) { return find_word(*s, name) != std::string::npos; })) return false;
        }
        block[i].other = std::move(own);
        return true;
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
            done = asked_ = true;
            const bool final = is_final(m.level);
            if (final && (either || !before.empty())) return void(fine = false);
            if (either && before.empty() && !after.empty() && compared == " != 0" && !final && shorter(block[i].body, 8) && (leaves(block[i].body) || !block[i].other.empty() || shorter(block[i].body, 4))) {
                // `if (caught || cond) { X } else { Y }`: X is the handler, and done in the `__try` too
                Node t{.kind = Node::Kind::Try, .level = m.level};
                t.other = block[i].body;
                if (m.filters) return void(fine = false);
                say_exception(t.other, m.cell);
                Node asks_rest{.kind = Node::Kind::If, .head = "if (" + plain(after) + ")"};
                asks_rest.body = std::move(block[i].body);
                asks_rest.other = std::move(block[i].other);
                t.body.push_back(std::move(asks_rest));
                if (leaves(t.other)) {
                    t.body.insert(t.body.end(), std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.end()));
                    block.resize(i + 1);
                }
                block[i] = std::move(t);
                share_the_end(block, i), exits_behind(block, i), split(block, i);
                return;
            }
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
                if (compared != " == 0" || (!block[i].other.empty() && (!shorter(block[i].other, 6) || m.filters || final))) return void(fine = false);
                Node rest{.kind = Node::Kind::If, .head = "if (" + plain(after) + ")"};
                rest.body = std::move(block[i].body);
                rest.other = block[i].other;   // (`if (!caught && cond) { } else { X }`: X is done for both)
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
                    std::size_t to = block.size();
                    if (!leaves(t.other) && (final || !goes_away(t.other))) {   // (or only up to where it ends: both go on from there)
                        to = i + 1;
                        while (to < block.size() && ends(block[to]) != m.level) ++to;
                        if (final || to++ == block.size()) return void(fine = false);
                    }
                    t.body.assign(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(to)));
                    block.erase(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, block.begin() + static_cast<std::ptrdiff_t>(to));
                }
            }
            if (m.filters && t.other.empty() && before.empty() && leaves(t.body)) {   // (behind the `__try`: the filter's code, and the handler's)
                t.other.assign(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.end()));
                block.resize(i + 1);
            }
            if (m.filters && !filter(t, m)) return void(fine = false);
            if (!m.filters) {   // (the handler asks for the code itself: `if (caught == 0) { ...; return; }  use(code)` has it behind the `__try`)
                if (t.other.empty() && before.empty() && leaves(t.body)) {
                    if (std::any_of(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, block.end(), [&](const Node& n) { return mentions(n, m.cell); })) {
                        t.other.assign(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.end()));
                        block.resize(i + 1);
                    }
                }
                say_exception(t.other, m.cell);
            }
            if (!before.empty()) {
                if (compared != " == 0" || !t.other.empty()) return void(fine = false);
                Node around{.kind = Node::Kind::If, .head = "if (" + plain(before) + ")"};
                around.body.push_back(std::move(t));
                block[i] = std::move(around);
                std::size_t at = 0;
                exits_behind(block[i].body, at), split(block[i].body, at);
            } else {
                block[i] = std::move(t);
                if (!final) share_the_end(block, i), exits_behind(block, i), split(block, i);
                else if (!finish(block, i)) fine = false;
            }
        });
        if (done && fine) code_outside(m);
        return done && fine;
    }
    static bool mentions(const Node& n, Va cell) {
        return cell_in(n.head, cell, 0).first != std::string::npos || cell_in(n.foot, cell, 0).first != std::string::npos || std::ranges::any_of(n.body, [&](const Node& k) { return mentions(k, cell); }) ||
               std::ranges::any_of(n.other, [&](const Node& k) { return mentions(k, cell); });
    }
    static void say_exception(Nodes& handler, Va cell) {
        every(handler, [&](Nodes& block, std::size_t i) { say_code(block[i].head, cell), say_code(block[i].foot, cell); });
    }
    // `return (uint4)(cell == 0);` and `bVar1 = cell == 0; if (bVar1) { ...`: what asks where a `__try` begins, made an `if` of its own.
    void say_answers_first() {
        // `while (caught == 0) { X }`: X is the `__try`, and its handler leaves the loop
        every(root_, [&](Nodes& block, std::size_t i) {
            Node& n = block[i];
            if (n.kind != Node::Kind::Loop || !n.head.starts_with("while (")) return;
            const std::string asks = n.head.substr(7, n.head.size() - 8);
            const std::size_t op = asks.find(' ');
            if (op == std::string::npos || (asks.substr(op) != " == 0" && asks.substr(op) != " != 0")) return;
            if (std::ranges::none_of(frame_.markers, [&](const Marker& m) { return m.enters && is_cell(std::string_view(asks).substr(0, op), m.cell + 4); })) return;
            Node first{.kind = Node::Kind::If, .head = "if (" + asks.substr(0, op) + " != 0)"};
            if (asks.substr(op) == " == 0") {
                first.body.push_back({.head = "break;"});
            } else {   // `while (caught != 0) { H }  X; return;`: X again when H is done
                Nodes rest(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, block.end());
                if (says_loop_words(rest) || says_loop_words(n.body)) return;
                if (!leaves(rest)) rest.push_back({.head = "break;"});
                first.body = std::move(n.body);
                first.body.push_back({.head = "continue;"});
                n.body = std::move(rest);
                block.resize(i + 1);
            }
            Node& now = block[i];
            now.head = "while( true )";
            now.body.insert(now.body.begin(), std::move(first));
        });
        for (const Marker& m : frame_.markers) {
            if (!m.enters) continue;
            bool done = false;
            every(root_, [&](Nodes& block, std::size_t i) {
                if (done || block[i].kind != Node::Kind::Plain) return;
                const auto [at, end] = cell_in(block[i].head, m.cell + 4, 0);
                if (at == std::string::npos) return;
                done = true;
                const std::string head = block[i].head, compared = head.substr(end, 5);
                const std::size_t equals = head.find(" = ");
                if (compared != " == 0" && compared != " != 0") return;
                if (cell_in(head, m.cell + 4, end).first != std::string::npos) return;
                const bool returns = head.starts_with("return");
                if (!returns && (equals == std::string::npos || equals > at || !std::ranges::all_of(head.substr(0, equals), word_char))) return;
                // (the two answers: the comparison's value put in its place)
                const auto with = [&](bool body) { return head.substr(0, at) + ((compared == " == 0") == body ? "1" : "0") + head.substr(end + 5); };
                Node t{.kind = Node::Kind::If, .head = "if (" + head.substr(at, end - at) + " == 0)"};
                t.body.push_back({.head = tidy(with(true))});
                t.other.push_back({.head = tidy(with(false))});
                const std::string name = returns ? std::string() : head.substr(0, equals);
                if (!returns && i + 1 < block.size() && block[i + 1].kind == Node::Kind::If && (block[i + 1].head == "if (" + name + ")" || block[i + 1].head == "if (!" + name + ")")) {
                    Node next = std::move(block[i + 1]);   // (the same question again: one `if`)
                    if (next.head.starts_with("if (!") == (compared == " == 0")) std::swap(next.body, next.other);
                    t.body.insert(t.body.end(), std::make_move_iterator(next.body.begin()), std::make_move_iterator(next.body.end()));
                    t.other.insert(t.other.end(), std::make_move_iterator(next.other.begin()), std::make_move_iterator(next.other.end()));
                    block.erase(block.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                }
                block[i] = std::move(t);
            });
        }
    }
    // Whether a `break;` or `continue;` in a block is about a loop around it.
    static bool says_loop_words(const Nodes& block) {
        return std::ranges::any_of(block, [](const Node& n) {
            if (n.kind == Node::Kind::Plain) return n.head == "break;" || n.head == "continue;";
            if (n.kind == Node::Kind::Loop || n.kind == Node::Kind::Do) return false;
            return says_loop_words(n.body) || says_loop_words(n.other);
        });
    }
    static std::string tidy(std::string s) {   // (`return (uint4)(1);`)
        for (const std::string_view v : {"(uint4)(0)", "(uint4)(1)", "(int4)(0)", "(int4)(1)"})
            if (const std::size_t at = s.find(v); at != std::string::npos) s.replace(at, v.size(), v.substr(v.size() - 2, 1));
        return s;
    }

    // The filter's statements, which the way to the handler begins with, made the `__except`'s expression.
    bool filter(Node& t, const Marker& m) {
        every(t.other, [&](Nodes& block, std::size_t i) { say_code(block[i].head, m.cell), say_code(block[i].foot, m.cell); });
        std::vector<std::string> parts;
        Nodes saved;   // `code = _exception_code();`: the handler can ask for itself, and what the filter does with it says the word
        std::vector<std::pair<std::string, std::string>> codes;
        for (std::size_t i = 0; i < t.other.size(); ++i) {
            if (t.other[i].kind == Node::Kind::If)
                if (std::string one = one_of_two(t.other[i], m.cell + 8); !one.empty()) t.other[i] = Node{.head = std::move(one)};
            const Node& n = t.other[i];
            if (n.kind != Node::Kind::Plain || !n.head.ends_with(";") || n.head.starts_with("return") || is_goto(n.head) || n.head == "break;" || n.head == "continue;") return false;
            std::string s = n.head.substr(0, n.head.size() - 1);
            const std::size_t equals = s.find(" = ");
            if (equals != std::string::npos && is_cell(std::string_view(s).substr(0, equals), m.cell + 8)) {
                parts.push_back(s.substr(equals + 3));
                t.filter.clear();
                for (std::string& p : parts) {
                    for (const auto& [name, code] : codes) put(p, name, code);
                    say_told(p, m.cell);
                    t.filter += (t.filter.empty() ? "" : ",") + p;
                }
                t.other.erase(t.other.begin(), t.other.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                t.other.insert(t.other.begin(), std::make_move_iterator(saved.begin()), std::make_move_iterator(saved.end()));
                return true;
            }
            if (equals == std::string::npos) parts.push_back(std::move(s));
            else if (std::ranges::all_of(s.substr(0, equals), [](char c) { return word_char(c) || c == '.'; }) && s.substr(equals + 3) == "_exception_code()") {
                saved.push_back(n);
                codes.emplace_back(s.substr(0, equals), "_exception_code()");
            } else if (std::string name = s.substr(0, equals), value = s.substr(equals + 3); std::ranges::all_of(name, word_char) && own_value(t.other, i, name, m.cell + 8)) {
                for (const auto& [had, code] : codes) put(value, had, code);   // (`iVar1 = allows(code); answer = iVar1 != 0;`)
                t.gone.insert(name);
                codes.emplace_back(std::move(name), "(" + value + ")");
            }
            else if (std::ranges::all_of(name, word_char) && declared(name) != nullptr && make_volatile(name)) parts.push_back(s);   // (a local the handler finds as the filter leaves it)
            else return false;
        }
        return false;
    }
    // `if (a) { answer = 1; } else { answer = 0; }` as `answer = (a) ? 1 : 0;`, also of a local; "" for any other.
    static std::string one_of_two(const Node& n, Va answer) {
        if (n.kind != Node::Kind::If || n.body.size() != 1 || n.other.size() != 1) return {};
        const auto side = [&](const Node& s) { return s.kind == Node::Kind::If ? one_of_two(s, answer) : s.kind == Node::Kind::Plain ? s.head : std::string(); };
        const std::string a = side(n.body[0]), b = side(n.other[0]);
        const std::size_t x = a.find(" = "), y = b.find(" = ");
        if (x == std::string::npos || y == std::string::npos || !a.ends_with(";") || !b.ends_with(";")) return {};
        const std::string to = a.substr(0, x), too = b.substr(0, y);
        if (to != too && !(is_cell(to, answer) && is_cell(too, answer))) return {};
        if (!is_cell(to, answer) && !std::ranges::all_of(to, [](char c) { return word_char(c) || c == '.'; })) return {};
        return std::format("{} = {} ? {} : {};", to, n.head.substr(3), a.substr(x + 3, a.size() - x - 4), b.substr(y + 3, b.size() - y - 4));
    }
    static void put(std::string& s, std::string_view name, const std::string& value) {
        for (std::size_t at = find_word(s, name); at != std::string::npos; at = find_word(s, name, at + value.size())) s.replace(at, name.size(), value);
    }
    // Whether the value a filter gives `name` at `i` is used once, and in its answer: the next statement.
    static bool own_value(const Nodes& handler, std::size_t i, std::string_view name, Va answer) {
        if (i + 1 >= handler.size() || handler[i + 1].kind != Node::Kind::Plain) return false;
        const std::string& next = handler[i + 1].head;
        const std::size_t equals = next.find(" = "), used = find_word(next, name);
        return equals != std::string::npos && is_cell(std::string_view(next).substr(0, equals), answer) && used != std::string::npos && find_word(next, name, used + 1) == std::string::npos;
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

    // `if (caught) { } else { ... }  error(5); end of the __try; return 0;`: the compiler wrote what the `__try` and its handler both end with once. It is
    // in the `__try` for the one and not for the other: a few statements, said twice.
    void share_the_end(Nodes& block, std::size_t i) const {
        Node& t = block[i];
        const Nodes rest(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, block.end());
        if (!shorter(rest, 6) || !leaves(rest) || leaves(t.other) || leaves(t.body)) return;
        const auto end = std::ranges::find_if(rest, [&](const Node& n) { return ends(n) == t.level; });
        if (end == rest.end() || std::all_of(rest.begin(), end, [](const Node& n) { return harmless(n.head); })) return;
        block.resize(i + 1);
        Node& now = block[i];
        now.body.insert(now.body.end(), rest.begin(), rest.end());
        now.other.insert(now.other.end(), rest.begin(), end);
        now.other.insert(now.other.end(), end + 1, rest.end());
    }

    // `if (a) { end of the __try; X; return 1; }  more;`: what comes behind the end is done behind the words, which the code leaves by the end of the
    // block -- with a number that says which X it is, where there are several ways there.
    void exits_behind(Nodes& block, std::size_t& i) {
        Node& t = block[i];
        struct Exit { Nodes* in; std::size_t at, to; bool tail; };
        std::vector<Exit> exits;
        bool fine = true, deep = false;
        const std::function<void(Nodes&, bool, bool)> look = [&](Nodes& b, bool tail, bool loop) {
            for (std::size_t k = 0; k < b.size(); ++k) {
                if (ends(b[k]) == t.level) {
                    std::size_t to = k + 1;   // (one `case` of a `switch` ends where the next begins: Explorer's StartMenu_BkgThread)
                    while (to < b.size() && !(b[to].kind == Node::Kind::Plain && (b[to].head.starts_with("case ") || b[to].head == "default:"))) ++to;
                    const bool others = to < b.size();
                    const Nodes rest(b.begin() + static_cast<std::ptrdiff_t>(k) + 1, b.begin() + static_cast<std::ptrdiff_t>(to));
                    std::set<const std::string*> all;
                    strings(rest, all);
                    const bool still = std::ranges::all_of(all, [](const std::string* s) { return harmless(*s) && !is_goto(*s) && *s != "break;" && *s != "continue;"; });
                    if (still && &b != &t.body && (leaves(rest) || tail)) {   // (nothing there can raise: it can stay)
                        if (!others) return;
                        k = to - 1;
                        continue;
                    }
                    if ((!goes_away(rest) && !tail) || (loop && says_loop_words(rest))) fine = false;
                    deep = deep || &b != &t.body;
                    exits.push_back({&b, k, to, tail});
                    if (!others) return;
                    k = to - 1;
                    continue;
                }
                const bool last = tail && k + 1 == b.size();
                const bool inner = b[k].kind == Node::Kind::Loop || b[k].kind == Node::Kind::Do || b[k].kind == Node::Kind::Switch;
                if (b[k].kind == Node::Kind::Try) continue;
                look(b[k].body, last && !inner, loop || inner), look(b[k].other, last && !inner, loop || inner);
            }
        };
        look(t.body, true, false);
        if (!fine || !deep) return;
        const Node end = (*exits.front().in)[exits.front().at];
        const int number = ++labels_;
        const std::string label = std::format("leave_try_{}", number), way = std::format("way_out_{}", number);
        std::vector<Nodes> behind;
        bool named = false;
        for (const Exit& e : exits) behind.emplace_back(e.in->begin() + static_cast<std::ptrdiff_t>(e.at) + 1, e.in->begin() + static_cast<std::ptrdiff_t>(e.to));
        for (Nodes& b : behind)   // (a jump to what follows it anyway)
            if (b.size() == 1 && is_goto(b[0].head) && i + 1 < block.size() && block[i + 1].kind == Node::Kind::Plain && block[i + 1].head == label_of(b[0].head) + ":") b.clear();
        const bool one = exits.size() == 1 && !exits[0].tail && goes_away(t.other) && leaves(t.body);
        const bool numbered = !one && std::ranges::any_of(behind, [](const Nodes& b) { return !b.empty(); });
        for (std::size_t k = exits.size(); k-- > 0;) {   // (the last first: the places of the others stay)
            const Exit& e = exits[k];
            Nodes said;
            if (!one && !behind[k].empty()) said.push_back({.head = std::format("{} = {};", way, k + 1)});
            if (!e.tail) said.push_back({.head = "goto " + label + ";"}), named = true;
            e.in->erase(e.in->begin() + static_cast<std::ptrdiff_t>(e.at), e.in->begin() + static_cast<std::ptrdiff_t>(e.to));
            e.in->insert(e.in->begin() + static_cast<std::ptrdiff_t>(e.at), std::make_move_iterator(said.begin()), std::make_move_iterator(said.end()));
        }
        if (named) t.body.push_back({.head = label + ":"});
        t.body.push_back(end);
        Nodes after;
        for (std::size_t k = 0; k < exits.size(); ++k) {
            if (behind[k].empty()) continue;
            if (one) {
                after = std::move(behind[k]);
                continue;
            }
            Node asks{.kind = Node::Kind::If, .head = std::format("if ({} == {})", way, k + 1)};
            asks.body = std::move(behind[k]);
            after.push_back(std::move(asks));
        }
        block.insert(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::make_move_iterator(after.begin()), std::make_move_iterator(after.end()));
        if (!numbered) return;
        added_.push_back({.head = "volatile int4 " + way + ";"});
        block.insert(block.begin() + static_cast<std::ptrdiff_t>(i++), Node{.head = way + " = 0;"});
    }

    // `L: end of the __try` with a jump to L from behind the handler: it goes to what follows the words.
    void enters_at_the_end(Nodes& block, std::size_t i) {
        if (block[i].kind != Node::Kind::Try || block[i].finally) return;
        Nodes& body = block[i].body;
        std::size_t at = body.size();
        while (at > 0 && ends(body[at - 1])) --at;
        if (at == body.size() || at == 0 || body[at - 1].kind != Node::Kind::Plain || !is_label(body[at - 1].head)) return;
        const std::string label = body[at - 1].head.substr(0, body[at - 1].head.size() - 1), jump = "goto " + label + ";";
        std::set<const std::string*> inside, all;
        strings(body, inside), strings(root_, all);
        bool any = false;
        every(root_, [&](Nodes& b, std::size_t k) {
            if (b[k].head != jump || inside.contains(&b[k].head)) return;
            b[k].head = "goto " + label + "_end;";
            any = true;
        });
        if (any) block.insert(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, Node{.head = label + "_end:"});
    }

    // `goto L;`, `break;` and `continue;` out of the body of a `__try`: done behind the words, which the code leaves by the end of the block. (OpenWatcom
    // leaves the `__try` it jumps out of in force, and its `__finally` undone. A `return` it knows.)
    void jumps_behind(Nodes& block, std::size_t& i) {
        if (block[i].kind != Node::Kind::Try) return;
        if (block[i].finally) {
            std::set<const std::string*> own;
            strings(block[i].other, own);   // (one that asks how it was come to has another answer then)
            if (!is_left_in_the_middle(block[i].level) || std::ranges::any_of(own, [](const std::string* s) { return s->find("_abnormal_termination") != std::string::npos; })) return;
        }
        std::set<std::string> here;
        every(block[i].body, [&](Nodes& b, std::size_t k) {
            if (b[k].kind == Node::Kind::Plain && is_label(b[k].head)) here.insert(b[k].head.substr(0, b[k].head.size() - 1));
        });
        std::vector<std::string> ways;
        const auto look = [&](const auto& self, Nodes& b, bool loop, bool either, const std::function<void(Nodes&, std::size_t&)>& found) -> void {
            for (std::size_t k = 0; k < b.size(); ++k) {
                const Node::Kind kind = b[k].kind;
                if (kind == Node::Kind::Plain) {
                    const std::string& s = b[k].head;
                    if (is_goto(s) ? !here.contains(label_of(s)) : (s == "break;" && !either) || (s == "continue;" && !loop)) found(b, k);
                    continue;
                }
                const bool l = loop || kind == Node::Kind::Loop || kind == Node::Kind::Do;
                self(self, b[k].body, l, either || l || kind == Node::Kind::Switch, found);
                self(self, b[k].other, loop, either, found);
            }
        };
        look(look, block[i].body, false, false, [&](Nodes& b, std::size_t& k) {
            if (std::ranges::find(ways, b[k].head) == ways.end()) ways.push_back(b[k].head);
        });
        if (ways.empty()) return;
        const int number = ++labels_;
        const std::string label = std::format("leave_try_{}", number), way = std::format("way_out_{}", number);
        // (a jump to what follows it anyway)
        const auto next = [&](const std::string& s) { return is_goto(s) && i + 1 < block.size() && block[i + 1].kind == Node::Kind::Plain && block[i + 1].head == label_of(s) + ":"; };
        const bool all_next = std::ranges::all_of(ways, next);
        while (!block[i].body.empty() && ends(block[i].body.back())) block[i].body.pop_back();   // (the levels are known to agree by now)
        const bool one = ways.size() == 1 && leaves(block[i].body) && goes_away(block[i].other);
        look(look, block[i].body, false, false, [&](Nodes& b, std::size_t& k) {
            const auto which = std::ranges::find(ways, b[k].head) - ways.begin() + 1;
            b[k].head = "goto " + label + ";";
            if (!one && !all_next) b.insert(b.begin() + static_cast<std::ptrdiff_t>(k++), Node{.head = std::format("{} = {};", way, which)});
        });
        block[i].body.push_back({.head = label + ":"});
        block[i].body.push_back({.head = ";"});
        if (all_next) return;
        Nodes after;
        for (std::size_t k = 0; k < ways.size(); ++k) {
            if (one) {
                after.push_back({.head = ways[k]});
                continue;
            }
            Node asks{.kind = Node::Kind::If, .head = std::format("if ({} == {})", way, k + 1)};
            asks.body.push_back({.head = ways[k]});
            after.push_back(std::move(asks));
        }
        block.insert(block.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::make_move_iterator(after.begin()), std::make_move_iterator(after.end()));
        if (one) return;
        added_.push_back({.head = "volatile int4 " + way + ";"});
        block.insert(block.begin() + static_cast<std::ptrdiff_t>(i++), Node{.head = way + " = 0;"});
    }

    // The code of the exception asked for behind the handler: kept in a variable, for only the handler can ask.
    void code_outside(const Marker& m) {
        const std::string name = std::format("exception_code_{}", m.level + 1);
        bool used = false;
        const auto say = [&](std::string& s) {
            if (cell_in(s, m.cell, 0).first == std::string::npos) return;
            say_code(s, m.cell);
            const std::string told = text::replace_all(s, "_exception_code()", name);
            used = used || told != s;
            s = told;
        };
        every(root_, [&](Nodes& block, std::size_t i) { say(block[i].head), say(block[i].foot); });
        if (!used) return;
        every(root_, [&](Nodes& block, std::size_t i) {
            if (block[i].kind == Node::Kind::Try && block[i].level == m.level) block[i].other.insert(block[i].other.begin(), Node{.head = name + " = _exception_code();"});
        });
        added_.push_back({.head = "int4 " + name + ";"});
    }

    // What follows the end of the `__try` in its body, moved behind it when it could raise something.
    void split(Nodes& block, std::size_t i) {
        Node& t = block[i];
        const auto end = std::ranges::find_if(t.body, [&](const Node& n) { return ends(n) == t.level; });
        if (end == t.body.end()) return;
        // (`last: end of the __try; ...` and a handler that ends with `goto last`: it goes on behind the words)
        bool falls = false;
        if (!t.other.empty() && is_goto(t.other.back().head)) {
            for (auto n = end; n != t.body.begin() && std::prev(n)->kind == Node::Kind::Plain && is_label(std::prev(n)->head) && !falls; --n)
                falls = std::prev(n)->head == label_of(t.other.back().head) + ":";
            if (falls) t.other.pop_back();
        }
        Nodes tail(std::make_move_iterator(end + 1), std::make_move_iterator(t.body.end()));
        t.body.erase(end + 1, t.body.end());
        std::set<const std::string*> all;
        strings(tail, all);
        if (!falls && std::ranges::all_of(all, [&](const std::string* s) { return harmless(*s) && !is_goto(*s) && *s != "break;" && *s != "continue;"; })) {
            t.body.insert(t.body.end(), std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
            return;
        }
        Nodes rest(std::make_move_iterator(block.begin() + static_cast<std::ptrdiff_t>(i) + 1), std::make_move_iterator(block.end()));
        block.resize(i + 1);
        Node& now = block[i];
        const bool joins = !falls && !leaves(now.other);   // (the handler goes on with what is behind the whole)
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
        // (left in the middle: where a `return` stands, or the code is out of the words, the runtime has been asked. What is done between that and the jump raises nothing)
        const bool middle = is_left_in_the_middle(level);
        Walk walk;
        walk.entering = [&](const Node& t, unsigned v) { return t.level == level && v ? 2u : v; };
        walk.caught = [&](const Node& t, unsigned v) { return t.level == level ? 1u : v; };
        walk.step = [&](const std::string& s, unsigned v) {
            if (ends(Node{.head = s}) == level || goes_out(Node{.head = s}) == level) return 1u;
            if (middle && (v & 2u) && (!inside.contains(&s) || s.starts_with("return"))) agrees = false;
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
        const bool middle = t.finally && is_left_in_the_middle(t.level);   // (a `return` is as it was written: each was asked for in level_agrees)
        if (!jumps(t.body, to, here)) return false;
        const bool fine = jumps(t.other, handler_to, handler);
        if (t.finally) {   // (nor out of a `__finally`, and no `return` in either: the original has a call of the runtime there)
            std::set<const std::string*> both;
            if (!middle) strings(t.body, both);
            strings(t.other, both);
            if (!fine || std::ranges::any_of(handler_to, [&](const std::string& l) { return !handler.contains(l); }) || std::ranges::any_of(both, [](const std::string* s) { return s->starts_with("return"); })) return false;
        }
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

    // `if ((a != 0) && (v = f(a), v != 0))`: whether a condition gives `v` a value before it asks for it.
    static bool given_first(std::string_view s, std::string_view v) {
        const std::size_t at = find_word(s, v), from = at + v.size();
        if (s.find("||") != std::string_view::npos || s.find('?') != std::string_view::npos || !s.substr(from).starts_with(" = ")) return false;
        int deep = 0;
        std::size_t end = from;
        for (; end < s.size() && (deep > 0 || (s[end] != ',' && s[end] != ')')); ++end) deep += s[end] == '(' ? 1 : s[end] == ')' ? -1 : 0;
        return find_word(s.substr(from, end - from), v) == std::string_view::npos;
    }

    // The decompiler has the handler begin with the values from before the `__try`: a variable the body gives another, and that is used from the handler
    // on, would have the wrong one there -- where something can raise an exception after it was given. Then it is kept in front of the `__try` and given
    // back first thing in the handler.
    bool values_kept(Nodes& block) {
        for (std::size_t i = 0; i < block.size(); ++i) {
            for (Nodes* inner : {&block[i].body, &block[i].other})
                if (!values_kept(*inner)) return false;
            if (block[i].kind != Node::Kind::Try) continue;
            for (const std::string& v : values_changed(block[i])) {
                changed_ = v;
                if (find_word(block[i].filter, v) != std::string::npos || block[i].finally) return false;
                const Node* const at = declared(v);
                if (at == nullptr && !is_parameter(v)) return false;
                if (!raises_after(block[i].body, v)) {
                    if (at != nullptr && !make_volatile(v)) return false;   // (given where nothing can raise: and not before, by a compiler)
                    continue;
                }
                if (at == nullptr || at->head.ends_with("];")) return false;
                const std::string before = v + std::format("_before_{}", ++labels_);
                std::string line = at->head;
                line.replace(find_word(line, v), v.size(), before);
                added_.push_back({.head = std::move(line)});
                block[i].other.insert(block[i].other.begin(), Node{.head = v + " = " + before + ";"});
                block.insert(block.begin() + static_cast<std::ptrdiff_t>(i), Node{.head = before + " = " + v + ";"});
                ++i;
            }
        }
        if (&block == &root_ && !added_.empty()) {
            root_.insert(root_.begin(), std::make_move_iterator(added_.begin()), std::make_move_iterator(added_.end()));
            added_.clear();
        }
        return true;
    }
    // Whether something in a `__try` can raise an exception when `v` has been given a value there.
    static bool raises_after(const Nodes& body, const std::string& v) {
        bool raises = false;
        Walk walk;
        walk.step = [&](const std::string& s, unsigned now) {
            const std::string set = v + " = ";
            std::size_t at = find_word(s, v);
            while (at != std::string::npos && s.compare(at, set.size(), set) != 0) at = find_word(s, v, at + 1);
            if (at == std::string::npos) {
                if ((now & 2u) && !harmless(s)) raises = true;
                return now;
            }
            if ((now & 2u) && !harmless(s)) raises = true;
            if (at != 0) {   // (in a condition: what is behind it there)
                int deep = 0;
                std::size_t end = at;
                for (; end < s.size() && (deep > 0 || (s[end] != ',' && s[end] != ')')); ++end) deep += s[end] == '(' ? 1 : s[end] == ')' ? -1 : 0;
                if (!harmless(std::string_view(s).substr(end))) raises = true;
            }
            return 2u;
        };
        walk.over(body, 1);
        return raises;
    }
    std::vector<std::string> values_changed(const Node& t) const {
        std::vector<std::string> changed;
        std::set<const std::string*> body;
        strings(t.body, body);
        std::set<std::string> given;
        for (const std::string* s : body)
            for (std::size_t at = s->find(" = "); at != std::string::npos; at = s->find(" = ", at + 1)) {
                std::size_t from = at;
                while (from > 0 && word_char((*s)[from - 1])) --from;
                if (from < at && (from == 0 || (*s)[from - 1] == '(' || (*s)[from - 1] == ' ')) given.insert(s->substr(from, at - from));
            }
        given.insert(t.gone.begin(), t.gone.end());
        for (const std::string& v : given) {
            if (kept_.contains(v) || kept_parameters_.contains(v)) continue;
            if (find_word(t.filter, v) != std::string::npos) changed.push_back(v);
            if (v.find("Ram") != std::string::npos) continue;   // (a global is where it was)
            bool used = false;
            Walk walk;
            walk.caught = [&](const Node& n, unsigned now) { return &n == &t ? now | 1u : now; };
            walk.step = [&](const std::string& s, unsigned now) {
                if (!(now & 1u) || find_word(s, v) == std::string::npos) return now;
                if (s.starts_with(v + " = ") && find_word(s, v, v.size()) == std::string::npos) return 2u;
                if (given_first(s, v)) return now;   // (it may not have come to that)
                used = true;
                return now;
            };
            walk.over(root_, 2);
            if (used && std::ranges::find(changed, v) == changed.end()) changed.push_back(v);
        }
        return changed;
    }

    Nodes& root_;
    bool asked_ = false;             // begin() found what asks for its cell
    std::string changed_;            // what values_kept found
    Nodes added_;                    // ... and the declarations it adds
    const Frame& frame_;
    std::string_view heading_;   // `int4 f(int4 a1,char *a2)`
    int labels_ = 0;
    std::set<std::string> kept_;   // the locals that are given to kKeeps
    std::set<std::string> kept_parameters_;   // ... the parameters
    std::set<int> joined_;         // the levels join_exits made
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

std::optional<std::string> written(std::string_view text, const Frame& frame, std::string* why) {
    const auto no = [&](std::string reason) {
        if (why != nullptr) *why = std::move(reason);
        return std::nullopt;
    };
    const std::size_t open = text.find("\n{");
    if (open == std::string_view::npos) return no("it has no body");
    Reader reader(text.substr(open + 2));
    Nodes root;
    if (!reader.block(root) || !reader.at_end()) return no("its C has a form this does not read");
    Writer writer(root, frame, text.substr(0, open));
    if (!writer.run()) return no(writer.why);
    std::string out(text.substr(0, open + 2));
    out += "\n";
    write(out, root, 1);
    out += "}";
    if (out.find(kKeeps) != std::string::npos) return no("a local is kept where no statement can stand");
    // (a marker that is still named was somewhere else than where one can stand)
    for (const Marker& m : frame.markers)
        for (const Va at : {m.cell, m.cell + 4, m.cell + (m.filters ? 8 : 0)})
            if (out.find(std::format("Ram{:08x}", at)) != std::string::npos) return no(std::format("a mark is left ({} of {:x})", at - m.cell, m.cell));
    return out;
}

}  // namespace cb::decompile::tries
