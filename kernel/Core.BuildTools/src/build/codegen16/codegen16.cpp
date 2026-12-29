#include "build/codegen16/codegen16.hpp"

#include <algorithm>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>

#include "build/codegen16/allocate.hpp"
#include "build/codegen16/arriving.hpp"
#include "build/codegen16/early_processors.hpp"
#include "build/codegen16/floats.hpp"
#include "build/codegen16/in_order.hpp"
#include "build/codegen16/in_place.hpp"
#include "build/codegen16/longs_of_386.hpp"
#include "build/codegen16/lower.hpp"
#include "build/codegen16/originals.hpp"
#include "build/codegen16/quick.hpp"
#include "build/codegen16/ranges.hpp"
#include "build/codegen16/repeated.hpp"
#include "build/codegen16/shared_numbers.hpp"
#include "build/codegen16/shorter.hpp"
#include "build/codegen16/simplify.hpp"
#include "build/codegen16/small_steps.hpp"
#include "build/codegen16/spill.hpp"
#include "build/codegen16/tidy.hpp"
#include "build/codegen16/ungiven.hpp"
#include "build/codegen16/webs.hpp"

namespace cb::build::codegen16 {

namespace {

// How a local is used: what decides whether a register pays.
struct Use {
    int reads = 0, writes = 0;
    bool in_several_blocks = false;   // read in more than one stretch without jumps
    bool given_by_call = false;       // some value it is given comes out of a call
    bool carried = false;             // read in another such stretch than the one that gives the value
    int first_read_block = -1, last_write_block = -1;
    int first_write = -1;             // the statement
    int in_one_step = 0;              // the most reads that one statement has
    int points = 0;                   // how often what it points to is used
    int given_back = 0;               // reads that only make it the function's result
    int again = 0;                    // reads that always come after another one
    int arguments = 0;                // reads that are the whole argument of a call
    int steps = 0;                    // statements that read it
    bool in_loop = false;             // read where the code comes round again
    bool address_by_call = false;     // makes an address and is read once more in a stretch that also calls something
};

// The pointer in a local that this address is made from, with nothing but a number added.
int pointer_of(const Node& address) {
    const Node* a = &address;
    while ((a->op == Op::Add || a->op == Op::Sub) && a->b->op == Op::Constant) a = a->a;
    if ((a->op != Op::Load && a->op != Op::Update) || a->a->op != Op::LocalAddress || a->a->value != 0) return -1;
    return a->a->local;
}

void find_uses(const Node& e, int block, bool calls, std::vector<Use>& uses) {
    if (e.a && e.a->op == Op::LocalAddress && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update)) {
        Use& u = uses[static_cast<std::size_t>(e.a->local)];
        if (e.op != Op::Assign) {
            ++u.reads;
            if (u.first_read_block >= 0 && u.first_read_block != block) u.in_several_blocks = true;
            if (u.first_read_block < 0) u.first_read_block = block;
            u.carried = u.carried || u.last_write_block != block;
        }
        if (e.op != Op::Load) {
            ++u.writes;
            u.last_write_block = block;
            u.given_by_call = u.given_by_call || calls;
        }
    }
    if (e.a && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update))
        if (const int p = pointer_of(*e.a); p >= 0) ++uses[static_cast<std::size_t>(p)].points;
    for (const Node* k : {e.a, e.b, e.c})
        if (k) find_uses(*k, block, calls, uses);
    for (const Node* k : e.arguments) {
        if (k->op == Op::Load && k->a->op == Op::LocalAddress) ++uses[static_cast<std::size_t>(k->a->local)].arguments;
        find_uses(*k, block, calls, uses);
    }
}

void find_given_back(const Node& e, std::vector<Use>& uses) {
    if (e.op == Op::Load && e.a->op == Op::LocalAddress) ++uses[static_cast<std::size_t>(e.a->local)].given_back;
    if (e.op == Op::Choose) {
        find_given_back(*e.b, uses);
        find_given_back(*e.c, uses);
    }
}

void count_reads(const Node& e, std::vector<int>& reads) {
    if (e.a && e.a->op == Op::LocalAddress && (e.op == Op::Load || e.op == Op::Update)) ++reads[static_cast<std::size_t>(e.a->local)];
    for (const Node* k : {e.a, e.b, e.c})
        if (k) count_reads(*k, reads);
    for (const Node* k : e.arguments) count_reads(*k, reads);
}

// Which reads find that every way to them has read the local before: a register saves those a load.
void find_reads_again(const Function& f, std::vector<Use>& uses) {
    const std::size_t n = f.body.size();
    std::vector<std::size_t> at(static_cast<std::size_t>(f.labels), n);
    for (std::size_t s = 0; s < n; ++s)
        if (f.body[s].kind == Step::Kind::Label) at[static_cast<std::size_t>(f.body[s].label)] = s;
    std::vector<std::vector<int>> reads(n, std::vector<int>(uses.size(), 0));
    for (std::size_t s = 0; s < n; ++s)
        if (f.body[s].value) count_reads(*f.body[s].value, reads[s]);
    std::vector<std::vector<bool>> before(n + 1, std::vector<bool>(uses.size(), true));
    std::fill(before[0].begin(), before[0].end(), false);
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t s = 0; s < n; ++s) {
            const auto leads_to = [&](std::size_t to) {
                for (std::size_t l = 0; l < uses.size(); ++l)
                    if (before[to][l] && !before[s][l] && reads[s][l] == 0) {
                        before[to][l] = false;
                        changed = true;
                    }
            };
            const Step& step = f.body[s];
            if (step.kind != Step::Kind::Jump && step.kind != Step::Kind::Return && step.kind != Step::Kind::Switch) leads_to(s + 1);
            if (step.label >= 0 && step.kind != Step::Kind::Label) leads_to(at[static_cast<std::size_t>(step.label)]);
            for (const Case& c : step.cases) leads_to(at[static_cast<std::size_t>(c.label)]);
        }
    }
    for (std::size_t s = 0; s < n; ++s)
        for (std::size_t l = 0; l < uses.size(); ++l)
            if (reads[s][l] > 0) {
                uses[l].again += reads[s][l] - (before[s][l] ? 0 : 1);
                ++uses[l].steps;
            }
}

// Marks what makes an address and is read once more in a stretch that also calls something: Microsoft C has such a parameter in SI or DI, though
// nothing of it is wanted after the call. Not when the first thing done is to copy it: the copy's register serves the others then.
void find_addresses_by_calls(const Function& f, std::vector<Use>& uses) {
    struct Seen {
        int reads = 0;
        bool address = false, copied_first = false;
    };
    std::vector<Seen> seen(uses.size());
    bool calls = false;
    const auto walk = [&](const auto& self, const Node& e, bool address) -> void {
        if (e.op == Op::Load && e.a->op == Op::LocalAddress) {
            Seen& s = seen[static_cast<std::size_t>(e.a->local)];
            ++s.reads;
            s.address = s.address || address;
            return;
        }
        const bool through = e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update;
        for (const Node* k : {e.a, e.b, e.c})
            if (k) self(self, *k, address || (through && k == e.a));
        for (const Node* k : e.arguments) self(self, *k, false);
    };
    const auto end = [&] {
        for (std::size_t l = 0; l < seen.size(); ++l)
            if (calls && seen[l].reads >= 2 && seen[l].address && !seen[l].copied_first) uses[l].address_by_call = true;
        seen.assign(seen.size(), {});
        calls = false;
    };
    for (const Step& s : f.body) {
        if (s.kind == Step::Kind::Label) end();
        if (s.value) {
            const Node& e = *s.value;
            if (e.op == Op::Assign && e.b->op == Op::Load && e.b->a->op == Op::LocalAddress)
                if (Seen& first = seen[static_cast<std::size_t>(e.b->a->local)]; first.reads == 0) first.copied_first = e.a->op == Op::GlobalAddress;
            walk(walk, e, false);
            calls = calls || has_call(e);
        }
        if (s.kind != Step::Kind::Evaluate) end();
    }
    end();
}

// Marks what is read between a label and a jump back to it.
void find_loops(const Function& f, std::vector<Use>& uses) {
    const auto n = f.body.size();
    std::vector<bool> inside(n, false);
    for (std::size_t to = 0; to < n; ++to) {
        if (f.body[to].kind != Step::Kind::Label) continue;
        for (std::size_t from = n; from-- > to + 1;) {
            const Step& s = f.body[from];
            if ((s.kind != Step::Kind::Jump && s.kind != Step::Kind::Branch) || s.label != f.body[to].label) continue;
            std::fill(inside.begin() + static_cast<std::ptrdiff_t>(to), inside.begin() + static_cast<std::ptrdiff_t>(from) + 1, true);
            break;
        }
    }
    const auto mark = [&](const auto& self, const Node& e) -> void {
        if (e.op == Op::Load && e.a->op == Op::LocalAddress) uses[static_cast<std::size_t>(e.a->local)].in_loop = true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k) self(self, *k);
        for (const Node* k : e.arguments) self(self, *k);
    };
    for (std::size_t i = 0; i < n; ++i)
        if (inside[i] && f.body[i].value) mark(mark, *f.body[i].value);
}

std::vector<Use> uses_of(const Function& f) {
    std::vector<Use> uses(f.locals.size());
    int block = 0;
    for (const Step& s : f.body) {
        if (s.value) {
            std::vector<int> before(uses.size());
            for (std::size_t l = 0; l < uses.size(); ++l) before[l] = uses[l].reads;
            find_uses(*s.value, block, has_call(*s.value), uses);
            for (std::size_t l = 0; l < uses.size(); ++l) {
                uses[l].in_one_step = std::max(uses[l].in_one_step, uses[l].reads - before[l]);
                if (uses[l].first_write < 0 && uses[l].writes > 0) uses[l].first_write = static_cast<int>(&s - f.body.data());
            }
        }
        if (s.kind == Step::Kind::Return && s.value) find_given_back(*s.value, uses);
        if (s.kind != Step::Kind::Evaluate) ++block;
    }
    find_reads_again(f, uses);
    find_loops(f, uses);
    find_addresses_by_calls(f, uses);
    return uses;
}

// The locals that are called through: Microsoft C keeps such a parameter in the frame.
std::vector<bool> called_through(const Function& f) {
    std::vector<bool> called(f.locals.size(), false);
    const auto walk = [&](const auto& self, const Node& e, bool address) -> void {
        if (address && e.op == Op::LocalAddress) called[static_cast<std::size_t>(e.local)] = true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k) self(self, *k, address || (e.op == Op::Call && k == e.a));
        for (const Node* k : e.arguments) self(self, *k, false);
    };
    for (const Step& s : f.body)
        if (s.value) walk(walk, *s.value, false);
    return called;
}

struct Attempt {
    std::optional<Body> body;
    std::vector<Local> locals;   // the function's, and places for values that no register was left for
};


// `with_frame`: values may go into the frame when registers run out. `stays`: the register each parameter that arrives in one is left in.
// `by_ranges`: the registers of the locals, when they are known already (ranges.hpp).
Attempt attempt(Function& f, const std::vector<int>& wanted, const std::vector<Reg>& stays, bool with_frame, std::vector<bool> is_private, const std::vector<Use>& uses, const Kept& kept,
                const RangeRegisters* by_ranges = nullptr) {
    std::vector<bool> in_register(f.locals.size(), false);
    for (const int l : wanted) in_register[static_cast<std::size_t>(l)] = true;
    // (what arrives in a register and does not stay there goes to SI or DI, if to any)
    std::vector<RegSet> homes(f.locals.size(), kWords);
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].passed >= 0) homes[i] = stays[i] != kNoReg ? bit(stays[i]) : static_cast<RegSet>(bit(SI) | bit(DI));
    if (by_ranges)
        for (const int l : wanted) homes[static_cast<std::size_t>(l)] = by_ranges->homes[static_cast<std::size_t>(l)];
    Lowered low = lower(f, in_register, homes);
    work_in_place(low);
    if (f.processor < 1) use_early_instructions(low, f.favour_size);
    for (Virtual& v : low.virtuals) {
        if (by_ranges || v.local < 0 || !(v.allowed & (bit(SI) | bit(DI)))) continue;
        const Use& u = uses[static_cast<std::size_t>(v.local)];
        const Local& l = f.locals[static_cast<std::size_t>(v.local)];
        const bool held = static_cast<std::size_t>(v.local) < kept.crowd.size() && kept.crowd[static_cast<std::size_t>(kept.variable[static_cast<std::size_t>(v.local)])] == Crowd::Held;
        const bool with_held = static_cast<std::size_t>(v.local) < kept.with_held.size() && kept.with_held[static_cast<std::size_t>(v.local)];
        if (static_cast<std::size_t>(v.local) < kept.in_di.size() && kept.in_di[static_cast<std::size_t>(v.local)]) v.allowed &= bit(DI);
        if (u.given_by_call || held || with_held || (u.address_by_call && l.parameter && l.passed < 0)) v.allowed &= static_cast<RegSet>(bit(SI) | bit(DI));
    }
    std::vector<Local> locals = f.locals;
    constexpr int kMostInFrame = 200;
    constexpr std::size_t kRest = 12;       // (all else that is done with the code takes as long as so many rounds; measured)
    f.looked_at += low.code.size() * (kRest + 1);
    Allocated a = allocate(low, wanted, kept);
    for (int n = 0; !a.done && with_frame && !a.for_frame.empty() && n < kMostInFrame; ++n) {
        Local place;
        place.type = Type::U16;
        locals.push_back(place);
        is_private.push_back(true);
        put_in_frame(low, a.for_frame.front(), static_cast<int>(locals.size()) - 1);
        f.looked_at += low.code.size();
        a = allocate(low, wanted, kept);
    }
    if (!a.done) return {};
    // (a long that is not kept in registers has its place, though DX:AX serve every use of it, when it is used in another block or by halves)
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (const Local& l = f.locals[i]; l.size == 4 && !l.is_record && !l.arrives() && !in_register[i] && (uses[i].carried || uses[i].in_one_step >= 2)) {
            locals[i].has_place = true;
            locals[i].makes_frame = !f.favour_size || uses[i].in_one_step >= 2;
        }
    for (std::size_t i = 0; i < kept.has_place.size(); ++i)
        if (kept.has_place[i] && !in_register[i]) locals[i].has_place = true;
    Body body{std::move(low.code), low.labels, by_ranges ? by_ranges->order : std::vector<Reg>(), by_ranges ? by_ranges->at_start : RegSet{0}};
    LocalFacts facts{std::move(is_private), std::vector<bool>(locals.size(), false), {}};
    for (std::size_t i = 0; i < f.locals.size(); ++i) facts.stored_whole[i] = f.locals[i].stored_whole && !in_register[i];
    for (std::size_t i = 0; i < locals.size(); ++i) facts.place.push_back(locals[i].home >= 0 ? locals[i].home : static_cast<int>(i));
    body.in_registers.assign(locals.size(), 0);
    for (std::size_t v = 0; v < low.virtuals.size(); ++v)
        if (const int local = low.virtuals[v].local; local >= 0 && a.given[v] != kNoReg) body.in_registers[static_cast<std::size_t>(local)] |= bit(a.given[v]);
    tidy(body, facts, f.favour_size, f.processor >= 3);
    for (int round = 0; f.shortest && round < 4 && shorten(body, facts, f.processor); ++round) tidy(body, facts, f.favour_size, f.processor >= 3);
    if (f.shortest) share_numbers(body, f.processor);
    return {std::move(body), std::move(locals)};
}

// The code with its frame.
Body finished(Body body, const Function& f, const std::vector<Local>& locals) {
    finish(body, f, locals);
    return body;
}

// The bytes it takes, frame and all. (Microsoft C chooses by the code on words, before the 80386 joins any; for the shortest code the joined one counts)
std::size_t length_of(const Attempt& a, const Function& f) {
    Body body = finished(*a.body, f, a.locals);
    if (f.shortest && f.processor >= 3) join_words(body, f.favour_size);
    if (f.favour_size) count_with_loop(body);
    return encode(body.code, body.labels, f.processor).bytes.size();
}

// The longs that are read in another block than the one they are given a value in, or after a call.
void stores_whole(Function& f) {
    std::vector<bool> is_fresh(f.locals.size(), false);
    const auto look = [&](const auto& self, const Node& e) -> void {
        const bool direct = e.a && e.a->op == Op::LocalAddress && f.locals[static_cast<std::size_t>(e.a->local)].size == 4;
        const auto n = direct ? static_cast<std::size_t>(e.a->local) : 0;
        if (direct && e.op == Op::Load && !is_fresh[n]) f.locals[n].stored_whole = !f.locals[n].is_record && !f.locals[n].arrives();
        for (const Node* k : {e.a, e.b, e.c})
            if (k) self(self, *k);
        for (const Node* k : e.arguments) self(self, *k);
        if (e.op == Op::Call) is_fresh.assign(is_fresh.size(), false);
        if (direct && e.op == Op::Assign) is_fresh[n] = true;
    };
    for (const Step& s : f.body) {
        if (s.value) look(look, *s.value);
        if (s.kind != Step::Kind::Evaluate) is_fresh.assign(is_fresh.size(), false);
    }
}

// A function with loops that calls nothing: its variables have the registers Microsoft C 8 gives them. Nothing: the other way has to do.
Attempt with_ranges(Function& f, const std::vector<bool>& may, const std::vector<bool>& is_private, const std::vector<Use>& uses, const Kept& kept) {
    if (std::ranges::any_of(f.locals, [](const Local& l) { return l.passed >= 0 || l.is_given; })) return {};
    if (std::ranges::any_of(f.body, [](const Step& s) { return s.value && has_call(*s.value); })) return {};
    const std::optional<RangeRegisters> registers = registers_by_ranges(f, may);
    if (!registers) return {};
    std::vector<int> wanted;
    for (std::size_t l = 0; l < registers->homes.size(); ++l)
        if (registers->homes[l]) wanted.push_back(static_cast<int>(l));
    try {
        return attempt(f, wanted, std::vector<Reg>(f.locals.size(), kNoReg), true, is_private, uses, kept, &*registers);
    } catch (const NotYet&) {
    }
    return {};
}

// What the generator did wrong, found before it did harm.
class Fault : public std::logic_error {
public:
    using std::logic_error::logic_error;
};

void note_fault(Result& out, const std::exception& e) {
    if (dynamic_cast<const Fault*>(&e) && out.fault.empty()) out.fault = e.what();
}

MachineCode code_of(Attempt a, const Function& f) {
    // (the code in small steps is what is left then: it moves nothing)
    if (const std::optional<int> local = read_before_given(*a.body, a.locals); local && !f.in_small_steps)
        throw Fault("fault of the generator: local " + std::to_string(*local) + " is read before anything is put in it");
    Body body = finished(std::move(*a.body), f, a.locals);
    if (f.processor >= 3) join_words(body, f.favour_size);
    if (f.favour_size) count_with_loop(body);
    MachineCode made = encode(body.code, body.labels, f.processor);
    made.homes = std::move(body.homes);
    return made;
}

// Nothing in registers but what one step works with.
MachineCode code_of_small_steps(Function& f) {
    take_in_small_steps(f);
    const std::vector<bool> is_private = has_no_address(f);
    for (std::size_t i = 0; i < f.locals.size(); ++i) f.locals[i].has_address = !is_private[i];
    const std::vector<Use> uses = uses_of(f);
    const Kept kept = kept_over_calls(f);
    const std::vector<Reg> stays(f.locals.size(), kNoReg);
    Attempt made = attempt(f, {}, stays, false, is_private, uses, kept);
    if (!made.body) made = attempt(f, {}, stays, true, is_private, uses, kept);
    if (!made.body) throw NotYet("too few registers");
    return code_of(std::move(made), f);
}

// What was found out about a function on the way to its code, and the best code so far.
struct Search {
    std::vector<bool> may, is_private;
    std::vector<Use> uses;
    Kept over_calls;
    Attempt by_ranges, best;
    std::vector<Reg> stays;     // where a parameter that arrives in a register is left
    std::vector<int> wanted;    // the locals in registers
    bool with_frame = false;
    std::size_t length = 0;     // of `best`
};

// Gives registers to the locals that gain by it. The code itself, when there was nothing to choose.
std::optional<MachineCode> choose_registers(Function& f, Search& search) {
    take_changes_apart(f);
    const ArrivingUses arriving = uses_of_arriving(f);
    simplify(f);
    if (f.processor >= 3) store_what_changes(f);
    put_in_order(f);
    share_repeated(f);
    if (f.processor >= 3 && !f.favour_size) find_late_divisors(f);
    copy_for_loops(f);
    auto& [may, is_private, uses, over_calls, by_ranges, best, stays, wanted, with_frame, best_length] = search;
    may = can_be_in_register(f);
    is_private = has_no_address(f);
    for (std::size_t i = 0; i < f.locals.size(); ++i) f.locals[i].has_address = !is_private[i];
    if (lends_a_variable(f)) stores_whole(f);
    uses = uses_of(f);
    over_calls = kept_over_calls(f);
    by_ranges = with_ranges(f, may, is_private, uses, over_calls);
    if (by_ranges.body && !f.shortest) return code_of(std::move(by_ranges), f);
    std::vector<bool> refused(f.locals.size(), false);
    stays.assign(f.locals.size(), kNoReg);
    for (std::size_t i = 0; i < f.locals.size(); ++i)
        if (f.locals[i].shared != Local::Shared::No) wanted.push_back(static_cast<int>(i));
    best = attempt(f, wanted, stays, false, is_private, uses, over_calls);
    while (!best.body && !wanted.empty()) {
        wanted.pop_back();
        best = attempt(f, wanted, stays, false, is_private, uses, over_calls);
    }
    with_frame = !best.body;
    if (with_frame) best = attempt(f, wanted, stays, true, is_private, uses, over_calls);
    if (!best.body && by_ranges.body) return code_of(std::move(by_ranges), f);
    if (!best.body) throw NotYet("too few registers");
    std::optional<std::size_t> known_length;   // (worked out only when something is compared with it)
    const auto length = [&] {
        if (!known_length) known_length = length_of(best, f);
        return *known_length;
    };
    // what arrives in a register stays there when nothing else needs that one
    const std::vector<bool> called = called_through(f);
    for (std::size_t i = 0; i < f.locals.size(); ++i) {
        // (with /Gw Microsoft C puts the bytes into the frame)
        if (f.locals[i].passed < 0 || !may[i] || called[i] || (f.keeps_frame && f.locals[i].size == 1)) continue;
        wanted.push_back(static_cast<int>(i));
        const auto own = static_cast<Reg>(f.locals[i].passed);
        bool found = false;
        // (a word that comes in AX is copied to DX, or to BX when DX is another one's, or waits in CX, AX being where results are worked out;
        // one that is given back stays, and so does one only compared with a number ahead of a call)
        const Arriving& use = arriving.of[i];
        const bool of_two = std::any_of(f.locals.begin(), f.locals.end(), [](const Local& l) { return l.passed == DX; });
        if (f.locals[i].size == 1 && own == AX && !of_two && use.beside_byte) {   // (a byte compared with one in memory: from the frame)
            wanted.pop_back();
            continue;
        }
        const bool ahead_of_call = use.with_number && arriving.calls && !arriving.in_cx();
        const bool copied = own == AX && f.locals[i].size == 2 && (!use.is_returned || use.meets_byte) && !ahead_of_call;
        const Reg first = !copied ? own : of_two ? BX : arriving.in_cx() ? CX : DX;
        const bool must = copied && !of_two && (use.with_number || (f.keeps_frame && use.has_bytes_read));
        for (const Reg r : {first, CX}) {
            if (r == CX && r != first && (own != AX || (copied && found))) break;
            const Reg before = stays[i];
            stays[i] = r;
            Attempt now;
            std::size_t with = 0;
            try {
                now = attempt(f, wanted, stays, false, is_private, uses, over_calls);
                if (now.body) with = length_of(now, f);
            } catch (const NotYet&) {   // (something needs it in another register)
            }
            if (now.body && (with <= length() || (must && r == first))) {
                best = std::move(now);
                known_length = with;
                found = true;
            } else stays[i] = before;
        }
        if (!found) wanted.pop_back();
    }
    for (;;) {
        // the local that would gain most
        const std::vector<int> left = uses_in_memory(*best.body, best.locals.size());
        int next = -1, gain = 0;
        for (std::size_t i = 0; i < f.locals.size(); ++i) {
            if (!may[i] || refused[i] || std::find(wanted.begin(), wanted.end(), static_cast<int>(i)) != wanted.end()) continue;
            if (f.locals[i].stays || over_calls.crowded_out[static_cast<std::size_t>(over_calls.variable[i])]) continue;
            int g = left[i];
            const Use& u = uses[i];
            const bool is_own = !f.locals[i].arrives() || over_calls.is_replaced[i];
            const bool far = f.locals[i].type == Type::Far;
            // (a parameter that is only read, in several stretches: measured, see kept.cpp)
            const Spread spread = f.locals[i].parameter && f.locals[i].passed < 0 && u.writes == 0 && f.locals[i].size == 2 ? over_calls.spread[i] : Spread::No;
            if (spread == Spread::Costs) continue;
            const Crowd crowd = over_calls.crowd[static_cast<std::size_t>(over_calls.variable[i])];
            if (crowd == Crowd::Full) continue;
            if (crowd == Crowd::Room || crowd == Crowd::Held) {   // (the last one in the frame first)
                if (next >= 0 && f.locals[static_cast<std::size_t>(next)].parameter && f.locals[static_cast<std::size_t>(next)].offset > f.locals[i].offset) continue;
                // (of two that the function gives a value itself, the one that gets it later)
                if (next >= 0 && !f.locals[i].parameter && !f.locals[static_cast<std::size_t>(next)].parameter && uses[static_cast<std::size_t>(next)].first_write > u.first_write) continue;
                gain = std::max(gain, 2);
                next = static_cast<int>(i);
                continue;
            }
            // (pushed more than once for one call, and another one with it: from the frame each time)
            if (f.locals[i].parameter && f.locals[i].passed < 0 && u.writes == 0 && u.steps == 1 && u.arguments == u.reads && !u.in_loop && over_calls.beside[i] > 0) continue;
            const bool kept_result = u.given_by_call && !f.locals[i].parameter && u.points > 0;   // (what a call gave, used later)
            if (far && u.points < 2 && g < 4 && !kept_result) continue;
            if (spread == Spread::Pays || (u.address_by_call && f.locals[i].parameter && f.locals[i].size == 2)) {
                g = std::max(g, 2);
                if (g > gain) {
                    gain = g;
                    next = static_cast<int>(i);
                }
                continue;
            }
            if (f.locals[i].parameter && u.writes == 0 && u.points == 0 && u.again == 0 && g < 4) continue;
            if (f.locals[i].parameter && f.locals[i].size == 1) continue;   // (a byte that is passed stays where it is)
            if (f.locals[i].parameter && u.writes == 0 && u.reads == 1 && !u.in_loop && g < 4) continue;   // (loaded where it is used)
            if (far) g = std::max(g, 2);
            if (g < 2 && is_own && u.reads >= 2 && (!u.given_by_call || u.in_several_blocks)) g = 2;
            if (g < 2 && (u.points > 0 || u.in_several_blocks || (is_own && f.locals[i].size == 2 && (u.given_by_call || u.carried) && u.writes >= 2))) g = 2;
            if (f.locals[i].is_given && u.writes > 0) g = std::max(g, 2);
            if (over_calls.held_result[static_cast<std::size_t>(over_calls.variable[i])]) g = std::max(g, 2);
            if (g >= 2 && g > gain) {
                gain = g;
                next = static_cast<int>(i);
            }
        }
        if (next < 0) break;
        wanted.push_back(next);
        Attempt now;
        try {
            now = attempt(f, wanted, stays, with_frame, is_private, uses, over_calls);
        } catch (const NotYet&) {
            if (std::all_of(stays.begin(), stays.end(), [](Reg r) { return r == kNoReg; })) throw;   // (else a parameter's register is in the way)
        }
        // (as short as without it is good enough; in a loop it may take more, and so may a far pointer)
        const Use& u = uses[static_cast<std::size_t>(next)];
        const Local& l = f.locals[static_cast<std::size_t>(next)];
        const bool only_read = u.writes == 0 && (u.again >= 1 || u.address_by_call);
        const bool kept = (!l.parameter || over_calls.is_replaced[static_cast<std::size_t>(next)]) && ((l.is_given && u.writes > 0) || (u.in_several_blocks && u.again >= 1) || (!l.is_given && (u.given_by_call || (u.carried && l.size == 2)) && u.writes >= 2));
        const bool spread = l.parameter && l.passed < 0 && u.writes == 0 && l.size == 2 && over_calls.spread[static_cast<std::size_t>(next)] == Spread::Pays;
        const Crowd crowd = over_calls.crowd[static_cast<std::size_t>(over_calls.variable[static_cast<std::size_t>(next)])];
        const bool of_loop = l.home >= 0 && f.locals[static_cast<std::size_t>(l.home)].stays;
        const bool room = of_loop || over_calls.held_result[static_cast<std::size_t>(over_calls.variable[static_cast<std::size_t>(next)])] || crowd == Crowd::Room || crowd == Crowd::Held;
        std::optional<std::size_t> with;
        bool pays = gain >= 4 || only_read || kept || spread || room || f.locals[static_cast<std::size_t>(next)].type == Type::Far;
        if (now.body && !pays) {
            with = length_of(now, f);
            pays = *with <= length();
        }
        if (now.body && pays) {
            best = std::move(now);
            known_length = with;
        } else {
            wanted.pop_back();
            refused[static_cast<std::size_t>(next)] = true;
        }
    }
    best_length = length();
    return std::nullopt;
}

// Shorter is all that counts: any other local in a register, as long as one helps.
void try_every_local(Function& f, Search& search) {
    auto& [may, is_private, uses, over_calls, by_ranges, best, stays, wanted, with_frame, length] = search;
    constexpr std::size_t kEffort = 60'000;   // (instructions looked at again)
    std::size_t effort = 0;
    for (bool better = true; better;) {
        better = false;
        const std::vector<int> left = uses_in_memory(*best.body, best.locals.size());
        std::vector<std::size_t> order;
        for (std::size_t i = 0; i < f.locals.size(); ++i) order.push_back(i);
        std::ranges::stable_sort(order, [&](std::size_t a, std::size_t b) { return left[a] > left[b]; });
        for (const std::size_t i : order) {
            effort += best.body->code.size();
            if (effort > kEffort) break;
            if (!may[i] || f.locals[i].stays || (f.locals[i].passed >= 0 && stays[i] == kNoReg)) continue;
            std::vector<int> other = wanted;
            if (const auto at = std::ranges::find(other, static_cast<int>(i)); at == other.end()) other.push_back(static_cast<int>(i));
            else if (f.locals[i].shared == Local::Shared::No && f.locals[i].passed < 0) other.erase(at);
            else continue;
            try {
                Attempt now = attempt(f, other, stays, with_frame, is_private, uses, over_calls);
                const std::size_t with = now.body ? length_of(now, f) : length;
                if (with >= length) continue;
                best = std::move(now);
                length = with;
                wanted = std::move(other);
                better = true;
            } catch (const NotYet&) {   // (something needs it in another register)
            }
        }
    }
}

MachineCode code_of(const Search& search, const Function& f) {
    const bool by_ranges = search.by_ranges.body && length_of(search.by_ranges, f) < search.length;
    return code_of(by_ranges ? search.by_ranges : search.best, f);
}

MachineCode make_code(Function& f) {
    if (f.in_small_steps) return code_of_small_steps(f);
    Search search;
    if (std::optional<MachineCode> made = choose_registers(f, search)) return *std::move(made);
    return code_of(search, f);
}

// The shortest code for a function whose C is not the original's own (Function::shortest).
Result shortest(const Function& function) {
    Result best;
    // the function the best code is made of, and how its registers were chosen (when there was a choice)
    struct Chosen {
        Function function;
        Search search;
        bool had_choice = false;
    };
    std::optional<Chosen> chosen;
    constexpr std::size_t kMostLookedAt = 20'000'000;   // (a function of thousands of statements is not made in every way: some 5 seconds)
    std::size_t looked_at = 0;
    std::uint32_t chains = 0;
    int chains_found = 0;
    bool has_stepped = false;
    const auto is_shorter = [&](const MachineCode& made) { return !best.made || made.bytes.size() < best.code.bytes.size(); };
    const auto attempt_with = [&](bool further, bool originals, bool every_local, bool steps_pointers = true) {
        if (best.made && looked_at > kMostLookedAt) return false;
        Chosen now{copy_of(function), {}};
        Function& f = now.function;
        f.chains = chains;
        f.steps_pointers = steps_pointers;
        f.shortest = further;
        f.uses_originals = originals;
        try {
            std::optional<MachineCode> made = choose_registers(f, now.search);
            now.had_choice = !made;
            if (!made && every_local) try_every_local(f, now.search);
            if (!made) made = code_of(now.search, f);
            looked_at += f.looked_at;
            chains_found = f.chains_found;
            has_stepped = has_stepped || f.has_stepped;
            if (!is_shorter(*made)) return false;
            best = {true, *std::move(made), {}, std::move(best.fault)};
            chosen = std::move(now);
            return true;
        } catch (const std::exception& e) {
            note_fault(best, e);
            if (!best.made) best.why = e.what();
            return false;
        }
    };
    attempt_with(true, false, false);
    // all chains of tests as switches or none, then each the other way
    chains = ~0U;
    if (!attempt_with(true, false, false)) chains = 0;
    constexpr int kMostAlone = 12;
    const int alone = chains_found > 1 ? std::min(chains_found, kMostAlone) : 0;
    for (int n = 0; n < alone; ++n) {
        chains ^= 1U << n;
        if (!attempt_with(true, false, false)) chains ^= 1U << n;
    }
    // (where no variable is a copy of what only this looks at, the code would be the same)
    bool originals = false;
    if (chosen && !chosen->function.originals_differ) looked_at += chosen->function.looked_at;
    else originals = attempt_with(true, true, false);
    if (best.made) {
        // on from where the best one was left
        if (chosen->had_choice && looked_at <= kMostLookedAt) {
            Function& f = chosen->function;
            try {
                try_every_local(f, chosen->search);
                MachineCode made = code_of(chosen->search, f);
                looked_at += f.looked_at;
                if (is_shorter(made)) best.code = std::move(made);
            } catch (const std::exception& e) {   // (what there is stays)
                note_fault(best, e);
            }
        }
        if (has_stepped) attempt_with(true, originals, true, false);   // (an index may do with less)
    }
    else attempt_with(false, false, false);
    return best;
}

}  // namespace

namespace {
Result made_of(Function& function) {
    take_floats_apart(function);
    if (function.quick) {
        try {
            return {true, quick_code(function), {}};
        } catch (const std::exception& e) {
            return {false, {}, e.what()};
        }
    }
    Function f = copy_of(function);
    Result plain;
    if (function.shortest && !function.in_small_steps) {
        Result made = shortest(function);
        if (made.made) return made;
        plain.fault = std::move(made.fault);
    } else {
        try {
            return {true, make_code(function), {}};
        } catch (const std::exception& e) {
            if (function.in_small_steps) return {false, {}, e.what()};
            note_fault(plain, e);
        }
    }
    try {
        f.in_small_steps = true;
        f.shortest = false;
        plain.code = make_code(f);
        plain.made = true;
    } catch (const std::exception& e) {
        plain.why = e.what();
    }
    return plain;
}
}  // namespace

Result generate(Function& function) {
    for (std::size_t i = 0; i < function.locals.size(); ++i) function.locals[i].variable = static_cast<int>(i);
    note_ungiven(function);
    Result out = made_of(function);
    std::vector<MachineCode::Line>& lines = out.code.lines;
    // (the way in has the function's line)
    if (out.made && function.line != 0 && (lines.empty() || lines.front().at != 0)) {
        if (!lines.empty() && lines.front().line == function.line) lines.front().at = 0;
        else lines.insert(lines.begin(), {0, function.line});
    }
    return out;
}

}  // namespace cb::build::codegen16
