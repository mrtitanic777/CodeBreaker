// See analyze/pointer_calls.hpp.
#include "analyze/pointer_calls.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace cb::analyze::pointer_calls {

namespace {

bool is_register(const Operand& o, std::string_view name) { return o.kind == Operand::Kind::Register && o.reg == name; }

// Places whose depths differ by a known number of bytes: a union-find that keeps the distance to the root. Place 0 is the function's entry (depth 0).
class Depths {
public:
    explicit Depths(std::size_t n) : parent_(n), above_(n, 0) {
        for (std::size_t i = 0; i < n; ++i) parent_[i] = i;
    }
    std::pair<std::size_t, std::int64_t> root(std::size_t i) const {
        std::int64_t d = 0;
        while (parent_[i] != i) {
            d += above_[i];
            i = parent_[i];
        }
        return {i, d};
    }
    // `to` is `delta` bytes deeper than `from`. false: they are known to be something else.
    bool join(std::size_t from, std::size_t to, std::int64_t delta) {
        const auto [a, da] = root(from);
        const auto [b, db] = root(to);
        if (a == b) return db - da == delta;
        // depth(to) = depth(from) + delta; depth(x) = depth(root) + d
        if (a < b) {
            parent_[b] = a;
            above_[b] = da + delta - db;
        } else {
            parent_[a] = b;
            above_[a] = db - delta - da;
        }
        return true;
    }
    std::optional<std::int64_t> between(std::size_t from, std::size_t to) const {
        const auto [a, da] = root(from);
        const auto [b, db] = root(to);
        if (a != b) return std::nullopt;
        return db - da;
    }

private:
    std::vector<std::size_t> parent_;
    std::vector<std::int64_t> above_;
};

struct Unknown {
    std::size_t at = 0;                    // the instruction
    std::int64_t pushed = 0;               // what is pushed in the straight line before it, after the call before
    std::int64_t likely = 0;               // what it then removes: all of it, or nothing when the caller removes as much right after it
    std::optional<std::int64_t> removes;   // what it is found to remove
    bool alone = true;
    bool halves = false;                   // words of two bytes are among what is pushed: a thunk that calls 16-bit code
    bool ask = false;                      // a call through a pointer that is not an import's
};

struct Solver {
    Image& image;
    const Function& fn;
    const conventions::Facts& facts;
    const ImportBytes& imports;
    std::map<Va, std::size_t> index;
    std::vector<Unknown> unknown;

    // What a call removes: known (0 or more), unknown (nullopt), or a function that moves the stack its own way (`plain` false).
    std::optional<std::int64_t> removed(std::size_t i, bool& plain, bool& pointer) const {
        const Instruction& ins = fn.insns[i];
        plain = true;
        pointer = false;
        if (ins.target) {
            const auto f = facts.find(*ins.target);
            if (f == facts.end()) return std::nullopt;
            if (f->second.thunk_of && f->second.shape == conventions::Shape::ImportThunk) return imports(*f->second.thunk_of);
            for (const Instruction& in : image.function(*ins.target).insns)   // (`_chkstk`: it leaves with more stack than it came with)
                if ((in.mnemonic == "mov" || in.mnemonic == "xchg") && in.writes.contains("esp") && in.operands.size() == 2 && !is_register(in.operands[1], "ebp")) plain = false;
            return f->second.removes;
        }
        if (ins.operands.empty()) return std::nullopt;
        const Operand& to = ins.operands[0];
        const auto import = [&](const Operand& o) -> const std::string* {
            return o.kind == Operand::Kind::Memory && o.base.empty() && o.index.empty() && image.is_import(o.value) ? &image.import_name(o.value) : nullptr;
        };
        if (const std::string* name = import(to)) return imports(*name);
        if (to.kind == Operand::Kind::Register) {   // (`mov esi, [import]` ... `call esi`)
            const std::string* one = nullptr;
            for (const Instruction& in : fn.insns)
                if (in.mnemonic == "mov" && in.operands.size() == 2 && is_register(in.operands[0], to.reg))
                    if (const std::string* name = import(in.operands[1])) {
                        if (one != nullptr && *one != *name) return std::nullopt;
                        one = name;
                    }
            if (one != nullptr) return imports(*one);
        }
        pointer = true;
        return std::nullopt;
    }

    // Whether ECX looks to be handed to the call at `i`: set in the straight line before it for nothing else the code shows.
    bool takes_ecx(std::size_t i) const {
        const Instruction& call = fn.insns[i];
        if (call.reads.contains("ecx")) return false;
        for (std::size_t k = i; k > 0;) {
            const Instruction& in = fn.insns[--k];
            if (in.flow != Flow::None || in.addr + in.size != fn.insns[k + 1].addr) return false;
            // (`mov eax, [ecx]` reads the table of the object ECX holds: it is handed over all the same)
            const bool table = in.mnemonic == "mov" && in.operands.size() == 2 && in.operands[1].kind == Operand::Kind::Memory && in.operands[1].base == "ecx" &&
                               in.operands[1].index.empty() && in.operands[1].value == 0;
            if (in.reads.contains("ecx") && !in.writes.contains("ecx") && !table) return false;
            if (in.writes.contains("ecx")) return true;
        }
        return false;
    }

    // Whether the push at `k` saves a register for the caller: one of those a function keeps, which nothing before it has set.
    bool saves(std::size_t k) const {
        const Operand& o = fn.insns[k].operands[0];
        if (o.kind != Operand::Kind::Register || (o.reg != "ebx" && o.reg != "esi" && o.reg != "edi" && o.reg != "ebp")) return false;
        return std::none_of(fn.insns.begin(), fn.insns.begin() + static_cast<std::ptrdiff_t>(k), [&](const Instruction& in) { return in.writes.contains(o.reg); });
    }

    bool pushes_halves(std::size_t i, const std::set<Va>& joined) const {
        for (std::size_t k = i; k > 0 && !joined.contains(fn.insns[k].addr);) {
            const Instruction& in = fn.insns[--k];
            if (in.flow != Flow::None) break;
            if (in.mnemonic == "push" && conventions::stack_delta(in) == std::int64_t{2}) return true;
        }
        return false;
    }

    std::int64_t pushed_before(std::size_t i, const std::set<Va>& joined) const {
        std::int64_t n = 0;
        for (std::size_t k = i; k > 0;) {
            if (joined.contains(fn.insns[k].addr)) break;
            const Instruction& in = fn.insns[--k];
            if (in.flow != Flow::None || in.addr + in.size != fn.insns[k + 1].addr) break;
            const std::optional<std::int64_t> d = conventions::stack_delta(in);
            if (!d || *d < 0 || (*d > 0 && in.mnemonic != "push")) break;
            if (in.mnemonic == "push" && !in.operands.empty() && saves(k)) continue;
            n += *d;
        }
        return n;
    }

    // The bytes of the function's own arguments its instructions reach by ESP, where the depth is known.
    std::int64_t reached(const Depths& depths, std::size_t entry) const {
        std::int64_t most = 0;
        for (std::size_t i = 0; i < fn.insns.size(); ++i) {
            const std::optional<std::int64_t> depth = depths.between(entry, i);
            if (!depth || *depth < 0) continue;
            for (const Operand& o : fn.insns[i].operands) {
                if (o.kind != Operand::Kind::Memory || o.base != "esp" || !o.index.empty()) continue;
                const std::int64_t at = static_cast<std::int64_t>(static_cast<std::int32_t>(o.value)) - *depth - 4;   // (past the return address)
                if (at >= 0 && at < 0x100) most = std::max(most, at / 4 * 4 + std::max<std::int64_t>(4, o.size == 8 ? 8 : 4));
            }
        }
        return most;
    }

    std::map<Va, Call> run(std::int64_t* arguments) {
        const std::vector<Instruction>& code = fn.insns;
        if (code.empty()) return {};
        for (std::size_t i = 0; i < code.size(); ++i) index[code[i].addr] = i;
        // place i: before instruction i; n + i: after it
        const std::size_t n = code.size();
        Depths depths(2 * n);
        const auto first = index.find(fn.start);
        if (first == index.end()) return {};
        const std::size_t entry = first->second;
        std::set<Va> joined;
        for (const Instruction& in : code)
            if (in.flow != Flow::Call && in.target) joined.insert(*in.target);
        for (const JumpTable& t : fn.tables) joined.insert(t.targets.begin(), t.targets.end());

        // the frame: `mov ebp, esp`, once
        std::optional<std::size_t> framed;
        int bases = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const Instruction& in = code[i];
            if (!in.writes.contains("ebp") || in.mnemonic == "pop" || in.mnemonic == "leave") continue;
            ++bases;
            if (in.mnemonic == "mov" && in.operands.size() == 2 && is_register(in.operands[0], "ebp") && is_register(in.operands[1], "esp")) framed = i;
        }
        if (bases != 1) framed.reset();
        // where each saved register is pushed: the first push of it before anything else is called
        std::map<std::string, std::size_t> saved;
        for (std::size_t i = 0; i < n && code[i].flow != Flow::Call; ++i)
            if (code[i].mnemonic == "push" && !code[i].operands.empty() && code[i].operands[0].kind == Operand::Kind::Register) saved.emplace(code[i].operands[0].reg, i);

        bool sound = true;
        const auto join = [&](std::size_t a, std::size_t b, std::int64_t d) { sound = sound && depths.join(a, b, d); };
        const auto to = [&](std::size_t after, Va va) {
            if (const auto it = index.find(va); it != index.end()) join(after, it->second, 0);
        };
        for (std::size_t i = 0; i < n; ++i) {
            const Instruction& in = code[i];
            const std::size_t before = i, after = n + i;
            if (in.flow == Flow::Return) {
                join(entry, before, 0);
                continue;
            }
            if (in.flow == Flow::Call) {
                bool plain = true, pointer = false;
                const std::optional<std::int64_t> pops = removed(i, plain, pointer);
                if (plain && pops) join(before, after, -*pops);
                else if (plain) {
                    const std::int64_t pushed = pushed_before(i, joined);
                    const bool cleaned = pushed != 0 && i + 1 < n && code[i + 1].mnemonic == "add" && conventions::stack_delta(code[i + 1]) == -pushed;
                    unknown.push_back({i, pushed, cleaned ? 0 : pushed, std::nullopt, true, pushes_halves(i, joined), pointer});
                }
            } else if (in.mnemonic == "leave") {
                if (framed) join(*framed, after, -4);
            } else if (framed && in.writes.contains("esp") && in.operands.size() == 2 && is_register(in.operands[0], "esp") &&
                       ((in.mnemonic == "mov" && is_register(in.operands[1], "ebp")) ||
                        (in.mnemonic == "lea" && in.operands[1].kind == Operand::Kind::Memory && in.operands[1].base == "ebp" && in.operands[1].index.empty()))) {
                join(*framed, after, in.mnemonic == "lea" ? -static_cast<std::int64_t>(static_cast<std::int32_t>(in.operands[1].value)) : 0);
            } else if (const std::optional<std::int64_t> d = conventions::stack_delta(in)) {
                join(before, after, *d);
            }
            // the last pops of a function with a frame: `pop edi / pop esi / pop ebx / leave`
            if (framed && in.mnemonic == "pop" && !in.operands.empty() && saved.contains(in.operands[0].reg) && in.operands[0].reg != "ebp") {
                std::size_t k = i + 1;
                while (k < n && ((code[k].mnemonic == "pop" && !code[k].operands.empty() && saved.contains(code[k].operands[0].reg) && code[k].operands[0].reg != "ebp") ||
                                 (code[k].flow == Flow::None && !code[k].writes.contains("esp") && !code[k].reads.contains("esp"))))
                    ++k;
                const bool ends = k < n && (code[k].mnemonic == "leave" || (code[k].mnemonic == "mov" && code[k].writes.contains("esp")));
                if (ends) join(n + saved.at(in.operands[0].reg), before, 0);
            }
            if (in.flow == Flow::Jump) {
                if (in.target) to(after, *in.target);
                for (const JumpTable& t : fn.tables)
                    if (t.site == in.addr)
                        for (const Va target : t.targets) to(after, target);
                continue;
            }
            if (in.flow == Flow::CondJump && in.target) to(after, *in.target);
            to(after, in.addr + in.size);
        }
        std::map<Va, Call> out;
        for (const Unknown& u : unknown)
            if (u.ask) out[code[u.at].addr] = {-1, false, false, takes_ecx(u.at)};
        if (!sound) return out;
        if (arguments != nullptr) *arguments = reached(depths, entry);
        if (unknown.empty()) return out;

        const auto settle = [&] {   // the ones both of whose sides are known by now
            for (Unknown& u : unknown)
                if (!u.removes)
                    if (const auto d = depths.between(u.at, n + u.at)) {
                        if (*d > 0 || *d % 4 != 0 || *d < -256) return false;
                        u.removes = -*d;
                    }
            return true;
        };
        if (!settle()) return out;
        // the ones that share a sum: what is pushed before each, when that comes to it
        std::vector<std::size_t> group(unknown.size());   // unknown calls that hang together
        for (std::size_t i = 0; i < group.size(); ++i) group[i] = i;
        const auto same = [&](std::size_t a, std::size_t b) {
            const std::size_t from = group[a], into = group[b];
            for (std::size_t& g : group)
                if (g == from) g = into;
        };
        std::map<std::size_t, std::size_t> of_root;
        const std::size_t known = depths.root(entry).first;
        for (std::size_t i = 0; i < unknown.size(); ++i) {
            if (unknown[i].removes) continue;
            for (const std::size_t place : {unknown[i].at, n + unknown[i].at}) {
                const std::size_t r = depths.root(place).first;
                if (r == known) continue;
                if (const auto [it, added] = of_root.emplace(r, i); !added) same(i, it->second);
            }
        }
        for (std::size_t g = 0; g < unknown.size(); ++g) {
            Depths trial = depths;
            bool agrees = true, checked = false;
            for (std::size_t i = 0; i < unknown.size(); ++i) {
                if (group[i] != g || unknown[i].removes) continue;
                const std::size_t at = unknown[i].at;
                if (const auto d = trial.between(at, n + at)) {
                    checked = true;
                    agrees = agrees && *d == -unknown[i].likely;
                } else {
                    trial.join(at, n + at, -unknown[i].likely);
                }
            }
            if (!agrees || (!checked && !framed)) continue;   // (with a frame the end says nothing: `mov esp, ebp`)
            depths = trial;
            for (std::size_t i = 0; i < unknown.size(); ++i)
                if (group[i] == g && !unknown[i].removes) {
                    unknown[i].removes = unknown[i].likely;
                    unknown[i].alone = false;
                }
        }

        if (arguments != nullptr) *arguments = reached(depths, entry);
        for (const Unknown& u : unknown) {
            if (!u.ask || !u.removes || u.halves || *u.removes % 4 != 0) continue;
            Call& call = out.at(code[u.at].addr);
            call.alone = u.alone;
            if (*u.removes > 0) {
                call.bytes = *u.removes;
                continue;
            }
            if (u.at + 1 < n && code[u.at + 1].addr == code[u.at].addr + code[u.at].size)   // a C function's: `add esp, 8`
                if (const Instruction& next = code[u.at + 1]; next.mnemonic == "add")
                    if (const auto d = conventions::stack_delta(next); d && *d < 0 && -*d <= u.pushed) {
                        call.bytes = -*d;
                        call.caller_removes = true;
                    }
            if (call.bytes < 0 && u.pushed == 0) call.bytes = 0;
        }
        return out;
    }
};

}  // namespace

std::map<Va, Call> of_function(Image& image, Va start, const conventions::Facts& facts, const ImportBytes& imports, std::int64_t* arguments) {
    if (image.bits() != 32) return {};
    return Solver{image, image.function(start), facts, imports, {}, {}}.run(arguments);
}

std::map<Va, Call> of_image(Image& image, const conventions::Facts& facts, const ImportBytes& imports) {
    std::map<Va, Call> out;
    for (const Va f : std::vector<Va>(image.functions())) out.merge(of_function(image, f, facts, imports));
    return out;
}

}  // namespace cb::analyze::pointer_calls
