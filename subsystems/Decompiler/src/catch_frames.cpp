// decompile/catch_frames.cpp -- see catch_frames.hpp. (The statement is written in catch_statements.cpp.)
// cb-unity: alone

#include "decompile/catch_frames.hpp"

#include <algorithm>
#include <array>
#include <deque>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>

#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/frame_code.hpp"
#include "decompile/try_frames.hpp"
#include "formats/pe_functions.hpp"

namespace cb::decompile::catches {

using namespace frame_code;
using symbols::cpp_eh::Handler;
using symbols::cpp_eh::TryBlock;

namespace {

constexpr std::size_t kMostInstructions = 20000;
constexpr Va kCells = 0x10000;                    // room for the cells, before the markers' code
constexpr Va kState = -4, kStack = -0x10;         // of the frame's own words: the state, and ESP for the catch
constexpr std::uint32_t kMagic = 0x19930520;      // the tables of Visual C++ 2 to 6
const Bytes kKeepsCode{0xC2, 0x04, 0x00, 0x90};   // tries::kKeeps, which the markers' code begins with: ret 4

void word(Bytes& b, Va v) {
    for (int k = 0; k < 4; ++k) b.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
}
std::uint32_t word_at(ByteView b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at] | b[at + 1] << 8 | b[at + 2] << 16) | static_cast<std::uint32_t>(b[at + 3]) << 24;
}

struct Insn {
    Va at = 0;
    std::size_t size = 0;
    std::string name;
    std::vector<std::string> operands;
    std::optional<Va> target;   // of a jump or a call to an address
    std::vector<Va> next;       // where it may go on
    Va gives = 0;               // the `ret` of a catch: where the `mov eax, <address>` before it is
    bool jumps() const { return name.starts_with("j") || name.starts_with("loop"); }
    Va after() const { return at + static_cast<Va>(size); }
    bool nothing() const { return name == "jmp" && target == after(); }   // (what the compiler leaves where an inline function ended)
};

// What is known where an instruction begins: the `try` it may be in (-1: none), and the registers that hold a number.
struct State {
    std::set<int> blocks;
    std::array<std::optional<Va>, 8> registers;
};

class Function {
public:
    Function(const formats::pe::Image& image, Va base, Va start, const symbols::cpp_eh::Function& table) : image_(image), base_(base), start_(start), tries_(table.tries) {
        for (std::size_t i = 0; i < tries_.size(); ++i) {   // the one around each: the smallest that has its states, its catches' among them
            int around = -1;
            std::int32_t least = std::numeric_limits<std::int32_t>::max();
            for (std::size_t k = 0; k < tries_.size(); ++k) {
                const std::int32_t states = tries_[k].high - tries_[k].low;
                if (k != i && tries_[k].low <= tries_[i].low && tries_[k].high >= tries_[i].catch_high && states < least) least = states, around = static_cast<int>(k);
            }
            around_.push_back(around);
        }
    }

    // "" when it can be shown
    std::string read() {
        for (const TryBlock& t : tries_)
            for (const Handler& h : t.handlers)
                if (!h.type.empty() && (h.adjectives & 8) == 0 && !h.decorated.starts_with(".P") && !h.decorated.starts_with(".Q") && h.decorated != ".H" && h.decorated != ".I" &&
                    h.decorated != ".J" && h.decorated != ".K")
                    return "it catches an object by value";
        follow(start_, false);
        for (const TryBlock& t : tries_)
            for (const Handler& h : t.handlers) {
                const Va at = static_cast<Va>(h.handler);
                if (why_.empty() && code_.contains(at) && !handlers_.contains(at)) why_ = "it goes into one of its catches itself";
                handlers_.insert(at);
                follow(at, true);
            }
        for (bool more = true; more && why_.empty();) {   // (where the catches go on)
            more = false;
            for (const auto& [at, i] : code_)
                if (i.gives != 0 && !code_.contains(i.next.front())) {
                    follow(i.next.front(), false);
                    more = true;
                    break;
                }
        }
        if (!why_.empty()) return why_;
        for (const auto& [at, i] : code_) {
            if (i.target && i.name != "call") targets_.insert(*i.target);
            if (i.gives != 0 || (i.name == "jmp" && !i.target)) targets_.insert(i.next.begin(), i.next.end());
        }
        for (const auto& [at, i] : code_)
            if (i.gives != 0 && targets_.contains(at)) return "a catch whose way out is shared";
        states();
        if (why_.empty()) kept_values();
        return why_;
    }

    const std::set<Va>& handlers() const { return handlers_; }

    // The bytes shown in place of its own ({address: bytes}); its markers, whose code goes to `code`, which is at `code_at`. "" or why not.
    std::string patch(std::map<Va, Bytes>& out, Bytes& code, Va code_at, Va& cell, Frame& frame) {
        frame.tries = tries_;
        std::map<Va, Bytes> mine;
        std::set<Va> taken;
        for (const auto& [at, i] : code_) {
            if (i.name == "mov" && i.operands.size() == 2 && i.operands[1] == "esp")
                if (const auto p = place_of(i.operands[0]); p && p->frame && p->at == kStack) mine[at] = Bytes(i.size, 0x90);
            if (i.gives != 0) {   // `mov eax, <address> / ret`: six bytes, a jump there
                Bytes jump{0xE9};
                word(jump, i.next.front() - (i.gives + 5));
                jump.push_back(0x90);
                mine[i.gives] = std::move(jump);
                taken.insert({at, i.gives});
            }
        }
        std::set<Va> crossings;
        for (const auto& [site, state] : sites_)
            if (const auto [ends, begins] = crossed(site, state); !ends.empty() || !begins.empty()) crossings.insert(site);
        const auto here = [&] { return code_at + static_cast<Va>(code.size()); };
        struct Asked {
            std::size_t jump_end;   // in `code`
            const Handler* handler;
            Va object;
        };
        for (const Va site : crossings) {
            const auto [ends, begins] = crossed(site, sites_.at(site));
            for (const int b : chain(block_of(sites_.at(site))))
                if (const std::size_t in = within(site, b); in != 0 && in != states_.at(site).blocks.size()) return "a try that is gone into from inside it too";
            const Insn& store = code_.at(site);
            if (!begins.empty() && flags_matter(store.after())) return "a try begins between a comparison and its jump";
            struct Piece {
                Bytes own;
                std::optional<Va> calls;
            };
            std::vector<Piece> first, behind;
            Va va = site;
            std::size_t size = store.size;
            const auto along = [&](Va at, bool front) {   // the instruction at `at`, moved to the marker
                const auto it = code_.find(at);
                if (it == code_.end() || taken.contains(at) || crossings.contains(at) || it->second.next.size() != 1 || it->second.gives != 0) return false;
                const Insn& i = it->second;
                if (i.target && i.name != "call" && !i.nothing()) return false;
                if (!i.nothing()) {
                    std::vector<Piece>& where = front ? first : behind;
                    where.insert(front ? where.begin() : where.end(), Piece{mine.contains(at) ? mine.at(at) : bytes(at, i.size), i.target});
                }
                mine.erase(at);
                taken.insert(at);
                size += i.size;
                return true;
            };
            while (size < 5) {   // (`mov byte ptr [ebp - 4], 1` is four bytes: what follows goes along, or what comes before)
                if (const Va after = va + static_cast<Va>(size); !targets_.contains(after) && along(after, false)) continue;
                const auto at = code_.find(va);
                if (at == code_.begin() || targets_.contains(va)) return std::format("no room for a jump at {:x}", site);
                const Insn& before = std::prev(at)->second;
                if (before.after() != va || !along(before.at, true)) return std::format("no room for a jump at {:x}", site);
                va = before.at;
            }
            Bytes jump{0xE9};
            word(jump, here() - (va + 5));
            jump.resize(size, 0x90);
            mine[va] = std::move(jump);
            const auto put = [&](const std::vector<Piece>& pieces) {
                for (const Piece& p : pieces) {
                    if (!p.calls) {
                        append(code, p.own);
                        continue;
                    }
                    code.push_back(0xE8);
                    word(code, *p.calls - (here() + 4));
                }
            };
            const auto set = [&](Va at, Va value) {   // mov dword ptr [at], value
                code.insert(code.end(), {0xC7, 0x05});
                word(code, at);
                word(code, value);
            };
            put(first);
            append(code, bytes(site, store.size));
            for (const int b : ends) {
                frame.markers.push_back({.enters = false, .block = static_cast<std::size_t>(b), .cell = cell});
                set(cell, 0);
                cell += 4;
            }
            std::vector<Asked> asked;
            for (const int b : begins) {
                const Marker m{.enters = true, .block = static_cast<std::size_t>(b), .cell = cell};
                frame.markers.push_back(m);
                set(cell, 1);
                const std::vector<Handler>& handlers = tries_[m.block].handlers;
                for (std::size_t k = 0; k < handlers.size(); ++k) {   // cmp dword ptr [...], 0 / jne
                    code.insert(code.end(), {0x83, 0x3D});
                    word(code, m.asks(k));
                    code.insert(code.end(), {0x00, 0x0F, 0x85});
                    word(code, 0);
                    asked.push_back({code.size(), &handlers[k], m.object(k)});
                }
                cell = m.asks(handlers.size());
            }
            put(behind);
            code.push_back(0xE9);
            word(code, va + static_cast<Va>(size) - (here() + 4));
            for (const Asked& a : asked) {
                Bytes away;
                word(away, here() - (code_at + static_cast<Va>(a.jump_end)));
                std::ranges::copy(away, code.begin() + static_cast<std::ptrdiff_t>(a.jump_end) - 4);
                if (!a.handler->type.empty() && a.handler->object != 0) {   // mov eax, [object] / mov [ebp + place], eax
                    code.push_back(0xA1);
                    word(code, a.object);
                    code.insert(code.end(), {0x89, 0x85});
                    word(code, a.handler->object);
                }
                for (const Va local : keeps_[static_cast<Va>(a.handler->handler)]) {   // lea eax, [ebp + place] / push eax / call kKeeps
                    code.insert(code.end(), {0x8D, 0x85});
                    word(code, local);
                    code.insert(code.end(), {0x50, 0xE8});
                    word(code, code_at - (here() + 4));
                }
                code.push_back(0xE9);
                word(code, static_cast<Va>(a.handler->handler) - (here() + 4));
            }
        }
        if (std::ranges::none_of(frame.markers, &Marker::enters)) return "it is never in one of its try";
        out.merge(mine);
        return mine.empty() ? "" : "two functions share its code";
    }

private:
    Bytes bytes(Va at, std::size_t n) const {
        const auto got = at < base_ ? std::nullopt : image_.read_rva(static_cast<std::uint64_t>(at - base_), n);
        return got ? Bytes(got->begin(), got->end()) : Bytes();
    }
    bool in_code(Va v) const {
        return std::ranges::any_of(image_.sections(), [&](const formats::pe::Section& s) {
            const Va at = base_ + static_cast<Va>(s.virtual_address);
            return s.is_code() && v >= at && v < at + static_cast<Va>(std::max(s.virtual_size, s.raw_size));
        });
    }

    std::optional<Insn> instruction(Va at) const {
        const Bytes b = bytes(at, 32);
        if (b.size() < 32) return std::nullopt;
        const auto rows = formats::pe_functions::disassemble_listing(b, 0);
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

    void follow(Va from, bool in_catch) {
        std::vector<Va> todo{from};
        while (!todo.empty() && why_.empty()) {
            const Va at = todo.back();
            todo.pop_back();
            if (code_.contains(at)) continue;
            std::optional<Insn> read = instruction(at);
            if (!read || code_.size() > kMostInstructions) return void(why_ = "its code cannot be followed");
            Insn& i = *read;
            if (i.name.starts_with("ret")) {
                if (in_catch) {
                    const Bytes b = bytes(at - 5, 6);
                    if (b.size() < 6 || b[0] != 0xB8 || b[5] != 0xC3 || !code_.contains(at - 5)) return void(why_ = "a catch that does not say where it goes on");
                    i.gives = at - 5;
                    i.next.push_back(static_cast<Va>(word_at(b, 1)));
                    if (!in_code(i.next.front())) return void(why_ = "a catch that goes on outside the program");
                }
                code_.emplace(at, std::move(i));
                continue;
            }
            if (i.name == "jmp" && !i.target) {
                const std::string& o = i.operands.at(0);
                const std::size_t scaled = o.find("*4 + 0x");
                if (const auto p = place_of(o); scaled == std::string::npos && p && !p->frame) {   // (an import, called last)
                    code_.emplace(at, std::move(i));
                    continue;
                }
                if (scaled == std::string::npos) return void(why_ = "it goes on at a place that nothing says");
                const Va table = number(std::string_view(o).substr(scaled + 5, o.find(']') - scaled - 5)).value_or(0);
                for (Va k = 0; k < 256; ++k) {
                    const Bytes b = bytes(table + 4 * k, 4);
                    if (b.size() < 4 || !in_code(static_cast<Va>(word_at(b, 0)))) break;
                    i.next.push_back(static_cast<Va>(word_at(b, 0)));
                }
            } else if (i.jumps() && i.target) {
                i.next.push_back(*i.target);
                if (i.name != "jmp") i.next.push_back(i.after());
            } else if (!i.name.starts_with("int")) {
                i.next.push_back(i.after());
            }
            todo.insert(todo.end(), i.next.begin(), i.next.end());
            code_.emplace(at, std::move(i));
        }
    }

    // the innermost `try` a state is in, and one with those around it, the innermost first
    int block_of(std::int32_t state) const {
        int found = -1;
        std::int32_t least = std::numeric_limits<std::int32_t>::max();
        for (std::size_t i = 0; i < tries_.size(); ++i)
            if (state >= tries_[i].low && state <= tries_[i].high && tries_[i].high - tries_[i].low < least) least = tries_[i].high - tries_[i].low, found = static_cast<int>(i);
        return found;
    }
    std::vector<int> chain(int block) const {
        std::vector<int> out;
        for (; block >= 0; block = around_[static_cast<std::size_t>(block)]) out.push_back(block);
        return out;
    }
    // how many of the ways to a place are in a `try`
    std::size_t within(Va at, int block) const {
        const auto s = states_.find(at);
        if (s == states_.end()) return 0;
        return static_cast<std::size_t>(std::ranges::count_if(s->second.blocks, [&](int b) {
            const std::vector<int> in = chain(b);
            return std::ranges::find(in, block) != in.end();
        }));
    }
    // the `try` that end and that begin where the state is stored, the outer ones first of those that begin
    std::pair<std::vector<int>, std::vector<int>> crossed(Va site, std::int32_t state) const {
        const std::vector<int> in = chain(block_of(state));
        std::pair<std::vector<int>, std::vector<int>> out;
        for (int b = 0; b < static_cast<int>(tries_.size()); ++b)
            if (within(site, b) != 0 && std::ranges::find(in, b) == in.end()) out.first.push_back(b);
        for (const int b : in | std::views::reverse)
            if (within(site, b) == 0) out.second.push_back(b);
        return out;
    }

    // Whether a jump or the like reads the flags an instruction before `at` left.
    bool flags_matter(Va at) const {
        for (int steps = 0; steps < 16; ++steps) {
            const auto it = code_.find(at);
            if (it == code_.end()) return true;
            const Insn& i = it->second;
            if (i.name == "jmp" || i.name == "call" || i.name.starts_with("ret")) return false;
            if (i.jumps() || i.name.starts_with("set") || i.name.starts_with("cmov") || i.name == "adc" || i.name == "sbb" || i.name.starts_with("pushf") || i.name.starts_with("rc")) return true;
            if (!i.name.starts_with("mov") && i.name != "lea" && i.name != "push" && i.name != "pop" && i.name != "nop" && !i.name.starts_with("f")) return false;
            at = i.after();
        }
        return true;
    }

    // The `try` each instruction is in, and where the state is stored.
    void states() {
        std::deque<Va> todo;
        const auto reach = [&](Va at, const State& s) {
            const auto [had, fresh] = states_.try_emplace(at, s);
            if (fresh) return todo.push_back(at);
            State& now = had->second;
            bool changed = !std::ranges::includes(now.blocks, s.blocks);
            now.blocks.insert(s.blocks.begin(), s.blocks.end());
            for (std::size_t r = 0; r < now.registers.size(); ++r)
                if (now.registers[r] && now.registers[r] != s.registers[r]) now.registers[r].reset(), changed = true;
            if (changed) todo.push_back(at);
        };
        State outside;
        outside.blocks = {-1};
        reach(start_, outside);
        while (!todo.empty()) {
            const Va at = todo.front();
            todo.pop_front();
            const Insn& i = code_.at(at);
            State s = states_.at(at);
            const auto into = i.operands.empty() || only_reads(i.name) || i.name == "lea" ? std::nullopt : place_of(i.operands[0]);
            if (into && into->frame && into->at < 0 && into->at + into->bytes > kState) {
                const auto given = stored(i, s);
                if (!given || into->at != kState) return void(why_ = std::format("a state that nothing says, at {:x}", at));
                const std::int32_t state = static_cast<std::int32_t>(into->bytes == 1 ? *given & 0xFF : *given);
                sites_[at] = state;
                const int block = block_of(state);
                s.blocks = {block};
                for (const int b : chain(block)) {   // (a catch runs in what is around its `try`, with registers that hold anything)
                    State there;
                    there.blocks = {around_[static_cast<std::size_t>(b)]};
                    for (const Handler& h : tries_[static_cast<std::size_t>(b)].handlers) reach(static_cast<Va>(h.handler), there);
                }
            } else {
                change(i, s);
            }
            for (const Va to : i.next) reach(to, s);
        }
    }
    static std::optional<Va> stored(const Insn& i, const State& s) {
        if (i.operands.size() != 2) return std::nullopt;
        const auto value = number(i.operands[1]);
        if (i.name == "and" && value == Va{0}) return Va{0};
        if (i.name == "or" && value && static_cast<std::int8_t>(*value) == -1) return Va{-1};
        if (i.name != "mov") return std::nullopt;
        const auto r = register_of(i.operands[1]);
        return r ? s.registers[*r] : value;
    }
    static void change(const Insn& i, State& s) {
        static constexpr std::array<std::string_view, 15> kSeveral{"rep", "stos", "lods", "scas", "cmps", "loop", "xchg", "cdq", "mul", "div", "idiv", "imul", "cwde", "popa", "cpuid"};
        if (i.name == "call") {
            for (const std::size_t r : {0u, 1u, 2u}) s.registers[r].reset();
            return;
        }
        if (std::ranges::any_of(kSeveral, [&](std::string_view n) { return i.name.starts_with(n); }) || i.name == "movsb" || i.name == "movsw" || i.name == "movsd") {
            s.registers = {};
            return;
        }
        if (i.operands.empty() || i.name == "cmp" || i.name == "test" || i.name == "push") return;
        const auto r = register_of(i.operands[0]);
        if (!r) return;
        s.registers[*r].reset();
        if (i.operands[0] != kRegisters[*r] || i.operands.size() != 2) return;
        if (i.name == "xor" && i.operands[1] == i.operands[0]) s.registers[*r] = 0;
        else if (i.name == "mov") s.registers[*r] = number(i.operands[1]);
    }

    // The decompiler sees the way to a catch from where its `try` begins, not from the middle: of a local that changes in between, or whose address is handed
    // on, and that the catch or what follows it reads, it would take the old value. Such a one is kept.
    void kept_values() {
        for (std::size_t b = 0; b < tries_.size(); ++b)
            for (const auto& [at, i] : code_) {
                if (i.operands.empty() || sites_.contains(at) || !states_.contains(at)) continue;
                std::optional<Place> p;
                if (i.name == "lea") p = place_of(i.operands.back());
                else if (!only_reads(i.name) && within(at, static_cast<int>(b)) != 0) p = place_of(i.operands[0]);
                if (!p || !p->frame || (p->at >= kStack && p->at < 8)) continue;
                for (const Handler& h : tries_[b].handlers)
                    if (std::set<Va>& kept = keeps_[static_cast<Va>(h.handler)]; !kept.contains(p->at) && used_from(static_cast<Va>(h.handler), *p)) kept.insert(p->at);
            }
    }
    bool used_from(Va from, const Place& p) const {
        std::set<Va> seen;
        std::vector<Va> todo{from};
        while (!todo.empty()) {
            const Va at = todo.back();
            todo.pop_back();
            if (!seen.insert(at).second) continue;
            const Insn& i = code_.at(at);
            bool over = false;
            for (std::size_t k = 0; k < i.operands.size() && !sites_.contains(at); ++k) {
                const auto q = place_of(i.operands[k]);
                if (!q || !q->meets(p)) continue;
                if (k != 0 || !only_writes(i.name)) return true;
                over = q->at <= p.at && q->at + q->bytes >= p.at + p.bytes;
            }
            if (!over) todo.insert(todo.end(), i.next.begin(), i.next.end());
        }
        return false;
    }

    const formats::pe::Image& image_;
    Va base_, start_;
    std::vector<TryBlock> tries_;
    std::vector<int> around_;
    std::set<Va> handlers_, targets_;
    std::map<Va, Insn> code_;
    std::map<Va, State> states_;
    std::map<Va, std::int32_t> sites_;   // where the state is stored, and the state
    std::map<Va, std::set<Va>> keeps_;   // by catch
    std::string why_;
};

// The FuncInfo a function's frame names: its handler is `mov eax, <FuncInfo> / jmp __CxxFrameHandler`, and its address is pushed near the start, or is in EAX
// for `__EH_prolog`.
std::optional<std::uint64_t> table_of(const formats::pe::Image& image, Va base, Va start) {
    const auto at = [&](Va va, std::size_t n) {
        const auto got = va < base ? std::nullopt : image.read_rva(static_cast<std::uint64_t>(va - base), n);
        return got && got->size() >= n ? Bytes(got->begin(), got->end()) : Bytes();
    };
    const Bytes head = at(start, 32);
    for (std::size_t k = 0; k + 5 <= head.size(); ++k) {
        if (head[k] != 0x68 && !(k == 0 && head[k] == 0xB8)) continue;
        const Bytes code = at(static_cast<Va>(word_at(head, k + 1)), 10);
        if (code.empty() || code[0] != 0xB8 || code[5] != 0xE9) continue;
        const std::uint32_t info = word_at(code, 1);
        if (const Bytes magic = at(static_cast<Va>(info), 4); !magic.empty() && word_at(magic, 0) == kMagic) return info;
    }
    return std::nullopt;
}

}  // namespace

Shown show(const formats::pe::Image& image, std::span<const Va> functions, const std::filesystem::path& outdir) {
    Shown out;
    const symbols::cpp_eh::Functions found = symbols::cpp_eh::x86::find(image);
    if (found.functions.empty()) return out;
    std::map<std::uint64_t, const symbols::cpp_eh::Function*> tables;
    for (const symbols::cpp_eh::Function& f : found.functions) tables.emplace(f.info, &f);
    const Va base = static_cast<Va>(image.header().image_base);
    Va end = 0;
    for (const formats::pe::Section& s : image.sections()) end = std::max(end, base + static_cast<Va>(s.virtual_address) + static_cast<Va>(std::max(s.virtual_size, s.raw_size)));
    const Va cells = (end + 0xFFFFF) & ~Va{0xFFFF}, code_at = cells + kCells;
    if (code_at + 0x100000 >= 0xE0000000) return out;   // (the decompiler keeps the imports there)
    Va cell = cells;
    Bytes code = kKeepsCode;
    std::map<Va, Bytes> shown;
    for (const Va va : functions) {
        const auto table = table_of(image, base, va);
        const auto at = table ? tables.find(*table) : tables.end();
        if (at == tables.end()) continue;
        Function f(image, base, va, *at->second);
        std::string why = f.read();
        if (why.empty()) {
            Frame frame;
            std::map<Va, Bytes> with = shown;
            Bytes more = code;
            Va next = cell;
            why = f.patch(with, more, code_at, next, frame);
            if (why.empty() && next >= code_at) why = "no more room for cells";
            if (why.empty()) {
                shown = std::move(with);
                code = std::move(more);
                cell = next;
                out.frames.emplace(va, std::move(frame));
                out.handlers.insert(f.handlers().begin(), f.handlers().end());
            }
        }
        if (!why.empty()) out.refused.emplace(va, std::move(why));
    }
    if (out.frames.empty()) return out;
    out.memory = cells;
    const std::filesystem::path file = outdir / "catches.bin";
    Bytes all;
    const auto line = [&](Va at, const Bytes& b) {
        out.lines.push_back(std::format("bytes\t{:x}\t{}\t{:x}\t{:x}", at, fs::to_text(std::filesystem::absolute(file).lexically_normal().make_preferred()), all.size(), b.size()));
        all.insert(all.end(), b.begin(), b.end());
    };
    for (const auto& [at, b] : shown) line(at, b);
    line(cells, Bytes(static_cast<std::size_t>(cell - cells), 0));
    line(code_at, code);
    out.lines.push_back(std::format("F\t{:x}\t{}\t4", code_at, tries::kKeeps));
    fs::write_file(file, all);
    return out;
}

}  // namespace cb::decompile::catches
