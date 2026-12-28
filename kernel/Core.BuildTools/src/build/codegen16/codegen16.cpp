#include "build/codegen16/codegen16.hpp"

#include <algorithm>
#include <exception>
#include <optional>

#include "build/codegen16/allocate.hpp"
#include "build/codegen16/lower.hpp"
#include "build/codegen16/simplify.hpp"
#include "build/codegen16/spill.hpp"
#include "build/codegen16/tidy.hpp"

namespace cb::build::codegen16 {

namespace {

// How a local is used: what decides whether a register pays.
struct Use {
    int reads = 0, writes = 0;
    bool in_several_blocks = false;   // read in more than one stretch without jumps
    bool given_by_call = false;       // some value it is given comes out of a call
    int first_read_block = -1;
    int points = 0;                   // how often what it points to is used
    int given_back = 0;               // reads that only make it the function's result
    int again = 0;                    // reads that always come after another one
    bool in_loop = false;             // read where the code comes round again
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
        }
        if (e.op != Op::Load) {
            ++u.writes;
            u.given_by_call = u.given_by_call || calls;
        }
    }
    if (e.a && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update))
        if (const int p = pointer_of(*e.a); p >= 0) ++uses[static_cast<std::size_t>(p)].points;
    for (const Node* k : {e.a, e.b, e.c})
        if (k) find_uses(*k, block, calls, uses);
    for (const Node* k : e.arguments) find_uses(*k, block, calls, uses);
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
            if (reads[s][l] > 0) uses[l].again += reads[s][l] - (before[s][l] ? 0 : 1);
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
        if (s.value) find_uses(*s.value, block, has_call(*s.value), uses);
        if (s.kind == Step::Kind::Return && s.value) find_given_back(*s.value, uses);
        if (s.kind != Step::Kind::Evaluate) ++block;
    }
    find_reads_again(f, uses);
    find_loops(f, uses);
    return uses;
}

struct Attempt {
    std::optional<Body> body;
    std::vector<Local> locals;   // the function's, and places for values that no register was left for
};

// `with_frame`: values may go into the frame when registers run out.
Attempt attempt(const Function& f, const std::vector<int>& wanted, bool with_frame, std::vector<bool> is_private, const std::vector<Use>& uses) {
    std::vector<bool> in_register(f.locals.size(), false);
    for (const int l : wanted) in_register[static_cast<std::size_t>(l)] = true;
    Lowered low = lower(f, in_register);
    for (Virtual& v : low.virtuals)
        if (v.local >= 0 && uses[static_cast<std::size_t>(v.local)].given_by_call && (v.allowed & (bit(SI) | bit(DI)))) v.allowed &= static_cast<RegSet>(bit(SI) | bit(DI));
    std::vector<Local> locals = f.locals;
    constexpr int kMostInFrame = 200;
    Allocated a = allocate(low, wanted);
    for (int n = 0; !a.done && with_frame && !a.for_frame.empty() && n < kMostInFrame; ++n) {
        Local place;
        place.type = Type::U16;
        locals.push_back(place);
        is_private.push_back(true);
        put_in_frame(low, a.for_frame.front(), static_cast<int>(locals.size()) - 1);
        a = allocate(low, wanted);
    }
    if (!a.done) return {};
    Body body{std::move(low.code), low.labels};
    tidy(body, is_private, f.favour_size);
    return {std::move(body), std::move(locals)};
}

// The bytes it takes, frame and all.
std::size_t length_of(const Attempt& a, const Function& f) {
    Body whole = *a.body;
    finish(whole, f, a.locals);
    return encode(whole.code, whole.labels, f.processor).bytes.size();
}

MachineCode make_code(Function& f) {
    simplify(f);
    const std::vector<bool> may = can_be_in_register(f);
    const std::vector<bool> is_private = has_no_address(f);
    const std::vector<Use> uses = uses_of(f);
    std::vector<bool> refused(f.locals.size(), false);
    std::vector<int> wanted;
    Attempt best = attempt(f, wanted, false, is_private, uses);
    const bool with_frame = !best.body;
    if (with_frame) best = attempt(f, wanted, true, is_private, uses);
    if (!best.body) throw NotYet("too few registers");
    std::size_t length = length_of(best, f);
    for (;;) {
        // the local that would gain most
        const std::vector<int> left = uses_in_memory(*best.body, best.locals.size());
        int next = -1, gain = 0;
        for (std::size_t i = 0; i < f.locals.size(); ++i) {
            if (!may[i] || refused[i] || std::find(wanted.begin(), wanted.end(), static_cast<int>(i)) != wanted.end()) continue;
            int g = left[i];
            const Use& u = uses[i];
            const bool far = f.locals[i].type == Type::Far;
            const bool kept_result = u.given_by_call && !f.locals[i].parameter && u.points > 0;   // (what a call gave, used later)
            if (far && u.points < 2 && g < 4 && !kept_result) continue;
            if (f.locals[i].parameter && u.writes == 0 && u.points == 0 && u.again == 0 && g < 4) continue;
            if (f.locals[i].parameter && f.locals[i].size == 1) continue;   // (a byte that is passed stays where it is)
            if (f.locals[i].parameter && u.writes == 0 && u.reads == 1 && !u.in_loop && g < 4) continue;   // (loaded where it is used)
            if (far) g = std::max(g, 2);
            if (g < 2 && !f.locals[i].arrives() && u.reads >= 2 && (!u.given_by_call || u.in_several_blocks)) g = 2;
            if (g < 2 && (u.points > 0 || u.in_several_blocks)) g = 2;
            if (f.locals[i].is_given && u.writes > 0) g = std::max(g, 2);
            if (g >= 2 && g > gain) {
                gain = g;
                next = static_cast<int>(i);
            }
        }
        if (next < 0) break;
        wanted.push_back(next);
        Attempt now = attempt(f, wanted, with_frame, is_private, uses);
        const std::size_t with = now.body ? length_of(now, f) : 0;
        // (as short as without it is good enough; in a loop it may take more, and so may a far pointer)
        const Use& u = uses[static_cast<std::size_t>(next)];
        const Local& l = f.locals[static_cast<std::size_t>(next)];
        const bool only_read = u.writes == 0 && u.again >= 1;
        const bool stays = !l.parameter && ((l.is_given && u.writes > 0) || (u.in_several_blocks && u.again >= 1));
        const bool pays = now.body && (with <= length || gain >= 4 || only_read || stays || f.locals[static_cast<std::size_t>(next)].type == Type::Far);
        if (pays) {
            best = std::move(now);
            length = with;
        } else {
            wanted.pop_back();
            refused[static_cast<std::size_t>(next)] = true;
        }
    }
    finish(*best.body, f, best.locals);
    return encode(best.body->code, best.body->labels, f.processor);
}

}  // namespace

Result generate(Function& function) {
    try {
        return {true, make_code(function), {}};
    } catch (const std::exception& e) {
        return {false, {}, e.what()};
    }
}

}  // namespace cb::build::codegen16
