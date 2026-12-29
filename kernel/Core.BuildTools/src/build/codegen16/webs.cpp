#include "build/codegen16/webs.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

// What a step does with one local.
struct Access {
    int local;
    bool reads = false, writes = false, whole = false;   // whole: the step is nothing but an assignment to all of it
    bool is_sure = false;                                // all of it is assigned to somewhere in the step, whatever way that goes
};

class Splitter {
public:
    explicit Splitter(Function& f) : f_(f), count_(f.locals.size()), escapes_(count_, false) {}

    void note() {
        counts_sure_ = true;
        find_accesses();
        number_definitions();
        flow();
        for (std::size_t s = 0; s < f_.body.size(); ++s)
            for (const Access& a : accesses_[s])
                if (a.reads && has(reach_[s], a.local)) f_.locals[static_cast<std::size_t>(a.local)].may_be_ungiven = true;
        // (what is reached through an address is not followed)
        for (std::size_t l = 0; l < count_; ++l)
            if (escapes_[l]) f_.locals[l].may_be_ungiven = true;
    }

    bool run() {
        find_accesses();
        number_definitions();
        flow();
        join();
        return rename();
    }

private:
    void find_accesses() {
        for (std::size_t l = 0; l < count_; ++l) escapes_[l] = f_.locals[l].is_volatile || f_.locals[l].is_record;
        accesses_.resize(f_.body.size());
        for (std::size_t s = 0; s < f_.body.size(); ++s)
            if (f_.body[s].value) look_at_step(f_.body[s], accesses_[s]);
    }
    static bool is_whole_assignment(const Function& f, const Step& s) {
        const Node& e = *s.value;
        return s.kind == Step::Kind::Evaluate && e.op == Op::Assign && e.a->op == Op::LocalAddress && e.a->value == 0 &&
               size_of(e.type) == f.locals[static_cast<std::size_t>(e.a->local)].size;
    }
    Access& access(std::vector<Access>& of, int local) {
        const auto known = std::find_if(of.begin(), of.end(), [&](const Access& a) { return a.local == local; });
        return known != of.end() ? *known : of.emplace_back(Access{local});
    }
    void look_at(const Node& e, std::vector<Access>& of, bool is_sure = true) {
        const bool direct = e.a && e.a->op == Op::LocalAddress && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update);
        if (direct) {
            Access& a = access(of, e.a->local);
            const bool all = e.a->value == 0 && size_of(e.type) == f_.locals[static_cast<std::size_t>(e.a->local)].size;
            a.reads = a.reads || e.op != Op::Assign || !all;
            a.writes = a.writes || e.op != Op::Load;
            a.is_sure = a.is_sure || (is_sure && e.op == Op::Assign && all);
        } else if (e.op == Op::LocalAddress) {
            escapes_[static_cast<std::size_t>(e.local)] = true;
        } else if (e.a) {
            look_at(*e.a, of, is_sure);
        }
        const bool others = is_sure && e.op != Op::AndAnd && e.op != Op::OrOr && e.op != Op::Choose;
        for (const Node* k : {e.b, e.c})
            if (k) look_at(*k, of, others);
        for (const Node* k : e.arguments) look_at(*k, of, others);
    }
    void look_at_step(const Step& s, std::vector<Access>& of) {
        if (!is_whole_assignment(f_, s)) {
            look_at(*s.value, of);
            return;
        }
        look_at(*s.value->b, of);
        Access& a = access(of, s.value->a->local);
        a.whole = !a.writes;   // (an assignment inside the value: one variable for all of it)
        a.reads = a.reads || a.writes;
        a.writes = true;
    }

    // Definition l is what local l holds when the function is entered.
    void number_definitions() {
        defined_.resize(f_.body.size());
        of_local_.resize(count_);
        for (std::size_t l = 0; l < count_; ++l) {
            local_of_.push_back(static_cast<int>(l));
            of_local_[l].push_back(static_cast<int>(l));
        }
        for (std::size_t s = 0; s < f_.body.size(); ++s)
            for (const Access& a : accesses_[s]) {
                const int d = a.writes ? static_cast<int>(local_of_.size()) : -1;
                defined_[s].push_back(d);
                if (d < 0) continue;
                local_of_.push_back(a.local);
                of_local_[static_cast<std::size_t>(a.local)].push_back(d);
            }
        words_ = (local_of_.size() + 63) / 64;
    }

    using Set = std::vector<std::uint64_t>;
    static bool has(const Set& s, int d) { return ((s[static_cast<std::size_t>(d) / 64] >> (d % 64)) & 1) != 0; }
    static void put(Set& s, int d) { s[static_cast<std::size_t>(d) / 64] |= std::uint64_t{1} << (d % 64); }
    static void take(Set& s, int d) { s[static_cast<std::size_t>(d) / 64] &= ~(std::uint64_t{1} << (d % 64)); }

    // Which definitions reach each step.
    void flow() {
        const std::size_t n = f_.body.size();
        std::vector<std::size_t> at(static_cast<std::size_t>(f_.labels), n);
        for (std::size_t s = 0; s < n; ++s)
            if (f_.body[s].kind == Step::Kind::Label) at[static_cast<std::size_t>(f_.body[s].label)] = s;
        reach_.assign(n + 1, Set(words_, 0));
        for (std::size_t l = 0; l < count_; ++l) put(reach_[0], static_cast<int>(l));
        const auto add = [&](std::size_t to, const Set& from) {
            bool changed = false;
            for (std::size_t w = 0; w < words_; ++w) {
                const std::uint64_t now = reach_[to][w] | from[w];
                changed = changed || now != reach_[to][w];
                reach_[to][w] = now;
            }
            return changed;
        };
        for (bool again = true; again;) {
            again = false;
            for (std::size_t s = 0; s < n; ++s) {
                Set out = reach_[s];
                for (std::size_t k = 0; k < accesses_[s].size(); ++k) {
                    if (defined_[s][k] < 0) continue;
                    if (accesses_[s][k].whole || (counts_sure_ && accesses_[s][k].is_sure))
                        for (const int d : of_local_[static_cast<std::size_t>(accesses_[s][k].local)]) take(out, d);
                    put(out, defined_[s][k]);
                }
                const Step& step = f_.body[s];
                if (step.kind != Step::Kind::Jump && step.kind != Step::Kind::Return && step.kind != Step::Kind::Switch) add(s + 1, out);
                const auto jump = [&](int label) {
                    if (label < 0) return;
                    const std::size_t to = at[static_cast<std::size_t>(label)];
                    if (add(to, out) && to <= s) again = true;
                };
                if (step.kind == Step::Kind::Jump || step.kind == Step::Kind::Branch || step.kind == Step::Kind::Switch) jump(step.label);
                for (const Case& c : step.cases) jump(c.label);
            }
        }
    }

    int root(int d) {
        while (parent_[static_cast<std::size_t>(d)] != d) d = parent_[static_cast<std::size_t>(d)] = parent_[static_cast<std::size_t>(parent_[static_cast<std::size_t>(d)])];
        return d;
    }
    // Definitions that reach one use are one variable.
    void join() {
        parent_.resize(local_of_.size());
        std::iota(parent_.begin(), parent_.end(), 0);
        used_.assign(local_of_.size(), false);
        read_as_.resize(f_.body.size());
        for (std::size_t s = 0; s < f_.body.size(); ++s)
            for (std::size_t k = 0; k < accesses_[s].size(); ++k) {
                const Access& a = accesses_[s][k];
                const bool with_own = defined_[s][k] >= 0 && !a.whole;
                int first = with_own ? defined_[s][k] : -1;
                if (a.reads || with_own)
                    for (const int d : of_local_[static_cast<std::size_t>(a.local)]) {
                        if (!has(reach_[s], d)) continue;
                        if (first < 0) first = d;
                        else parent_[static_cast<std::size_t>(root(d))] = root(first);
                    }
                read_as_[s].push_back(first);
                if (a.reads && first >= 0) used_[static_cast<std::size_t>(first)] = true;
            }
        for (std::size_t d = 0; d < used_.size(); ++d)
            if (used_[d]) used_[static_cast<std::size_t>(root(static_cast<int>(d)))] = true;
    }

    static void rename_in(Node& e, int from, int to) {
        if (e.op == Op::LocalAddress && e.local == from) e.local = to;
        for (Node* k : {e.a, e.b, e.c})
            if (k) rename_in(*k, from, to);
        for (Node* k : e.arguments) rename_in(*k, from, to);
    }
    bool rename() {
        bool changed = false;
        std::vector<int> number(local_of_.size(), -1);
        std::vector<bool> taken(count_, false);
        const auto variable = [&](int d) {
            const auto r = static_cast<std::size_t>(root(d));
            if (number[r] >= 0) return number[r];
            const auto l = static_cast<std::size_t>(local_of_[static_cast<std::size_t>(d)]);
            const bool entered = static_cast<std::size_t>(root(static_cast<int>(l))) == r;
            // (a parameter's own number stays with what the function was given)
            if (!taken[l] && (entered || !f_.locals[l].parameter)) {
                taken[l] = true;
                number[r] = static_cast<int>(l);
                if (entered && !f_.locals[l].parameter) f_.locals[l].is_given = true;
                return number[r];
            }
            Local copy = f_.locals[l];
            copy.is_given = entered;
            if (copy.passed >= 0) {   // (only the parameter itself arrives in its register)
                copy.passed = -1;
                copy.parameter = false;
            }
            if (copy.home < 0) copy.home = static_cast<int>(l);
            f_.locals.push_back(copy);
            number[r] = static_cast<int>(f_.locals.size()) - 1;
            changed = true;
            return number[r];
        };
        for (std::size_t s = 0; s < f_.body.size(); ++s)
            for (std::size_t k = 0; k < accesses_[s].size(); ++k) {
                const Access& a = accesses_[s][k];
                if (escapes_[static_cast<std::size_t>(a.local)]) continue;
                Step& step = f_.body[s];
                const int d = defined_[s][k];
                if (a.whole) {
                    // (`v *= n` was made `v = v * n` with one address for both: what is read and what is written are named apart)
                    Node* address = f_.make(Op::LocalAddress, step.value->a->type);
                    *address = *step.value->a;
                    step.value->a = address;
                    if (a.reads && read_as_[s][k] >= 0) rename_in(*step.value->b, a.local, variable(read_as_[s][k]));
                    if (!used_[static_cast<std::size_t>(root(d))]) {
                        unread_.push_back(s);
                        continue;
                    }
                    address->local = variable(d);
                } else if (read_as_[s][k] < 0) {   // (nothing leads here)
                    continue;
                } else if (const int to = variable(read_as_[s][k]); to != a.local) {
                    rename_in(*step.value, a.local, to);
                }
            }
        for (auto s = unread_.rbegin(); s != unread_.rend(); ++s) {
            changed = true;
            Step& step = f_.body[*s];
            if (has_effect(*step.value->b)) step.value = step.value->b;
            else f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(*s));
        }
        return changed;
    }

    Function& f_;
    std::size_t count_, words_ = 0;
    bool counts_sure_ = false;                    // an assignment inside a step ends what the variable held (join takes them for one variable)
    std::vector<bool> escapes_;
    std::vector<std::vector<Access>> accesses_;   // of each step
    std::vector<std::vector<int>> defined_;       // beside them: the definition each makes, or -1
    std::vector<std::vector<int>> read_as_;       // ... and one of the definitions it reads
    std::vector<int> local_of_;                   // of each definition
    std::vector<std::vector<int>> of_local_;
    std::vector<Set> reach_;
    std::vector<int> parent_;
    std::vector<bool> used_;
    std::vector<std::size_t> unread_;
};

}  // namespace

bool split_values(Function& function) { return Splitter(function).run(); }

void note_ungiven(Function& function) { Splitter(function).note(); }

}  // namespace cb::build::codegen16
