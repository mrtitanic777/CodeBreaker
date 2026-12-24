// verify/concolic.cpp -- see concolic.hpp.
#include "verify/concolic.hpp"

#include <algorithm>
#include <format>
#include <queue>
#include <unordered_map>
#include <unordered_set>

#include "core/error.hpp"
#include "emulate/bit_solver.hpp"

namespace cb::verify::concolic {

std::string Stats::summary() const {
    const std::string what = complete ? std::format("all {} paths", paths) : std::format("{} paths (sampled)", paths);
    return std::format("{}, {} runs, {} questions ({} impossible)", what, runs, queries, unsat);
}

namespace {

namespace symbolic = ::cb::emulate::symbolic;
using symbolic::Expr;
using symbolic::Op;

// The conditions a question may turn: a jump's, a string instruction's.
bool turned(Kind k) { return k == Kind::Jump || k == Kind::Inner; }

struct TrailHash {
    std::size_t operator()(const Trail& t) const {
        std::size_t h = 1469598103934665603ull;
        for (const Step& s : t) {
            h = (h ^ static_cast<std::size_t>(s.site)) * 1099511628211ull;
            h = (h ^ (s.taken ? 0x9E3779B97F4A7C15ull : 0x7F4A7C15ull)) * 1099511628211ull;
        }
        return h;
    }
};
using TrailSet = std::unordered_set<Trail, TrailHash>;

// One exploration's solver. The questions of one run come mostly in the order of its path, each one condition further
// on: one solver for them all makes each condition once and keeps what it learned of them.
class Solver {
public:
    enum class Answer { Sat, Unsat, Unknown };
    struct Result {
        Answer answer = Answer::Unknown;
        Values values;
    };

    // A question about condition `j` of a run's path: its first `j` conditions as they went, and this one the other way.
    // The inputs that answer it, or the result when they cannot.
    Result ask(const std::vector<PathEntry>& path, std::size_t j, const Vars& vars, std::uint32_t steps) {
        using Of = symbolic::BitSolver::Answer;
        std::vector<symbolic::BitSolver::Literal> asked;
        for (std::size_t p = 0; p <= j; ++p) {
            const symbolic::BitSolver::Literal l = solver_.literal(path[p].cond);
            asked.push_back(path[p].taken == (p < j) ? l : symbolic::BitSolver::negated(l));
        }
        Result r;
        const Of first = solver_.check(asked, steps);
        if (first == Of::Unsat) r.answer = Answer::Unsat;
        if (first != Of::Sat) return r;
        r.answer = Answer::Sat;
        r.values = values(vars);
        // Of the inputs that turn it, one on the edge: what was compared is what it was compared with, or one past -- a
        // bound written one off is seen there.
        for (const Expr* edge : edges(path[j].cond)) {
            if (narrowed(asked, edge, vars, steps, r)) break;
        }
        // And no argument or answer of a call 1 where it can be 2: `x != 0` rebuilt as `x == 1` is seen there.
        int tried = 0;
        for (const std::string_view name : symbolic::inputs(path[j].cond, inputs_)) {
            const auto var = vars.find(std::string(name));
            if (var == vars.end() || var->second.place == InputVar::Place::Mem || var->second.bits < 2) continue;
            const auto value = r.values.find(var->first);
            if (value == r.values.end() || value->second != 1) continue;
            if (++tried > kPlainInputs) break;
            (void)narrowed(asked, pool_.compare(Op::Eq, pool_.var(name, var->second.bits), number(2, var->second.bits)), vars, steps / 8, r);
        }
        return r;
    }

private:
    // The question with `more` as well: whether it still has an answer, which is then the one taken.
    bool narrowed(std::vector<symbolic::BitSolver::Literal>& asked, const Expr* more, const Vars& vars, std::uint32_t steps, Result& r) {
        asked.push_back(solver_.literal(more));
        if (solver_.check(asked, steps) == symbolic::BitSolver::Answer::Sat) {
            r.values = values(vars);
            return true;
        }
        asked.pop_back();
        return false;
    }

    // For a comparison, the inputs at its bound: what was compared equal to what it was compared with, one above, one
    // below (a zero test: the value 2, or 1) -- as conditions to try in turn.
    std::vector<const Expr*> edges(const Expr* cond) {
        switch (cond->op) {
            case Op::BNot: return edges(cond->arg[0]);
            case Op::BAnd: case Op::BOr: case Op::BXor: {   // (below or equal, as flags: the bounds of what it is made of)
                std::vector<const Expr*> both = edges(cond->arg[0]);
                for (const Expr* e : edges(cond->arg[1])) both.push_back(e);
                if (both.size() > kEdges) both.resize(kEdges);
                return both;
            }
            case Op::Nz: return zero_edges(cond->arg[0]);
            case Op::Eq: case Op::ULt: case Op::ULe: case Op::SLt: case Op::SLe: {
                if (cond->op == Op::Eq && cond->arg[1]->op == Op::Const && cond->arg[1]->value == 0) return zero_edges(cond->arg[0]);
                const Expr* a = cond->arg[0];
                const Expr* b = cond->arg[1];
                return {pool_.compare(Op::Eq, a, b), pool_.compare(Op::Eq, a, pool_.binary(Op::Add, b, number(1, b->bits))),
                        pool_.compare(Op::Eq, a, pool_.binary(Op::Sub, b, number(1, b->bits)))};
            }
            default: return {};
        }
    }

    // A value found to be zero or not: the difference of two values compared (then one past the bound is 1), or a value
    // tested by itself.
    std::vector<const Expr*> zero_edges(const Expr* e) {
        const Expr* is_1 = pool_.compare(Op::Eq, e, number(1, e->bits));
        if (e->bits < 2 || (e->op == Op::Sub && !(e->arg[1]->op == Op::Const && e->arg[1]->value == 0))) return {is_1};
        return {pool_.compare(Op::Eq, e, number(2, e->bits)), is_1};
    }

    // A small number of any width.
    const Expr* number(std::uint64_t value, std::uint32_t bits) {
        return bits <= symbolic::kMaxConstBits ? pool_.constant(value, bits) : pool_.zext(pool_.constant(value, symbolic::kMaxConstBits), bits);
    }

    // What the answer gives the named inputs the question was about; their other bits stay what the run had.
    Values values(const Vars& vars) const {
        Values out;
        for (const auto& [name, var] : vars) {
            if (const auto v = solver_.value(name, var.bits, static_cast<std::uint64_t>(var.value))) out[name] = *v;
        }
        return out;
    }

    static constexpr std::size_t kEdges = 6;
    static constexpr int kPlainInputs = 4;

    symbolic::ExprPool pool_;        // the edges' expressions
    symbolic::BitSolver solver_;
    symbolic::InputsMemo inputs_;
};

struct QueueItem {
    int priority = 0;
    int order = 0;
    std::size_t observation = 0;   // which run's path
    std::size_t index = 0;         // the condition in it
    Trail node;                    // the decisions that lead to it, the last one turned
    bool operator>(const QueueItem& o) const { return std::tie(priority, order) > std::tie(o.priority, o.order); }
};

class Search {
public:
    Search(const Hooks& hooks, const Options& options) : hooks_(hooks), options_(options) {}

    IdExploration run(std::size_t seeds, const std::map<std::size_t, Trail>& known);

private:
    bool own(std::int64_t site) const { return !options_.own || options_.own(site); }

    std::optional<Observation> attempt(std::size_t input) {
        if (stats_.runs >= options_.budget) {
            stats_.budget_spent = true;
            return std::nullopt;
        }
        ++stats_.runs;
        return hooks_.run(input);
    }

    bool took(std::size_t input, Observation o);

    const Hooks& hooks_;
    const Options& options_;
    Stats stats_;
    std::vector<std::size_t> kept_;
    std::set<Step> covered_;       // the function's own jumps, any run
    std::set<Step> other_;         // ... of the code it calls
    TrailSet trails_;              // the paths: own jumps in order
    TrailSet explored_;            // every prefix of decisions some run took
    std::deque<std::pair<std::size_t, Observation>> pool_;   // (input, what its run observed); a deque: indices and references stay
    std::priority_queue<QueueItem, std::vector<QueueItem>, std::greater<QueueItem>> queue_;
    int order_ = 0;
};

// A run's path recorded; -> whether it is a new one.
bool Search::took(std::size_t input, Observation o) {
    Trail trail;
    for (const Step& t : o.trail) {
        if (own(t.site)) trail.push_back(t);
    }
    const bool is_new = trails_.insert(trail).second;
    for (const Step& t : o.trail) (own(t.site) ? covered_ : other_).insert(t);
    Trail decisions;
    for (const PathEntry& e : o.path) {
        if (turned(e.kind)) decisions.push_back({e.site, e.taken});
    }
    for (std::size_t k = 1; k <= decisions.size(); ++k) explored_.insert(Trail(decisions.begin(), decisions.begin() + static_cast<std::ptrdiff_t>(k)));
    stats_.lost.insert(o.lost.begin(), o.lost.end());
    for (const PathEntry& e : o.path) stats_.pins += e.kind == Kind::Pin ? 1 : 0;
    pool_.emplace_back(input, std::move(o));
    const std::size_t at = pool_.size() - 1;
    const std::vector<PathEntry>& path = pool_.back().second.path;
    std::size_t k = 0;
    for (std::size_t j = 0; j < path.size(); ++j) {
        const PathEntry& e = path[j];
        if (!turned(e.kind)) continue;
        const Step flip{e.site, !e.taken};
        Trail node(decisions.begin(), decisions.begin() + static_cast<std::ptrdiff_t>(k));
        node.push_back(flip);
        ++k;
        if (explored_.contains(node)) continue;
        // (a string instruction's count last: another number of passes of the same code)
        int priority = 2;
        if (e.kind == Kind::Inner) priority = 3;
        else if (own(e.site) && !covered_.contains(flip)) priority = 0;
        else if (!covered_.contains(flip) && !other_.contains(flip)) priority = 1;
        queue_.push({priority, ++order_, at, j, std::move(node)});
    }
    return is_new;
}

IdExploration Search::run(std::size_t seeds, const std::map<std::size_t, Trail>& known) {
    // the seeds: of those already run, one per path they took; the others each run
    std::set<Trail> by_trail;
    for (std::size_t i = 0; i < seeds; ++i) {
        if (auto t = known.find(i); t != known.end()) {
            Trail own_steps;
            for (const Step& s : t->second) {
                if (own(s.site)) own_steps.push_back(s);
            }
            if (!by_trail.insert(own_steps).second) continue;
        }
        if (std::optional<Observation> o = attempt(i)) took(i, std::move(*o));
    }
    Solver solver;
    while (!queue_.empty() && kept_.size() < static_cast<std::size_t>(options_.keep)) {
        QueueItem item = queue_.top();
        queue_.pop();
        if (explored_.contains(item.node)) continue;
        // (the pool is a deque: what it holds stays where it is as took() adds to it)
        const std::size_t input = pool_[item.observation].first;
        const Observation& o = pool_[item.observation].second;
        const PathEntry e = o.path[item.index];
        if (item.priority == 0 && covered_.contains({e.site, !e.taken})) {   // (reached meanwhile: now only another path)
            item.priority = 2;
            item.order = ++order_;
            queue_.push(std::move(item));
            continue;
        }
        if (stats_.runs >= options_.budget || stats_.queries >= options_.questions) {
            stats_.budget_spent = true;
            break;
        }
        ++stats_.queries;
        const Solver::Result r = solver.ask(o.path, item.index, o.vars, options_.steps);
        explored_.insert(item.node);   // (asked: whatever the answer)
        if (r.answer == Solver::Answer::Unsat) {
            ++stats_.unsat;
            continue;
        }
        if (r.answer != Solver::Answer::Sat) {
            ++stats_.unknown;
            continue;
        }
        const std::optional<std::size_t> made = hooks_.derive(input, r.values, o.vars);
        if (!made) {
            ++stats_.missed;
            continue;
        }
        std::optional<Observation> o2 = attempt(*made);
        if (!o2) {
            ++stats_.missed;
            continue;
        }
        Trail decisions;
        for (const PathEntry& p : o2->path) {
            if (turned(p.kind)) decisions.push_back({p.site, p.taken});
        }
        if (decisions.size() < item.node.size() || !std::equal(item.node.begin(), item.node.end(), decisions.begin())) {
            ++stats_.missed;   // (the run did not go where asked)
        }
        const bool cut = o2->cut;
        if (took(*made, std::move(*o2)) && !cut) kept_.push_back(*made);
    }
    stats_.paths = static_cast<int>(trails_.size());
    stats_.edges = covered_;
    bool queued_all_explored = true;   // (the heap cannot be walked: pop what is left)
    while (!queue_.empty() && queued_all_explored) {
        queued_all_explored = explored_.contains(queue_.top().node);
        queue_.pop();
    }
    stats_.complete = queued_all_explored && !stats_.budget_spent && stats_.unknown == 0 && stats_.missed == 0 && stats_.lost.empty() &&
                      kept_.size() < static_cast<std::size_t>(options_.keep) && !pool_.empty();
    return {std::move(stats_), std::move(kept_)};
}

}  // namespace

IdExploration explore_ids(const Hooks& hooks, std::size_t seeds, const std::map<std::size_t, Trail>& known, const Options& options) {
    CB_ASSERT(hooks.run && hooks.derive, "concolic::explore needs run and derive");
    return Search(hooks, options).run(seeds, known);
}

}  // namespace cb::verify::concolic
