#include "build/codegen32/whole_loops.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "build/codegen32/whole_trees.hpp"

namespace cb::build::codegen32::whole {

namespace {

using Kind = Step::Kind;

bool is_within(const Node& n, Op op) {
    bool is = n.op == op;
    each_below(n, [&](const Node& x) { is = is || is_within(x, op); });
    return is;
}
class Turner {
public:
    explicit Turner(Function& f) : f_(f), simple_(f) {}

    void run() {
        for (std::size_t i = 0; i + 1 < f_.body.size(); ++i)
            if (f_.body[i].kind == Kind::Label && f_.body[i + 1].kind == Kind::Branch && !is_within(*f_.body[i + 1].value, Op::InPlace))
                if (const std::size_t back = way_back(i); back != 0) turn(i, back);
    }

private:
    // The jump back to the loop that begins at `top`, when the test there leads behind it; 0: there is none.
    std::size_t way_back(std::size_t top) const {
        const std::vector<Step>& body = f_.body;
        int parts = 0;
        for (std::size_t at = top + 2; at + 1 < body.size(); ++at) {
            switch (body[at].kind) {
            case Kind::Filter: case Kind::Finally: case Kind::Cleanup: case Kind::Catch: ++parts; break;
            case Kind::FilterEnd: case Kind::EndFinally: case Kind::EndCleanup: case Kind::EndCatch:
                if (--parts < 0) return 0;      // (the test would come into another part of the function)
                break;
            case Kind::Jump:
                if (parts == 0 && body[at].label == body[top].label && stands_at(f_, at + 1, body[top + 1].label)) return at;
                break;
            default: break;
            }
        }
        return 0;
    }
    static Step step(Kind kind, int label) {
        Step s;
        s.kind = kind;
        s.label = label;
        return s;
    }
    void turn(std::size_t top, std::size_t back) {
        std::vector<Step>& body = f_.body;
        const Step label = body[top];
        // (of `a && b` only a is asked again at the end)
        std::vector<Step> tests{body[top + 1]};
        while (tests[0].value->op == (tests[0].when ? Op::OrOr : Op::AndAnd)) {
            Step later = tests[0];
            later.value = tests[0].value->b;
            tests[0].value = tests[0].value->a;
            tests.insert(tests.begin() + 1, later);
        }
        const std::optional<std::int64_t> known = Known(f_, simple_, top).value_of(*tests[0].value);
        const bool holds = known && (*known != 0) != tests[0].when, jumps = !holds && f_.favour_size;

        std::vector<Step> now;
        Step again = tests[0];
        again.label = f_.labels++;
        again.when = !again.when;
        if (jumps) now.push_back(step(Kind::Jump, label.label));
        else if (!holds) {
            now.push_back(tests[0]);
            again.value = copy(f_, again.value);
        }
        now.push_back(step(Kind::Label, again.label));
        now.insert(now.end(), tests.begin() + 1, tests.end());
        now.insert(now.end(), body.begin() + static_cast<std::ptrdiff_t>(top) + 2, body.begin() + static_cast<std::ptrdiff_t>(back));
        if (jumps || uses_of(f_, label.label) > 1) now.push_back(label);
        now.push_back(again);

        const auto from = body.erase(body.begin() + static_cast<std::ptrdiff_t>(top), body.begin() + static_cast<std::ptrdiff_t>(back) + 1);
        body.insert(from, now.begin(), now.end());
    }

    Function& f_;
    const Simple simple_;
};

struct Loop {
    std::size_t begin = 0, end = 0;      // its label, and what leads back to it
};
// The shortest loop whose label is not in `done`.
std::optional<Loop> shortest(const Function& f, const std::set<int>& done) {
    std::map<int, std::size_t> labels;
    std::map<int, Loop> loops;
    for (std::size_t at = 0; at < f.body.size(); ++at) {
        const Step& s = f.body[at];
        if (s.kind == Kind::Label) labels[s.label] = at;
        if (s.kind != Kind::Jump && s.kind != Kind::Branch) continue;
        const auto to = labels.find(s.label);
        if (to != labels.end() && !done.contains(s.label)) loops[s.label] = {to->second, at};
    }
    std::optional<Loop> best;
    for (const auto& [label, loop] : loops)
        if (!best || loop.end - loop.begin < best->end - best->begin) best = loop;
    return best;
}
std::set<int> labels_in(const Function& f, const Loop& loop) {
    std::set<int> inside;
    for (std::size_t at = loop.begin; at <= loop.end; ++at)
        if (f.body[at].kind == Kind::Label) inside.insert(f.body[at].label);
    return inside;
}
// Whether it is come to at its beginning only, or by the jump in front of that, and nothing in it can go on elsewhere by an exception.
bool has_one_way_in(const Function& f, const Loop& loop) {
    const std::set<int> inside = labels_in(f, loop);
    for (std::size_t at = 0; at < f.body.size(); ++at) {
        const Step& s = f.body[at];
        if (at >= loop.begin && at <= loop.end) {
            if (s.kind != Kind::Evaluate && s.kind != Kind::Label && s.kind != Kind::Jump && s.kind != Kind::Branch && s.kind != Kind::Switch && s.kind != Kind::Return) return false;
            continue;
        }
        if (std::ranges::any_of(s.cases, [&](const Case& c) { return inside.contains(c.label); })) return false;
        const bool leads = s.kind == Kind::Jump || s.kind == Kind::Branch || s.kind == Kind::Switch || s.kind == Kind::EndCatch;
        if (leads && inside.contains(s.label) && !(s.kind == Kind::Jump && at + 1 == loop.begin)) return false;
    }
    return true;
}
// The step in front of which stands what is done once: the loop's label, or the jump to its test.
std::size_t way_in(const Function& f, const Loop& loop) {
    return loop.begin > 0 && f.body[loop.begin - 1].kind == Kind::Jump && labels_in(f, loop).contains(f.body[loop.begin - 1].label) ? loop.begin - 1 : loop.begin;
}

class Stepper {
public:
    explicit Stepper(Function& f) : f_(f) {}

    bool run() {
        // the innermost loops first: what is worked out in front of one is in the next one
        bool any = false;
        for (std::set<int> done;;) {
            const std::optional<Loop> loop = shortest(f_, done);
            if (!loop) return any;
            done.insert(f_.body[loop->begin].label);
            if (has_one_way_in(f_, *loop) && step(*loop)) any = true;
        }
    }

private:
    struct Use {
        Node** at;
        Sum sum;
    };
    static constexpr std::size_t kMost = 4;  // addresses for each loop: there are six registers

    // What the loop does to its variables: 0 of one that it does not name; nothing when it is changed otherwise than by a number.
    void find_changes(const Loop& loop, const Simple& simple) {
        others_.clear();
        for (std::size_t at = loop.begin; at <= loop.end; ++at)
            if (const Node* n = f_.body[at].value; n != nullptr && !(f_.body[at].kind == Kind::Evaluate && change_of(*n, simple))) find_others(*n, simple);
    }
    void find_others(const Node& n, const Simple& simple) {
        if ((n.op == Op::Assign || n.op == Op::Update) && simple.of(n) >= 0) others_.insert(simple.of(n));
        each_below(n, [&](const Node& x) { find_others(x, simple); });
    }
    bool add_up(const Node& n, std::uint32_t times, const Simple& simple, Sum& sum) const {
        if (n.type != Type::I32 && n.type != Type::U32) return false;
        const auto number_of = [](const Node* x) { return x->op == Op::Constant && is_small(x->type) ? std::optional(static_cast<std::uint32_t>(as(x->type, x->value))) : std::nullopt; };
        switch (n.op) {
        case Op::Constant: sum.number += times * static_cast<std::uint32_t>(n.value); return true;
        case Op::GlobalAddress: case Op::LocalAddress:
            if (sum.name != nullptr || times != 1) return false;
            sum.name = &n;
            sum.number += static_cast<std::uint32_t>(n.value);
            return true;
        case Op::Load: {
            const int local = simple.of(n);
            if (local < 0 || others_.contains(local)) return false;
            if ((sum.variables[local] += times) == 0) sum.variables.erase(local);
            return true;
        }
        case Op::Cast: return add_up(*n.a, times, simple, sum);
        case Op::Add: return add_up(*n.a, times, simple, sum) && add_up(*n.b, times, simple, sum);
        case Op::Sub: return add_up(*n.a, times, simple, sum) && add_up(*n.b, 0u - times, simple, sum);
        case Op::Mul:
            if (const auto by = number_of(n.b)) return add_up(*n.a, times * *by, simple, sum);
            if (const auto by = number_of(n.a)) return add_up(*n.b, times * *by, simple, sum);
            return false;
        case Op::Shl:
            if (const auto by = number_of(n.b); by && *by < 32) return add_up(*n.a, times << *by, simple, sum);
            return false;
        default: return false;
        }
    }
    void find_uses(Node*& n, bool is_address, const Simple& simple, std::vector<Use>& uses) const {
        if (n->op == Op::Add || n->op == Op::Sub) {
            Sum sum;
            if (add_up(*n, 1, simple, sum) && (is_address || sum.name != nullptr) && !sum.variables.empty()) {
                if (!sum.is_operand()) uses.push_back({&n, sum});
                return;
            }
        }
        const bool of_place = n->op == Op::Load || n->op == Op::Assign || n->op == Op::Update || n->op == Op::BitField || n->op == Op::Fill || n->op == Op::Move
                              || n->op == Op::Length || n->op == Op::CompareStrings || n->op == Op::CompareBytes;
        for (Node** x : {&n->a, &n->b, &n->c})
            if (*x != nullptr) find_uses(*x, (of_place && x == &n->a) || ((n->op == Op::Move || n->op == Op::CompareStrings || n->op == Op::CompareBytes) && x == &n->b), simple, uses);
        for (Node*& x : n->arguments) find_uses(x, false, simple, uses);
    }

    bool step(const Loop& loop) {
        const Simple simple(f_);
        find_changes(loop, simple);
        std::vector<Use> uses;
        for (std::size_t at = loop.begin; at <= loop.end; ++at)
            if (f_.body[at].value != nullptr) find_uses(f_.body[at].value, false, simple, uses);
        std::vector<std::vector<Use>> groups;
        for (const Use& u : uses) {
            const auto g = std::ranges::find_if(groups, [&](const std::vector<Use>& all) { return all[0].sum.goes_with(u.sum); });
            if (g == groups.end()) groups.push_back({u});
            else g->push_back(u);
        }
        // (what one address costs in front of the loop and at its step is won back by the second)
        if (f_.favour_size) std::erase_if(groups, [](const std::vector<Use>& g) { return g.size() < 2; });
        std::ranges::stable_sort(groups, [](const auto& a, const auto& b) { return a.size() > b.size(); });
        if (groups.size() > kMost) groups.resize(kMost);
        if (groups.empty()) return false;

        const std::size_t before = way_in(f_, loop);
        const Known known(f_, simple, before);
        std::vector<Step> first, body(f_.body.begin() + static_cast<std::ptrdiff_t>(before), f_.body.begin() + static_cast<std::ptrdiff_t>(loop.end) + 1);
        std::vector<int> kept;
        for (const std::vector<Use>& g : groups) {
            kept.push_back(static_cast<int>(f_.locals.size()));
            f_.locals.push_back({});
            first.push_back(evaluate(f_.make(Op::Assign, Type::U32, place_of(f_, kept.back()), tree_of(f_, g[0].sum, known))));
            for (const Use& u : g) {
                const Type type = (*u.at)->type;
                Node* now = f_.make(Op::Load, type, place_of(f_, kept.back()));
                const std::uint32_t further = u.sum.number - g[0].sum.number;
                // (`body` has the same trees)
                *u.at = further == 0 ? now : f_.make(Op::Add, type, now, f_.constant(type, static_cast<std::int32_t>(further)));
            }
        }
        // (a use may be a statement's whole value)
        for (std::size_t k = 0; k < body.size(); ++k) body[k].value = f_.body[before + k].value;
        for (const Step& s : body) {
            first.push_back(s);
            if (s.kind != Kind::Evaluate) continue;
            const auto change = change_of(*s.value, simple);
            if (!change) continue;
            for (std::size_t g = 0; g < groups.size(); ++g) {
                const auto times = groups[g][0].sum.variables.find(change->local);
                if (times == groups[g][0].sum.variables.end()) continue;
                first.push_back(evaluate(add_to(f_, kept[g], f_.constant(Type::U32, static_cast<std::int32_t>(times->second * change->by)))));
            }
        }
        const auto from = f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(before), f_.body.begin() + static_cast<std::ptrdiff_t>(loop.end) + 1);
        f_.body.insert(from, first.begin(), first.end());
        return true;
    }
    Function& f_;
    std::set<int> others_;      // the variables that the loop changes otherwise than by adding a number
};

const Node& without_casts(const Node& n) {
    const Node* x = &n;
    while (x->op == Op::Cast && is_float(x->type) && is_float(x->a->type)) x = x->a;
    return *x;
}

class Keeper {
public:
    explicit Keeper(const Function& f) : f_(f), simple_(f) {
        for (std::size_t at = 0; at < f.body.size(); ++at)
            if (f.body[at].kind == Kind::Label) labels_[f.body[at].label] = at;
    }

    std::vector<KeptFloats> run() {
        std::vector<KeptFloats> all;
        std::vector<Loop> seen;
        for (std::set<int> done;;) {
            const std::optional<Loop> loop = shortest(f_, done);
            if (!loop) return all;
            done.insert(f_.body[loop->begin].label);
            const bool is_innermost = std::ranges::none_of(seen, [&](const Loop& l) { return l.begin <= loop->end && loop->begin <= l.end; });
            seen.push_back(*loop);
            if (is_innermost && has_one_way_in(f_, *loop) && leads_out_simply(*loop)) add(*loop, all);
        }
    }

private:
    static constexpr int kMost = 7;      // values on the coprocessor's stack: one place is left free

    bool leads_out_simply(const Loop& loop) const {
        const std::set<int> inside = labels_in(f_, loop);
        for (std::size_t at = loop.begin; at <= loop.end; ++at) {
            const Step& s = f_.body[at];
            if (s.kind == Kind::Switch && ((s.label >= 0 && !inside.contains(s.label)) || !std::ranges::all_of(s.cases, [&](const Case& c) { return inside.contains(c.label); }))) return false;
            if (s.value != nullptr && calls(*s.value)) return false;
        }
        return true;
    }
    // What another function may be called for. (That for (int)x takes one value off the stack and leaves the others.)
    static bool calls(const Node& n) {
        switch (n.op) {
        case Op::Call: case Op::InPlace: case Op::Alloca: case Op::ExceptionCode: case Op::ExceptionInfo: case Op::State: case Op::RunCleanup: return true;
        case Op::Math: if (n.math != Math::Fabs && n.math != Math::Sqrt) return true; break;
        case Op::Mul: case Op::Div: case Op::Mod: case Op::Shl: case Op::Shr: if (is_long(n.type)) return true; break;
        case Op::Update: if (is_long(n.wide) || is_long(n.type)) return true; break;
        default: break;
        }
        bool any = false;
        each_below(n, [&](const Node& x) { any = any || calls(x); });
        return any;
    }
    // The most values it has on the stack at once.
    static int depth_of(const Node& n) {
        int deepest = 0;
        if (is_float(n.type) && n.op >= Op::Add && n.op <= Op::Div) deepest = std::max(depth_of(*n.a), 1 + depth_of(*n.b));
        else if (n.op == Op::Compare && is_float(n.a->type)) deepest = std::max(depth_of(*n.a), 1 + depth_of(*n.b));
        else each_below(n, [&](const Node& x) { deepest = std::max(deepest, depth_of(x)); });
        // (a number of the processor's may take another one with it)
        return std::max(deepest, is_float(n.type) ? n.op == Op::Cast && !is_float(n.a->type) ? 2 : 1 : 0);
    }

    void add(const Loop& loop, std::vector<KeptFloats>& all) const {
        std::map<int, int> uses;             // of the variables that the loop works on
        std::set<int> worked_on, in_memory;
        std::vector<std::pair<int, int>> copies;      // to a variable from another: -1 is something in memory
        int depth = 1;
        for (std::size_t at = loop.begin; at <= loop.end; ++at)
            if (const Node* n = f_.body[at].value; n != nullptr) {
                look(*n, uses, worked_on, copies);
                depth = std::max(depth, depth_of(*n));
            }
        // What is copied from memory or to it, a number too, is copied there by the processor: as Visual C++ has it.
        for (bool again = true; again;) {
            again = false;
            for (const auto& [to, from] : copies) {
                const bool one = to < 0 || in_memory.contains(to) || !worked_on.contains(to), other = from < 0 || in_memory.contains(from) || !worked_on.contains(from);
                if (one != other) again = in_memory.insert(one ? from : to).second || again;
            }
        }
        std::vector<int> kept;
        for (const int local : worked_on)
            if (!in_memory.contains(local)) kept.push_back(local);
        std::ranges::stable_sort(kept, [&](int a, int b) { return uses[a] > uses[b]; });
        const int most = kMost - depth;
        if (most <= 0) return;
        if (kept.size() > static_cast<std::size_t>(most)) kept.resize(static_cast<std::size_t>(most));
        if (kept.empty()) return;
        KeptFloats k{way_in(f_, loop), loop.end, kept, {}, {}, labels_in(f_, loop)};
        for (const int local : kept) {
            const std::vector<bool> wanted = wanted_before(local);
            k.is_set.push_back(wanted[k.begin]);
            bool later = false;
            for (std::size_t at = loop.begin; at <= loop.end; ++at)
                each_next(at, [&](std::size_t to) { later = later || ((to < loop.begin || to > loop.end) && wanted[to]); });
            k.is_wanted.push_back(later);
        }
        all.push_back(std::move(k));
    }
    void look(const Node& n, std::map<int, int>& uses, std::set<int>& worked_on, std::vector<std::pair<int, int>>& copies) const {
        const int local = is_float(n.type) ? simple_.of(n) : -1;
        if (local >= 0) ++uses[local];
        // One whose bits are read or set as a number of the processor has its place in memory: as one that is copied from there.
        if (const int bits = is_float(n.type) ? -1 : simple_.of(n); bits >= 0) copies.emplace_back(bits, -1);
        if (n.op == Op::Assign && is_float(n.type)) {
            const Node& from = without_casts(*n.b);
            const bool is_copy = (from.op == Op::Load && from.type == n.type) || from.op == Op::Number;
            if (local >= 0) worked_on.insert(local);
            if (is_copy) copies.emplace_back(local, from.op == Op::Load ? simple_.of(from) : -1);
        } else if (n.op == Op::Update && local >= 0) worked_on.insert(local);
        each_below(n, [&](const Node& x) { look(x, uses, worked_on, copies); });
    }

    template <class F>
    void each_next(std::size_t at, F&& f) const {
        const Step& s = f_.body[at];
        const auto label = [&](int n) {
            if (const auto to = labels_.find(n); to != labels_.end()) f(to->second);
        };
        if (s.kind == Kind::Return) return;
        if (s.kind == Kind::Jump || s.kind == Kind::Branch || (s.kind == Kind::Switch && s.label >= 0)) label(s.label);
        for (const Case& c : s.cases) label(c.label);
        if (s.kind != Kind::Jump && at + 1 < f_.body.size()) f(at + 1);
    }
    bool is_read(const Node& n, int local) const {
        bool any = (n.op == Op::Load || n.op == Op::Update) && simple_.of(n) == local;
        each_below(n, [&](const Node& x) { any = any || is_read(x, local); });
        return any;
    }
    // Before which steps the variable's value is wanted.
    std::vector<bool> wanted_before(int local) const {
        std::vector<bool> wanted(f_.body.size(), false), sets(f_.body.size(), false), reads(f_.body.size(), false);
        for (std::size_t at = 0; at < f_.body.size(); ++at)
            if (const Node* n = f_.body[at].value; n != nullptr) {
                reads[at] = is_read(*n, local);
                sets[at] = n->op == Op::Assign && simple_.of(*n) == local;
            }
        for (bool again = true; again;) {
            again = false;
            for (std::size_t at = f_.body.size(); at-- > 0;) {
                if (wanted[at]) continue;
                bool now = reads[at];
                if (!now && !sets[at]) each_next(at, [&](std::size_t to) { now = now || wanted[to]; });
                if (now) wanted[at] = again = true;
            }
        }
        return wanted;
    }

    const Function& f_;
    const Simple simple_;
    std::map<int, std::size_t> labels_;      // where each stands
};

}  // namespace

std::vector<KeptFloats> floats_to_keep(const Function& f) {
    if (f.exact_floats || f.cpp_frame || !f.scopes.empty() || std::ranges::none_of(f.pool, [](const Node& n) { return is_float(n.type); })) return {};
    return Keeper(f).run();
}
void turn_loops(Function& f) { Turner(f).run(); }
bool step_addresses(Function& f) { return Stepper(f).run(); }

}  // namespace cb::build::codegen32::whole
