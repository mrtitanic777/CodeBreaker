// See analyze/pointer_calls.hpp.
#include "analyze/pointer_calls.hpp"

#include <algorithm>
#include <array>
#include <compare>
#include <set>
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

// Which registers hold the same value, at every instruction: followed along every way through the function, and where ways meet only what holds on all of
// them is kept. It answers one question: is the object whose table a call goes through still in ECX? (OLEAUT32's 7FEFA2DD is entered with its object in ECX,
// compares, jumps, and calls `mov eax, [esi] / call [eax]` with ESI the copy: nothing near the call sets ECX, and the call was written without an object.)
class SameValues {
public:
    explicit SameValues(const Function& fn) : fn_(fn), in_(fn.insns.size()) {
        std::map<Va, std::size_t> index;
        for (std::size_t i = 0; i < fn.insns.size(); ++i) index[fn.insns[i].addr] = i;
        // (where only one way comes in, the state is that way's, as it is now: met with what it was the round before, `mov eax, [ecx]` in a loop no longer
        // knew EAX as the table of ECX, and every call of a loop over objects lost its object -- Task Manager's three pages)
        std::vector<int> ways(fn.insns.size(), 0);
        const auto way_to = [&](Va va) {
            if (const auto it = index.find(va); it != index.end()) ++ways[it->second];
        };
        way_to(fn.start);
        for (const Instruction& in : fn.insns) {
            if (in.flow == Flow::Return) continue;
            if (in.flow != Flow::Call && in.target) way_to(*in.target);
            if (in.flow != Flow::Jump) way_to(in.addr + in.size);
            for (const JumpTable& t : fn.tables)
                if (in.flow == Flow::Jump && t.site == in.addr)
                    for (const Va target : t.targets) way_to(target);
        }
        std::vector<std::size_t> left;
        const auto reach = [&](Va va, const State& with) {
            const auto it = index.find(va);
            if (it == index.end()) return;
            if (ways[it->second] > 1 ? meet(it->second, with) : in_[it->second] != with) {
                if (ways[it->second] <= 1) in_[it->second] = with;
                left.push_back(it->second);
            }
        };
        State entry{};
        for (std::size_t r = 0; r < kSlots; ++r) entry[r] = value({Kind::Entry, 0, static_cast<std::int64_t>(r)});
        entry[kPushed] = kNothing;
        reach(fn.start, entry);
        while (!left.empty()) {
            const std::size_t i = left.back();
            left.pop_back();
            const Instruction& in = fn.insns[i];
            const State after = step(i, *in_[i]);
            if (in.flow == Flow::Return) continue;
            if (in.flow != Flow::Call && in.target) reach(*in.target, after);
            if (in.flow == Flow::Jump) {
                for (const JumpTable& t : fn.tables)
                    if (t.site == in.addr)
                        for (const Va target : t.targets) reach(target, after);
                continue;
            }
            reach(in.addr + in.size, after);
        }
    }

    enum class Object { No, Yes, PushedToo };   // PushedToo: what was pushed last is the object as well, a COM method's first argument
    Object handed_over(std::size_t i) {
        if (!in_[i] || fn_.insns[i].operands.empty()) return Object::No;
        const State& at = *in_[i];
        const std::int64_t to = read(fn_.insns[i].operands[0], at);
        if (to < 0 || values_[static_cast<std::size_t>(to)].kind != Kind::Load) return Object::No;
        const std::int64_t table = values_[static_cast<std::size_t>(to)].a;
        if (table != value({Kind::Load, at[kEcx], 0})) return Object::No;
        return at[kPushed] == at[kEcx] ? Object::PushedToo : Object::Yes;
    }

private:
    static constexpr std::array<std::string_view, 8> kNames = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"};
    static constexpr std::size_t kEcx = 1, kPushed = 8, kSlots = 9;
    static constexpr std::int64_t kNothing = -1;
    using State = std::array<std::int64_t, kSlots>;   // the registers, and what was pushed last since the call before
    enum class Kind { Entry, Set, Met, Older, Load, Global };   // Load: what memory holds at {value, distance}; Global: at {address}; the others: {the instruction, the register}
    struct Value {
        Kind kind;
        std::int64_t a, b;
        auto operator<=>(const Value&) const = default;
    };

    std::int64_t value(const Value& v) {
        const auto [it, added] = known_.emplace(v, static_cast<std::int64_t>(values_.size()));
        if (added) values_.push_back(v);
        return it->second;
    }
    static std::optional<std::size_t> slot(std::string_view name) {
        const auto it = std::ranges::find(kNames, name);
        return it == kNames.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(it - kNames.begin()));
    }
    // What a four-byte operand holds; kNothing when that has no name here.
    std::int64_t read(const Operand& o, const State& at) {
        if (o.kind == Operand::Kind::Register) {
            const auto r = slot(o.reg);
            return r ? at[*r] : kNothing;
        }
        if (o.kind != Operand::Kind::Memory || !o.index.empty() || !(o.seg.empty() || o.seg == "ds" || o.seg == "ss")) return kNothing;
        // (the object is a variable of the program: `mov eax, [1E5196Ch] / mov eax, [eax] / push 9 / mov ecx, [1E5196Ch] / call [eax]`, Pinball's FlipperRebounderControl1)
        if (o.base.empty()) return value({Kind::Global, o.value, 0});
        const auto r = slot(o.base);
        if (!r || o.base == "esp" || depth(at[*r]) > 6) return kNothing;   // (a list walked in a loop has no end of such names)
        return value({Kind::Load, at[*r], static_cast<std::int64_t>(static_cast<std::int32_t>(o.value))});
    }
    int depth(std::int64_t v) const {
        int n = 0;
        for (; v >= 0 && values_[static_cast<std::size_t>(v)].kind == Kind::Load; v = values_[static_cast<std::size_t>(v)].a) ++n;
        return n;
    }
    bool comes_from(std::int64_t v, std::int64_t from) const {
        for (; v >= 0; v = values_[static_cast<std::size_t>(v)].a) {
            if (v == from) return true;
            if (values_[static_cast<std::size_t>(v)].kind != Kind::Load) return false;
        }
        return false;
    }

    State step(std::size_t i, const State& before) {
        const Instruction& in = fn_.insns[i];
        State out = before;
        const auto set = [&](std::size_t r) {
            const std::int64_t mine = value({Kind::Set, static_cast<std::int64_t>(i), static_cast<std::int64_t>(r)});
            for (std::size_t k = 0; k < kSlots; ++k)   // (the time before round a loop: another value under the same name)
                if (k != r && comes_from(before[k], mine)) out[k] = value({Kind::Older, static_cast<std::int64_t>(i), static_cast<std::int64_t>(k)});
            out[r] = mine;
        };
        if (in.flow == Flow::Call) {
            for (const std::size_t r : {std::size_t{0}, std::size_t{1}, std::size_t{2}}) set(r);
            out[kPushed] = kNothing;
            return out;
        }
        if (in.mnemonic == "push") {
            if (!in.operands.empty()) out[kPushed] = in.operands[0].size == 4 || in.operands[0].kind == Operand::Kind::Register ? read(in.operands[0], before) : kNothing;
            return out;
        }
        const bool copies = in.mnemonic == "mov" && in.operands.size() == 2 && in.operands[0].kind == Operand::Kind::Register && slot(in.operands[0].reg);
        const std::int64_t copied = copies ? read(in.operands[1], before) : kNothing;
        if (copied != kNothing) {
            out[*slot(in.operands[0].reg)] = copied;
            return out;
        }
        for (const std::string& w : in.writes)
            if (const auto r = slot(w); r && w != "esp") set(*r);
        return out;
    }

    // What holds at instruction i on this way too. -> whether less holds than before.
    bool meet(std::size_t i, const State& with) {
        if (!in_[i]) {
            in_[i] = with;
            return true;
        }
        const State old = *in_[i];
        State& now = *in_[i];
        for (std::size_t r = 0; r < kSlots; ++r) {
            if (old[r] == with[r]) continue;
            if (r == kPushed && (old[r] == kNothing || with[r] == kNothing)) {
                now[r] = kNothing;
                continue;
            }
            std::size_t first = 0;   // (registers that are the same as each other on both ways stay so)
            while (old[first] != old[r] || with[first] != with[r]) ++first;
            now[r] = value({Kind::Met, static_cast<std::int64_t>(i), static_cast<std::int64_t>(first)});
        }
        return now != old;
    }

    const Function& fn_;
    std::vector<std::optional<State>> in_;
    std::vector<Value> values_;
    std::map<Value, std::int64_t> known_;
};

struct Unknown {
    std::size_t at = 0;                    // the instruction
    std::int64_t pushed = 0;               // what is pushed in the straight line before it, after the call before
    std::int64_t likely = 0;               // what it then removes: all of it, or nothing when the caller removes as much right after it
    std::optional<std::int64_t> removes;   // what it is found to remove
    bool alone = true;
    bool halves = false;                   // words of two bytes are among what is pushed: a thunk that calls 16-bit code
    bool ask = false;                      // a call through a pointer that is not an import's
    bool more = false;                     // something is pushed in front of a branch before it as well, and may be the call's
    bool sure = false;                     // the function called after it says how much (leave_for_later)
    bool none = false;                     // what is pushed before it is for a later call
    bool guessed = false;                  // its count is what is pushed right before it, and nothing checks that
};

// The function with the code it jumps into that is no function's beginning: what stands behind the handler of a `__try`, whose address is in a table,
// is the end of the function all the same (`jmp L`, and at L `pop edi / pop esi / pop ebx / mov esp, ebp`).
// (`past_starts`: also into what is taken for a function, by a jump out of a function with a frame that has not given it back: a call at the end would have)
Function with_its_end(Image& image, Va start, bool past_starts = false) {
    Function out = image.function(start);
    if (out.insns.empty()) return out;
    past_starts = past_starts && out.insns.size() > 1 && out.insns[0].mnemonic == "push" && out.insns[1].mnemonic == "mov" && out.insns[1].writes.contains("ebp");
    std::set<Va> have, starts(image.functions().begin(), image.functions().end());
    for (const Instruction& in : out.insns) have.insert(in.addr);
    std::vector<Va> left;
    const auto follow = [&](const Instruction& in, const Instruction* before) {
        if (in.flow == Flow::Call || !in.target || have.contains(*in.target)) return;
        const bool gave_back = before != nullptr && (before->mnemonic == "leave" || (before->mnemonic == "pop" && before->writes.contains("ebp")));
        if (!starts.contains(*in.target) || (past_starts && !gave_back)) left.push_back(*in.target);
    };
    for (std::size_t i = 0; i < out.insns.size(); ++i) follow(out.insns[i], i > 0 ? &out.insns[i - 1] : nullptr);
    const std::size_t own = out.insns.size();
    while (!left.empty() && out.insns.size() < own + 4096) {
        const Va at = left.back();
        left.pop_back();
        if (have.contains(at) || !image.is_code(at)) continue;
        const Function more = image.linear(at, 64);
        for (std::size_t i = 0; i < more.insns.size(); ++i) {
            const Instruction& in = more.insns[i];
            if ((starts.contains(in.addr) && in.addr != at) || !have.insert(in.addr).second) break;
            out.insns.push_back(in);
            follow(in, i > 0 ? &more.insns[i - 1] : nullptr);
            if (in.flow == Flow::Jump || in.flow == Flow::Return) break;
        }
    }
    if (out.insns.size() != own) std::ranges::sort(out.insns, {}, &Instruction::addr);
    return out;
}

// What a function takes off before its own code runs: it pops its return address and its arguments and pushes the return address back (`pop ecx / pop edx /
// push ecx`), and its plain `ret` removes nothing more. (KERNEL32's BFF74230, which takes a critical section. With nothing said of its argument the stack of each
// function that calls it did not come out, no call in them had a count, and QueueUserAPC called the gate with two arguments of four.)
std::int64_t taken_at_the_start(const Function& fn) {
    const std::vector<Instruction>& code = fn.insns;
    const auto moves = [&](std::size_t i, std::string_view how) { return i < code.size() && code[i].mnemonic == how && code[i].operands.size() == 1 && code[i].operands[0].kind == Operand::Kind::Register; };
    std::size_t n = 0;
    while (moves(n, "pop") && conventions::stack_delta(code[n]) == std::int64_t{-4}) ++n;
    return n >= 2 && moves(n, "push") && code[n].operands[0].reg == code[0].operands[0].reg ? static_cast<std::int64_t>(n - 1) * 4 : 0;
}

struct Solver {
    Image& image;
    const Function& fn;
    const conventions::Facts& facts;
    const ImportBytes& imports;
    std::map<Va, std::size_t> index;
    std::vector<Unknown> unknown;
    mutable std::map<Va, std::optional<std::int64_t>> known_ends;   // (of the functions asked about, see at_its_end)

    // What a function without a return of its own removes: its end stands behind the handler of its `catch` or `__try`, which is
    // taken for a function, and so may the end be.
    // (WB32's 419310, a method of three arguments: the call before each call of it was given two of them)
    std::optional<std::int64_t> at_its_end(Va function) const {
        const auto [it, added] = known_ends.try_emplace(function);
        if (!added) return it->second;
        std::optional<std::int64_t> removes;
        for (const Instruction& in : with_its_end(image, function, true).insns) {
            if (in.flow != Flow::Return) continue;
            const std::int64_t bytes = in.operands.empty() ? 0 : in.operands[0].value;
            if (removes && *removes != bytes) return std::nullopt;
            removes = bytes;
        }
        return it->second = removes;
    }

    // What a call removes: known (0 or more), unknown (nullopt), or a function that moves the stack its own way (`plain` false).
    std::optional<std::int64_t> removed(std::size_t i, bool& plain, bool& pointer) const {
        const Instruction& ins = fn.insns[i];
        plain = true;
        pointer = false;
        if (ins.target) {
            const auto f = facts.find(*ins.target);
            if (f == facts.end()) return std::nullopt;
            if (f->second.thunk_of && f->second.shape == conventions::Shape::ImportThunk) return imports(*f->second.thunk_of);
            if (hands_on(image.function(*ins.target))) {
                pointer = true;
                return std::nullopt;
            }
            for (const Instruction& in : image.function(*ins.target).insns)   // (`_chkstk`: it leaves with more stack than it came with)
                if ((in.mnemonic == "mov" || in.mnemonic == "xchg") && in.writes.contains("esp") && in.operands.size() == 2 && !is_register(in.operands[1], "ebp")) plain = false;
            const std::optional<std::int64_t> removes = f->second.removes ? f->second.removes : at_its_end(*ins.target);
            return removes ? std::optional(*removes + taken_at_the_start(image.function(*ins.target))) : std::nullopt;
        }
        if (ins.operands.empty()) return std::nullopt;
        const Operand& to = ins.operands[0];
        const auto import = [&](const Operand& o) -> const std::string* {
            return o.kind == Operand::Kind::Memory && o.base.empty() && o.index.empty() && image.is_import(o.value) ? &image.import_name(o.value) : nullptr;
        };
        if (const std::string* name = import(to)) return imports(*name);
        if (to.kind == Operand::Kind::Register) {   // (`mov esi, [import]` ... `call esi`)
            const std::string* one = nullptr;
            bool several = false, own_cleanup = false;
            for (const Instruction& in : fn.insns)
                if (in.mnemonic == "mov" && in.operands.size() == 2 && is_register(in.operands[0], to.reg))
                    if (const std::string* name = import(in.operands[1])) {
                        several = several || (one != nullptr && *one != *name);
                        own_cleanup = own_cleanup || imports(*name).value_or(0) != 0;
                        one = name;
                    }
            // (one of two C functions is a pointer like any other: FINDSTR compares with strncmp or _strnicmp, `call ebx`. Where one removes its own arguments the
            // register holds now this and now that, and the decompiler knows which: RICHED32's DinkieWndProc calls GetWindowLongA through EDI)
            if (one != nullptr && !several) return imports(*one);
            if (own_cleanup) return std::nullopt;
        }
        pointer = true;
        return std::nullopt;
    }

    // Whether ECX looks to be handed to the call at `i`: set in the straight line before it for nothing else the code shows.
    bool takes_ecx(std::size_t i) const {
        const Instruction& call = fn.insns[i];
        if (call.reads.contains("ecx")) return false;
        // the register that holds the table; of `call eax` the one the function was read from: `mov eax, [ecx] / mov eax, [eax+14h] / call eax`
        const bool in_memory = !call.operands.empty() && call.operands[0].kind == Operand::Kind::Memory;
        std::string through = call.operands.empty() ? "" : std::string(in_memory ? call.operands[0].base : call.operands[0].reg);
        bool read = in_memory;
        for (std::size_t k = i; k > 0;) {
            const Instruction& in = fn.insns[--k];
            if (in.flow != Flow::None || in.addr + in.size != fn.insns[k + 1].addr) return false;
            // (`mov eax, [ecx]` reads the table of the object ECX holds: it is handed over all the same)
            const bool table = in.mnemonic == "mov" && in.operands.size() == 2 && in.operands[1].kind == Operand::Kind::Memory && in.operands[1].base == "ecx" &&
                               in.operands[1].index.empty() && in.operands[1].value == 0 && read && is_register(in.operands[0], through.c_str());
            // (only what the call goes through is the table: `mov eax, [ecx] / push eax / mov eax, [eax] / call [eax+4]` reads a pointer from where ECX points, and the
            // object is the one pushed. SHELL32's RegItems_AddToShellFolder took its return address for its first argument after such a call)
            if (!through.empty() && in.writes.contains(through) && !table) {
                const bool moved = in.mnemonic == "mov" && in.operands.size() == 2;
                const bool loads = moved && !read && in.operands[1].kind == Operand::Kind::Memory;
                through = loads ? std::string(in.operands[1].base) : moved && in.operands[1].kind == Operand::Kind::Register ? std::string(in.operands[1].reg) : "";
                read = read || loads;
            }
            if (in.reads.contains("ecx") && !in.writes.contains("ecx") && !table) return false;
            // (`rep stosd` counts ECX down to nothing: VSW6 of Windows NT 4 clears its record between the arguments of its first callback, which was taken for a
            // method, and came back with three of them in the registers its caller had saved)
            if (in.mnemonic.starts_with("rep")) return false;
            if (in.writes.contains("ecx")) return true;
        }
        return false;
    }

    // How many arguments the call at `i` surely has in registers. What is put in EDX in the straight line before it and read by nothing is its second, and then it
    // has a first, in ECX, wherever that was set; what is put in ECX so is its first. No compiler writes a register for nobody.
    int in_registers(std::size_t i) const {
        static const std::set<std::string_view> kSets = {"mov", "lea", "xor", "movzx", "movsx", "add", "sub", "and", "or", "shl", "shr", "sar", "inc", "dec", "neg", "not"};
        const auto put = [&](const char* reg) {
            if (fn.insns[i].reads.contains(reg)) return false;
            for (std::size_t k = i; k > 0;) {
                const Instruction& in = fn.insns[--k];
                if (in.flow != Flow::None || in.addr + in.size != fn.insns[k + 1].addr) return false;
                if (in.writes.contains(reg)) return kSets.contains(in.mnemonic) && !in.operands.empty() && in.operands[0].kind == Operand::Kind::Register;
                if (in.reads.contains(reg)) return false;
            }
            return false;
        };
        return put("edx") ? 2 : put("ecx") ? 1 : 0;
    }

    // Whether the calls at `i` and `j` go through the same variable, a local or a global that the function sets once at most.
    bool one_variable(std::size_t i, std::size_t j) const {
        const Instruction &a = fn.insns[i], &b = fn.insns[j];
        if (a.operands.empty() || b.operands.empty()) return false;
        const auto same = [&x = a.operands[0]](const Operand& y) { return y.kind == Operand::Kind::Memory && y.base == x.base && y.index == x.index && y.value == x.value; };
        const Operand& slot = a.operands[0];
        if (slot.kind != Operand::Kind::Memory || !slot.index.empty() || !(slot.base.empty() || (slot.base == "ebp" && framed())) || !same(b.operands[0])) return false;
        return std::ranges::count_if(fn.insns, [&](const Instruction& in) { return in.flow == Flow::None && in.operands.size() == 2 && in.mnemonic != "cmp" && in.mnemonic != "test" && same(in.operands[0]); }) <= 1;
    }

    bool framed() const {
        return std::ranges::any_of(fn.insns, [](const Instruction& in) { return in.mnemonic == "mov" && in.operands.size() == 2 && is_register(in.operands[0], "ebp") && is_register(in.operands[1], "esp"); });
    }

    // Whether EDX was given a value since the call before the one at `i`, whatever has read it there.
    bool sets_edx(std::size_t i) const {
        for (std::size_t k = i; k > 0;) {
            const Instruction& in = fn.insns[--k];
            if ((in.flow != Flow::None && in.flow != Flow::CondJump) || in.addr + in.size != fn.insns[k + 1].addr) return false;
            if (in.writes.contains("edx")) return in.mnemonic.starts_with("mov");
        }
        return false;
    }

    // Whether the push at `k` saves a register for the caller: one of those a function keeps, which nothing before it has set.
    bool saves(std::size_t k) const {
        const Operand& o = fn.insns[k].operands[0];
        if (o.kind != Operand::Kind::Register || (o.reg != "ebx" && o.reg != "esi" && o.reg != "edi" && o.reg != "ebp")) return false;
        return std::none_of(fn.insns.begin(), fn.insns.begin() + static_cast<std::ptrdiff_t>(k), [&](const Instruction& in) { return in.addr >= fn.start && in.writes.contains(o.reg); });   // (a piece of it may stand before it)
    }

    bool pushes_halves(std::size_t i, const std::set<Va>& joined) const {
        for (std::size_t k = i; k > 0 && !joined.contains(fn.insns[k].addr);) {
            const Instruction& in = fn.insns[--k];
            if (in.flow != Flow::None) break;
            if (in.mnemonic == "push" && conventions::stack_delta(in) == std::int64_t{2}) return true;
        }
        return false;
    }

    // (What is popped into memory right after the call was pushed before it and is none of its arguments: KERNEL32's BFF766CC keeps EAX and EDI on the stack while it
    // calls the gate with three, and pops them into the structure the gate has filled. It was given four.)
    std::int64_t pushed_before(std::size_t i, const std::set<Va>& joined) const {
        std::int64_t n = 0, kept = 0;
        for (std::size_t k = i + 1; k < fn.insns.size() && !joined.contains(fn.insns[k].addr) && fn.insns[k].addr == fn.insns[k - 1].addr + fn.insns[k - 1].size; ++k) {
            const Instruction& in = fn.insns[k];
            if (in.mnemonic != "pop" || in.operands.empty() || in.operands[0].kind != Operand::Kind::Memory || conventions::stack_delta(in) != std::int64_t{-4}) break;
            kept += 4;
        }
        std::vector<std::pair<std::int64_t, bool>> pushes;   // the last first: its size, and whether it may be an argument
        for (std::size_t k = i; k > 0;) {
            if (joined.contains(fn.insns[k].addr)) break;
            const Instruction& in = fn.insns[--k];
            if (in.flow != Flow::None || in.addr + in.size != fn.insns[k + 1].addr) break;
            const std::optional<std::int64_t> d = conventions::stack_delta(in);
            if (!d || *d < 0 || (*d > 0 && in.mnemonic != "push")) break;
            if (*d > 0) pushes.emplace_back(*d, in.operands.empty() || !saves(k));
        }
        for (; kept > 0 && pushes.size() > 1 && pushes.back().first == 4; kept -= 4) pushes.pop_back();
        for (const auto& [bytes, argument] : pushes)
            if (argument) n += bytes;
        return n;
    }

    // The bytes of arguments a call of a known function finds on the stack: what it removes, or what its caller removes after it, or what its code reads.
    // (`by_caller`: the last of them, which may clean up after a call before it as well)
    std::int64_t taken(std::size_t i, bool& by_caller) const {
        by_caller = false;
        bool plain = true, pointer = false;
        const std::optional<std::int64_t> pops = removed(i, plain, pointer);
        if (!plain || !pops) return 0;
        if (*pops > 0) return *pops;
        if (const Va to = fn.insns[i].target.value_or(0); to != 0)
            if (const auto f = facts.find(to); f != facts.end() && !f->second.variadic && !f->second.callers_differ && f->second.args) return *f->second.args * 4;
        if (i + 1 < fn.insns.size() && fn.insns[i + 1].mnemonic == "add")
            if (const auto d = conventions::stack_delta(fn.insns[i + 1]); d && *d < 0) {
                by_caller = true;
                return -*d;
            }
        return 0;
    }

    // What the `add esp, ...` behind the call at `i` removes: right behind it, or with others in between that leave the stack alone (`call [ecx+78h] / xor ax, ax /
    // add esp, 12` of VSASC8's VwStreamSection). `leaves`: nothing but pops stand between it and the function's end, so it may be room for variables that goes.
    std::optional<std::int64_t> cleaned_after(std::size_t i, const std::set<Va>& joined, bool& leaves) const {
        leaves = false;
        bool jumped = false;
        for (std::size_t k = i + 1, seen = 0; k < fn.insns.size() && seen < 8; ++k, ++seen) {
            const Instruction& in = fn.insns[k];
            if (!jumped && fn.insns[k - 1].addr + fn.insns[k - 1].size != in.addr) return std::nullopt;
            if (!jumped && k > i + 1 && joined.contains(in.addr)) return std::nullopt;
            jumped = false;
            // (several calls share what comes after them: `call [edi+12ECh] / jmp L`, and at L `add esp, 10h`, seven times in VSMSW's VwStreamRead)
            if (in.flow == Flow::Jump && in.target) {
                const auto to = std::ranges::find(fn.insns, *in.target, &Instruction::addr);
                if (to == fn.insns.end()) return std::nullopt;
                k = static_cast<std::size_t>(to - fn.insns.begin()) - 1;   // (the loop steps on to it)
                jumped = true;
                continue;
            }
            if (in.flow != Flow::None) return std::nullopt;
            if (!in.writes.contains("esp")) continue;
            const std::optional<std::int64_t> d = conventions::stack_delta(in);
            if (in.mnemonic != "add" || !d || *d >= 0) return std::nullopt;
            if (k > i + 1) {
                std::size_t e = k + 1;
                while (e < fn.insns.size() && fn.insns[e].mnemonic == "pop") ++e;
                leaves = e < fn.insns.size() && fn.insns[e].flow == Flow::Return;
            }
            return -*d;
        }
        return std::nullopt;
    }

    // Whether `need` bytes are pushed for the call at `i` on every way that leads to it, with no call in between: in front of a branch (`push [esi] / push [ebp] /
    // push 1 / test ... / je L / push 20h / call [edi+12ECh]`), or each way its own, all of them led to one call (`push 6 / jmp L`, ten times, and at L
    // `call [edi+12F0h] / add esp, 10h`). VSMSW of Windows NT 4 handed Quick View a tab without the numbers that say where it belongs.
    bool pushed_on_every_way(std::size_t i, std::int64_t need) const {
        std::multimap<Va, std::size_t> comes;
        for (std::size_t k = 0; k < fn.insns.size(); ++k)
            if (fn.insns[k].flow != Flow::Call && fn.insns[k].target) comes.emplace(*fn.insns[k].target, k);
        for (const JumpTable& t : fn.tables)
            if (const auto site = index.find(t.site); site != index.end())
                for (const Va to : std::set<Va>(t.targets.begin(), t.targets.end())) comes.emplace(to, site->second);
        std::set<std::pair<std::size_t, std::int64_t>> seen;
        std::vector<std::pair<std::size_t, std::int64_t>> left{{i, need}};   // (an instruction, and what must have been pushed before it)
        while (!left.empty()) {
            const auto [at, lacks] = left.back();
            left.pop_back();
            if (lacks == 0 || !seen.emplace(at, lacks).second) continue;
            if (seen.size() > 2000) return false;
            bool any = false;
            const auto before = [&](std::size_t k) {
                any = true;
                const Instruction& in = fn.insns[k];
                const std::optional<std::int64_t> d = conventions::stack_delta(in);
                if (in.flow == Flow::Call || in.flow == Flow::Return || !d || *d < 0 || *d > lacks || (*d > 0 && (in.mnemonic != "push" || in.operands.empty() || saves(k)))) return false;
                left.emplace_back(k, lacks - *d);
                return true;
            };
            const auto [from, to] = comes.equal_range(fn.insns[at].addr);
            for (auto it = from; it != to; ++it)
                if (!before(it->second)) return false;
            if (at > 0 && fn.insns[at - 1].flow != Flow::Jump && fn.insns[at - 1].flow != Flow::Return && fn.insns[at - 1].addr + fn.insns[at - 1].size == fn.insns[at].addr && !before(at - 1))
                return false;
            if (!any) return false;
        }
        return true;
    }

    // Whether the call in front of what is pushed for the one at `i` is one nobody knows the arguments of, with something pushed for it: it may have left some.
    bool may_leave(std::size_t i, const std::set<Va>& joined) const {
        for (std::size_t k = i; k > 0 && !joined.contains(fn.insns[k].addr);) {
            const Instruction& in = fn.insns[--k];
            if (in.addr + in.size != fn.insns[k + 1].addr) return false;
            if (in.flow == Flow::Call) return std::ranges::any_of(unknown, [&](const Unknown& u) { return u.at == k && u.pushed > 0; });
            if (in.flow != Flow::None) return false;
        }
        return false;
    }

    // `printf("%d %d", a->legs(), a->speed())`, `add(l->state(), r, n)`: what is pushed before `legs` and `state` is for the function called after them, all of
    // it when that function needs as much. They take nothing. When it needs less -- `f(o->get(&t), a, b)` -- the rest is the
    // call's before it, where that is the only one and no call in front of it can have left something.
    void leave_for_later(const std::set<Va>& joined) {
        for (std::size_t i = 0; i < fn.insns.size(); ++i) {
            if (fn.insns[i].flow != Flow::Call) continue;
            bool by_caller = false;
            const std::int64_t whole = taken(i, by_caller);
            std::int64_t need = whole;
            std::vector<Unknown*> passed;
            for (std::size_t k = i; need > 0 && k > 0 && !joined.contains(fn.insns[k].addr);) {
                const Instruction& in = fn.insns[--k];
                if (in.addr + in.size != fn.insns[k + 1].addr) break;
                if (in.flow == Flow::Call) {
                    const auto u = std::ranges::find(unknown, k, &Unknown::at);
                    if (u == unknown.end() || !u->ask) break;
                    passed.push_back(&*u);
                    continue;
                }
                const std::optional<std::int64_t> d = conventions::stack_delta(in);
                if (in.flow != Flow::None || !d || (*d != 0 && in.mnemonic != "push")) break;
                need -= *d;
            }
            if (need > 0 || passed.empty()) continue;
            std::int64_t rest = 0;
            // (all that is pushed before the first of them, not a part of it)
            if (pushed_before(passed.back()->at, joined) > 0) {
                std::int64_t pushed = 0;
                for (const Unknown* u : passed) pushed += u->pushed;
                std::int64_t after = 0;   // (pushed behind the last of them)
                for (std::size_t k = passed.front()->at + 1; k < i; ++k) after += conventions::stack_delta(fn.insns[k]).value_or(0);
                rest = pushed + after - whole;
                if (rest < 0 || (rest > 0 && (by_caller || passed.size() != 1 || may_leave(passed.back()->at, joined)))) continue;
            } else if (need != 0) {
                continue;
            }
            // (what the caller cleans up may be a C function's before it too; a method cleans up itself)
            if (by_caller && !std::ranges::all_of(passed, [&](const Unknown* u) { return takes_ecx(u->at); })) continue;
            for (Unknown* u : passed) u->likely = rest, u->none = rest == 0, u->sure = true;
        }
    }

    // Whether something is pushed since the call before that pushed_before does not count: in front of a branch both of whose ways use it, or on the ways
    // that meet before the call. (KERNEL32's BFF86EAE: `push edi / jne L`, and at L two more pushes and a call of three arguments)
    bool pushed_further(std::size_t i) const {
        std::multimap<Va, std::size_t> jumps;
        for (std::size_t k = 0; k < fn.insns.size(); ++k)
            if (fn.insns[k].flow != Flow::Call && fn.insns[k].target) jumps.emplace(*fn.insns[k].target, k);
        std::set<std::pair<std::size_t, bool>> seen;
        std::vector<std::pair<std::size_t, bool>> left{{i, false}};   // (an instruction, and whether a branch lies between it and the call)
        while (!left.empty()) {
            const auto [at, branched] = left.back();
            left.pop_back();
            if (!seen.emplace(at, branched).second) continue;
            const auto before = [&](std::size_t k, bool far) {   // -> whether it pushes what may be the call's
                const Instruction& in = fn.insns[k];
                if (in.flow == Flow::Call || in.flow == Flow::Return) return false;
                far = far || in.flow != Flow::None;
                const std::optional<std::int64_t> d = conventions::stack_delta(in);
                if (!d || *d < 0) return false;
                if (in.mnemonic == "push" && far && !in.operands.empty() && !saves(k)) return true;
                left.emplace_back(k, far);
                return false;
            };
            const auto [from, to] = jumps.equal_range(fn.insns[at].addr);
            const bool meets = from != to;
            for (auto it = from; it != to; ++it)
                if (before(it->second, true)) return true;
            if (at > 0 && fn.insns[at - 1].flow != Flow::Jump && fn.insns[at - 1].addr + fn.insns[at - 1].size == fn.insns[at].addr && before(at - 1, branched || meets)) return true;
        }
        return false;
    }

    // The bytes of the function's own arguments its instructions reach by ESP, where the depth is known, or by EBP once `framed` (`mov ebp, esp`) has run: other
    // instructions may stand before that one (the VwStreamOpen of Windows NT 4's viewers reads its fourth argument there, and its fifth by EBP).
    std::int64_t reached(const Depths& depths, std::size_t entry, std::optional<std::size_t> framed) const {
        std::int64_t most = 0;
        const std::optional<std::int64_t> base = framed ? depths.between(entry, *framed) : std::nullopt;
        for (std::size_t i = 0; i < fn.insns.size(); ++i) {
            const std::optional<std::int64_t> depth = depths.between(entry, i);
            for (const Operand& o : fn.insns[i].operands) {
                if (o.kind != Operand::Kind::Memory || !o.index.empty() || (o.base != "esp" && o.base != "ebp")) continue;
                const std::optional<std::int64_t>& from = o.base == "esp" ? depth : base;
                if (!from || *from < 0) continue;
                const std::int64_t at = static_cast<std::int64_t>(static_cast<std::int32_t>(o.value)) - *from - 4;   // (past the return address)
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
        for (std::size_t i = entry; i < n && code[i].flow != Flow::Call; ++i)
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
                    std::int64_t pushed = pushed_before(i, joined);
                    bool leaves = false;
                    const std::optional<std::int64_t> off = cleaned_after(i, joined, leaves);
                    const bool all = off && *off > pushed && !leaves && !pushes_halves(i, joined) && pushed_on_every_way(i, *off);
                    if (all) pushed = *off;
                    const bool cleaned = pushed != 0 && off == pushed && !leaves;
                    unknown.push_back({i, pushed, cleaned ? 0 : pushed, std::nullopt, true, pushes_halves(i, joined), pointer, !all && pushed_further(i)});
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
        leave_for_later(joined);
        std::map<Va, Call> out;
        std::set<Va> left_there, pushed_too, handed, pushed_last;   // the calls whose object is still in ECX from long before; those that push it as well
        if (std::ranges::any_of(unknown, &Unknown::ask)) {
            SameValues same(fn);
            for (const Unknown& u : unknown) {
                if (!u.ask) continue;
                const Va at = code[u.at].addr;
                if (code[u.at].target) {   // (a function that hands on: no method)
                    out[at] = {-1, false, false, false};
                    continue;
                }
                const bool near = takes_ecx(u.at);
                const SameValues::Object whose = same.handed_over(u.at), object = near ? SameValues::Object::No : whose;
                if (whose != SameValues::Object::No) handed.insert(at);
                if (whose == SameValues::Object::PushedToo) pushed_last.insert(at);
                if (object == SameValues::Object::Yes) left_there.insert(at);
                if (object == SameValues::Object::PushedToo) pushed_too.insert(at);
                out[at] = {-1, false, false, near || object == SameValues::Object::Yes};
                out[at].registers = in_registers(u.at);
                if (const auto& operands = code[u.at].operands; !operands.empty() && operands[0].kind == Operand::Kind::Memory && !operands[0].base.empty() && operands[0].index.empty())
                    out[at].field = static_cast<std::int64_t>(static_cast<std::int32_t>(operands[0].value));
                out[at].method = whose == SameValues::Object::Yes;   // (as far as the code before the call says: what follows can say more, below)
                // what was pushed for it goes right behind it: a C function's, whatever becomes of the sums below (DEBMP's CHUpdateParagraphFunctions makes sixty
                // such calls of one pointer, and the arguments of its last ones come from several branches)
                bool leaves = false;
                // (whatever ECX holds: a method takes its arguments off itself. FINDSTR's `call ebx`, strncmp, with a pointer left in ECX from the call before)
                if (u.pushed > 0 && !u.halves && !u.more && cleaned_after(u.at, joined, leaves) == u.pushed && !leaves) {
                    out[at].bytes = u.pushed;
                    out[at].caller_removes = true;
                    out[at].registers = 0;
                    out[at].object = out[at].method = false;
                }
            }
        }
        if (!sound) return out;
        if (arguments != nullptr) *arguments = reached(depths, entry, framed);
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
            // (nothing says whether what was pushed before a branch is an argument of the call: better no count than one that may lose an argument)
            bool open = false;
            for (std::size_t i = 0; i < unknown.size(); ++i) open = open || (group[i] == g && !unknown[i].removes && unknown[i].ask && unknown[i].more);
            if (open) continue;   // (two calls that both miss it agree with each other)
            depths = trial;
            for (std::size_t i = 0; i < unknown.size(); ++i)
                if (group[i] == g && !unknown[i].removes) {
                    unknown[i].removes = unknown[i].likely;
                    unknown[i].alone = false;
                    unknown[i].guessed = !checked && !unknown[i].sure;
                }
        }

        if (arguments != nullptr) *arguments = reached(depths, entry, framed);
        for (const Unknown& u : unknown) {
            if (!u.ask || !u.removes || u.halves || *u.removes % 4 != 0) continue;
            Call& call = out.at(code[u.at].addr);
            call.alone = u.alone;
            call.guessed = u.guessed;
            call.bytes = -1;
            call.caller_removes = false;
            if (*u.removes > 0) {
                call.bytes = *u.removes;
                continue;
            }
            bool leaves = false;
            if (const auto d = cleaned_after(u.at, joined, leaves); d && *d <= u.pushed) {   // a C function's: `add esp, 8`
                call.bytes = *d;
                call.caller_removes = true;
            }
            if (call.bytes < 0 && (u.pushed == 0 || u.none)) call.bytes = 0;
        }
        // What one call through a variable takes in registers, another through it takes as well. (GDI32's BFF40940 calls its [ebp - 4] with a character from a count,
        // `mov edx, esi`, or from a list, `mov dx, [esi] / cmp dx, 0FFFFh / je`: read by the comparison, the second looked like nobody's argument and was not handed over)
        std::vector<std::size_t> alike;
        for (const Unknown& one : unknown)
            for (const Unknown& other : unknown)
                if (const auto a = out.find(code[one.at].addr), b = out.find(code[other.at].addr); a != out.end() && b != out.end() && a->second.registers == 2 && b->second.registers < 2 &&
                    one_variable(one.at, other.at) && sets_edx(other.at))
                    alike.push_back(other.at);
        for (const std::size_t i : alike) out.at(code[i].addr).registers = 2;
        for (auto& [at, call] : out) {
            if (call.caller_removes) call.registers = 0;   // (a C function takes none)
            if (call.caller_removes) call.object = false;   // (a C function: no method leaves its arguments there)
            if (pushed_too.contains(at) && call.bytes == 0) call.object = true;         // (what was pushed made room for a local, and is no argument)
            call.method = handed.contains(at) && !call.caller_removes && (call.bytes == 0 || !pushed_last.contains(at));
        }
        return out;
    }
};

}  // namespace

bool hands_on(const Function& function) {
    const auto through_far_pointer = [](const Instruction& in) {   // (`call far [402000h]`)
        return in.mnemonic == "lcall" && !in.operands.empty() && in.operands[0].kind == Operand::Kind::Memory && in.operands[0].base.empty() && in.operands[0].index.empty();
    };
    if (function.insns.size() >= 2) {
        const Instruction& number = function.insns[0];
        if (number.mnemonic == "mov" && number.operands.size() == 2 && is_register(number.operands[0], "eax") && number.operands[1].kind == Operand::Kind::Immediate &&
            through_far_pointer(function.insns[1]))
            return true;
    }
    for (const Instruction& in : function.insns) {
        if (in.mnemonic == "pop" && !in.operands.empty()) {
            const Operand& to = in.operands[0];
            return to.kind == Operand::Kind::Memory && to.base == "esp" && to.index.empty() && to.value == 0;
        }
        if (in.flow != Flow::None || in.writes.contains("esp")) return false;   // (what it pushed itself is no return address)
    }
    return false;
}

std::map<Va, Call> of_function(Image& image, Va start, const conventions::Facts& facts, const ImportBytes& imports, std::int64_t* arguments) {
    if (image.bits() != 32) return {};
    const Function whole = with_its_end(image, start);
    std::map<Va, Call> out = Solver{image, whole, facts, imports, {}, {}, {}}.run(arguments);
    if (const Function& own = image.function(start); own.insns.size() != whole.insns.size())   // (the calls of the rest are the other function's to say)
        std::erase_if(out, [&](const auto& call) { return std::ranges::find(own.insns, call.first, &Instruction::addr) == own.insns.end(); });
    return out;
}

bool takes_nothing(std::string_view import) { return import.starts_with("__p_") || import == "_errno" || import == "__doserrno"; }

bool returns_a_word(const Function& function) {
    bool any = false;
    for (std::size_t k = 0; k < function.insns.size(); ++k) {
        if (function.insns[k].flow != Flow::Return) continue;
        bool word = false;
        for (std::size_t b = k; b-- > 0 && !word;) {
            const Instruction& in = function.insns[b];
            if (in.flow != Flow::None) return false;
            if (!in.writes.contains("eax")) continue;
            if ((in.mnemonic != "movzx" && in.mnemonic != "movsx") || in.operands.size() != 2 || in.operands[0].size != 2 || in.operands[1].size != 1) return false;
            word = true;
        }
        if (!word) return false;
        any = true;
    }
    return any;
}

std::map<Va, std::int64_t> counted_calls(const Function& function) {
    std::map<Va, std::int64_t> out;
    const std::vector<Instruction>& code = function.insns;
    std::set<Va> entered;   // (where another way comes in)
    for (const Instruction& in : code)
        if (in.target && in.flow != Flow::Call) entered.insert(*in.target);
    for (const JumpTable& table : function.tables) {
        entered.insert(table.targets.begin(), table.targets.end());
        if (table.default_target) entered.insert(*table.default_target);
    }
    // The one jump that leads to instruction `k`, when nothing else does: what was pushed before it is there as well. (WKSVIEW's `push 1 / push 3 / call xbseek /
    // add esp, 0Ch`, the file pushed before the test that leads there: it was written `xbseek(3,1)`)
    const auto only_way_to = [&](std::size_t k) -> std::optional<std::size_t> {
        if (k == 0 || (code[k - 1].flow != Flow::Jump && code[k - 1].flow != Flow::Return) || code[k].addr == function.start) return std::nullopt;
        for (const JumpTable& table : function.tables)
            if (std::ranges::find(table.targets, code[k].addr) != table.targets.end() || table.default_target == code[k].addr) return std::nullopt;
        std::optional<std::size_t> from;
        for (std::size_t j = 0; j < code.size(); ++j)
            if (code[j].target == code[k].addr && code[j].flow != Flow::Call) {
                if (from) return std::nullopt;
                from = j;
            }
        return from;
    };
    for (std::size_t i = 0; i < code.size(); ++i) {
        const Instruction& call = code[i];
        const bool named = call.target || (call.operands.size() == 1 && call.operands[0].kind == Operand::Kind::Memory && call.operands[0].base.empty() && call.operands[0].index.empty());
        if (call.flow != Flow::Call || call.mnemonic != "call" || !named) continue;
        // what the caller takes off: `add esp, N`, or `pop ecx` once a word, at most a few instructions on
        std::int64_t removed = 0;
        bool number = false;   // (its result is on the x87 stack: a count alone would lose it)
        // (what runs after the call, whoever else comes there: two calls share one `add esp, 0Ch`, the second with a jump to it -- NOTEPAD's ReverseScan)
        std::size_t at = i;
        for (int steps = 0, jumped = 0; steps < 5 && at + 1 < code.size() && code[at + 1].addr == code[at].addr + code[at].size; ++steps, ++at) {
            if (code[at + 1].flow == Flow::Jump && code[at + 1].target && jumped++ == 0) {
                const auto to = std::ranges::find(code, *code[at + 1].target, &Instruction::addr);
                if (to == code.end() || to == code.begin() || (to - 1)->addr + (to - 1)->size != to->addr) break;
                at = static_cast<std::size_t>(to - code.begin()) - 1;
            }
            const Instruction& after = code[at + 1];
            if (after.mnemonic.starts_with("f") && !after.mnemonic.starts_with("fld") && !after.mnemonic.starts_with("fild")) number = true;
            if (after.mnemonic == "pop" && after.operands.size() == 1 && is_register(after.operands[0], "ecx")) {
                if (jumped != 0 || entered.contains(after.addr)) break;   // (of a place others come to, it may be the room for a local)
                removed += 4;
                continue;
            }
            if (removed != 0) break;
            if (after.mnemonic == "add" && after.operands.size() == 2 && is_register(after.operands[0], "esp") && after.operands[1].kind == Operand::Kind::Immediate) {
                removed = after.operands[1].value;
                if (at + 2 < code.size() && code[at + 2].mnemonic.starts_with("fst")) number = true;
                break;
            }
            if (after.flow != Flow::None || after.writes.contains("esp") || after.reads.contains("esp") || after.reads.contains("ecx")) break;
        }
        if (number || removed <= 0 || removed > 256 || removed % 4 != 0) continue;
        std::int64_t pushed = 0;
        int jumps = 0;
        for (std::size_t k = i; pushed < removed && k > 0;) {
            if (entered.contains(code[k].addr) || code[k - 1].addr + code[k - 1].size != code[k].addr) {
                const std::optional<std::size_t> from = ++jumps <= 4 ? only_way_to(k) : std::nullopt;   // (all of it may be before the branch: NOTEPAD's ReverseScan)
                if (!from) break;
                k = *from;
                continue;
            }
            const Instruction& before = code[--k];
            if (before.mnemonic == "push") {
                if (k < 4 && before.operands.size() == 1 && is_register(before.operands[0], "ecx")) break;   // (`push ecx` at the start makes room for a local)
                pushed += 4;
            } else if ((before.flow != Flow::None && before.flow != Flow::CondJump) || before.writes.contains("esp")) {   // (a branch not taken changes nothing: RCP pushes the name, compares, and then the number)
                break;
            }
        }
        if (pushed == removed) out.emplace(call.addr, removed);
    }
    return out;
}

std::map<Va, Call> of_image(Image& image, const conventions::Facts& facts, const ImportBytes& imports) {
    std::map<Va, Call> out;
    for (const Va f : std::vector<Va>(image.functions())) out.merge(of_function(image, f, facts, imports));
    return out;
}

}  // namespace cb::analyze::pointer_calls
