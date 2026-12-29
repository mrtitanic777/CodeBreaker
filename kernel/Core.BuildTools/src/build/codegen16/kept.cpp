#include "build/codegen16/kept.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

// What Microsoft C 8 does was found by giving it every short order of reads of two and three variables (docs/development/own-compiler.md).
class Finder {
public:
    explicit Finder(const Function& f) : f_(f), count_(f.locals.size()) {}

    Kept run() {
        look();
        find_together();
        put_in_order();
        put_beside_results();
        for (std::size_t v = 0; v < count_; ++v) {
            out_.spread.push_back(spread(v));
            out_.is_parameter.push_back(f_.locals[v].parameter && !out_.is_replaced[v]);
            out_.shared.push_back(f_.locals[v].shared);
            out_.near_bytes.push_back(near_bytes(v));
            out_.crowd.push_back(crowd(v));
            out_.beside.push_back(beside(v));
            out_.crowded_out.push_back(crowded_out(v));
            out_.held_result.push_back(held_result(v));
            out_.with_held.push_back(with_held(v).has_value());
            out_.has_place.push_back(is_result(v) && is_crowded(v));
        }
        share_out_blocks();
        return std::move(out_);
    }

    struct Loop {
        std::size_t from, to;   // its first step, a label, and its last
        int local;
    };
    // The loops that get a copy, and of what.
    std::vector<Loop> copies() {
        look();
        std::vector<Loop> loops, out;
        const auto entered_above = [&](const Loop& l) {
            const auto inside = [&](std::size_t s) { return s >= l.from && s <= l.to; };
            if (l.from > 0 && (f_.body[l.from - 1].kind == Step::Kind::Jump || f_.body[l.from - 1].kind == Step::Kind::Return || f_.body[l.from - 1].kind == Step::Kind::Switch)) return false;
            for (std::size_t s = 0; s < f_.body.size(); ++s) {
                const Step& step = f_.body[s];
                if (inside(s) || step.kind == Step::Kind::Label) continue;
                if (step.label >= 0 && inside(step_of(step.label))) return false;
                if (std::ranges::any_of(step.cases, [&](const Case& c) { return inside(step_of(c.label)); })) return false;
            }
            return true;
        };
        for (std::size_t to = 0; to < f_.body.size(); ++to) {
            if (f_.body[to].kind != Step::Kind::Label || (!loops.empty() && to <= loops.back().to)) continue;
            for (std::size_t from = f_.body.size(); from-- > to + 1;)
                if (const Step& s = f_.body[from]; (s.kind == Step::Kind::Jump || s.kind == Step::Kind::Branch) && s.label == f_.body[to].label) {
                    loops.push_back({to, from, -1});
                    break;
                }
        }
        for (std::size_t v = 0; v < count_ && !loops.empty(); ++v) {
            if (!on_stack(v) || f_.locals[v].size != 2 || f_.locals[v].is_volatile || f_.locals[v].is_record || std::ranges::any_of(given_, [&](const Bits& g) { return g[v]; })) continue;
            std::vector<Loop> with;
            for (const Loop& loop : loops)
                for (std::size_t s = loop.from; s <= loop.to; ++s)
                    if (f_.body[s].value && reads(*f_.body[s].value, v)) {
                        with.push_back({loop.from, loop.to, static_cast<int>(v)});
                        break;
                    }
            if (!std::ranges::all_of(with, entered_above)) continue;
            // (a loop or a block reads it, and one block after that, to which other ways lead too: else one register would serve them all)
            std::vector<std::size_t> in;
            for (std::size_t block = 0; block < blocks_; ++block)
                if (reads_[block][v] > 0) in.push_back(block);
            const auto in_loop = [&](std::size_t block) { return std::ranges::any_of(with, [&](const Loop& l) { return block >= block_[l.from] && block <= block_[l.to]; }); };
            if (with.empty() || in.size() < 2 || in[0] == 0) continue;
            if (std::ranges::any_of(with, [&](const Loop& l) { return in[0] >= block_[l.from] && in.back() <= block_[l.to]; })) continue;
            if (std::ranges::any_of(in, [&](std::size_t block) { return !in_loop(block) && reads_[block][v] != 1; })) continue;
            const auto first = std::ranges::find_if(with, [&](const Loop& l) { return in[0] >= block_[l.from] && in[0] <= block_[l.to]; });
            const Bits around = reached_from(0, first != with.end() ? block_[first->from] : in[0]);
            if (!around[in.back()] || std::any_of(in.begin() + 1, in.end() - 1, [&](std::size_t block) { return around[block]; })) continue;
            out.insert(out.end(), with.begin(), with.end());
        }
        return out;
    }

private:
    void look() {
        for (std::size_t l = 0; l < count_; ++l) out_.variable.push_back(f_.locals[l].home >= 0 ? f_.locals[l].home : static_cast<int>(l));
        find_blocks();
        find_depths();
        reads_.assign(blocks_, std::vector<int>(count_, 0));
        used_.assign(blocks_, std::vector<bool>(count_, false));
        given_.assign(blocks_, std::vector<bool>(count_, false));
        needed_.assign(blocks_, std::vector<bool>(count_, false));
        seen_.assign(count_, -1);
        for (now_ = 0; now_ < f_.body.size(); ++now_)
            if (f_.body[now_].value) walk(*f_.body[now_].value);
        find_live();
    }

    using Bits = std::vector<bool>;

    void find_blocks() {
        bool begins = true;
        for (const Step& s : f_.body) {
            if (s.kind == Step::Kind::Label) begins = true;
            if (begins) ++blocks_;
            begins = s.kind != Step::Kind::Evaluate && s.kind != Step::Kind::Label;
            block_.push_back(blocks_ - 1);
        }
    }
    std::size_t step_of(int label) const {
        return static_cast<std::size_t>(std::ranges::find_if(f_.body, [&](const Step& s) { return s.kind == Step::Kind::Label && s.label == label; }) - f_.body.begin());
    }
    // How many loops each block is in.
    void find_depths() {
        depth_.assign(blocks_, 0);
        for (std::size_t to = 0; to < f_.body.size(); ++to) {
            if (f_.body[to].kind != Step::Kind::Label) continue;
            for (std::size_t from = f_.body.size(); from-- > to + 1;) {
                const Step& s = f_.body[from];
                if ((s.kind != Step::Kind::Jump && s.kind != Step::Kind::Branch) || s.label != f_.body[to].label) continue;
                for (std::size_t b = block_[to]; b <= block_[from]; ++b) ++depth_[b];
                break;
            }
        }
        deepest_ = depth_.empty() ? 0 : std::ranges::max(depth_);
    }

    void read(std::size_t v) {
        const std::size_t b = block_[now_];
        used_[b][v] = true;
        if (!given_[b][v]) needed_[b][v] = true;
        if (seen_[v] < 0) seen_[v] = order_++;
        // (what a call has just given is still in AX)
        const Step* before = now_ > 0 ? &f_.body[now_ - 1] : nullptr;
        if (before && before->kind == Step::Kind::Evaluate && before->value && before->value->op == Op::Assign && before->value->b->op == Op::Call &&
            before->value->a->op == Op::LocalAddress && variable(before->value->a->local) == v && !from_ax_) {
            from_ax_ = true;
            return;
        }
        ++reads_[b][v];
    }
    void write(std::size_t v) {
        used_[block_[now_]][v] = given_[block_[now_]][v] = true;
        if (seen_[v] < 0) seen_[v] = order_++;
        from_ax_ = false;
    }
    std::size_t variable(int local) const { return static_cast<std::size_t>(out_.variable[static_cast<std::size_t>(local)]); }
    // Whether the second of two values that may change places is taken first (in_order.hpp).
    static bool second_first(const Node& e) {
        if (e.op != Op::Compare && e.op != Op::Add && e.op != Op::Mul && e.op != Op::And && e.op != Op::Or && e.op != Op::Xor) return false;
        const auto just_read = [](const Node& x) { return x.op == Op::Load && x.a->op == Op::LocalAddress; };
        return e.b->op != Op::Constant && (just_read(*e.a) || (e.op == Op::Add && e.a->op == Op::Add && just_read(*e.b)));
    }
    void walk(const Node& e) {
        const bool direct = e.a && e.a->op == Op::LocalAddress && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update);
        if (direct && e.op != Op::Assign) read(variable(e.a->local));
        const bool turned = second_first(e);
        for (const Node* k : {turned ? e.b : direct ? nullptr : e.a, turned ? e.a : e.b, e.c})
            if (k) walk(*k);
        // (as they are pushed, and then those in registers)
        const auto in_register = [&](std::size_t i) { return !e.registers.empty() && e.registers[i] >= 0; };
        for (std::size_t n = 0; n < e.arguments.size(); ++n) {
            const std::size_t i = e.pascal ? n : e.arguments.size() - 1 - n;
            if (!in_register(i)) walk(*e.arguments[i]);
        }
        for (std::size_t i = 0; i < e.arguments.size(); ++i)
            if (in_register(i)) walk(*e.arguments[i]);
        if (direct && e.op != Op::Load) write(variable(e.a->local));
    }

    // What is wanted at the start of each block, and after it.
    void find_live() {
        std::vector<std::vector<std::size_t>>& next = next_;
        next.resize(blocks_);
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            const Step& step = f_.body[s];
            const auto leads_to = [&](std::size_t to) {
                if (to < f_.body.size() && (block_[to] != block_[s] || step.kind != Step::Kind::Evaluate)) next[block_[s]].push_back(block_[to]);
            };
            if (step.kind != Step::Kind::Jump && step.kind != Step::Kind::Return && step.kind != Step::Kind::Switch && s + 1 < f_.body.size() && block_[s + 1] != block_[s]) leads_to(s + 1);
            if (step.label >= 0 && step.kind != Step::Kind::Label) leads_to(step_of(step.label));
            for (const Case& c : step.cases) leads_to(step_of(c.label));
        }
        live_ = needed_;
        for (bool again = true; again;) {
            again = false;
            for (std::size_t b = blocks_; b-- > 0;)
                for (const std::size_t to : next[b])
                    for (std::size_t v = 0; v < count_; ++v)
                        if (live_[to][v] && !live_[b][v] && !given_[b][v]) live_[b][v] = again = true;
        }
        wanted_ = live_;
        out_.is_replaced.clear();
        for (std::size_t v = 0; v < count_; ++v) out_.is_replaced.push_back(f_.locals[v].parameter && f_.locals[v].size == 2 && f_.locals[v].passed < 0 && !(blocks_ > 0 && wanted_[0][v]));
        for (std::size_t b = 0; b < blocks_; ++b)
            for (std::size_t v = 0; v < count_; ++v)
                if (used_[b][v]) live_[b][v] = true;
    }
    void find_together() {
        out_.together.assign(count_, Bits(count_, false));
        for (const Bits& live : live_)
            for (std::size_t x = 0; x < count_; ++x)
                for (std::size_t y = 0; live[x] && y < count_; ++y)
                    if (x != y && live[y]) out_.together[x][y] = true;
    }

    // Whether a call is made while something in the variable is wanted afterwards.
    bool is_kept(std::size_t v) const {
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            if (!f_.body[s].value || !has_call(*f_.body[s].value) || !live_[block_[s]][v]) continue;
            const bool later = std::ranges::any_of(f_.body.begin() + static_cast<std::ptrdiff_t>(s) + 1, f_.body.end(), [&](const Step& step) { return step.value && reads(*step.value, v); });
            if (later) return true;
        }
        return false;
    }
    bool reads(const Node& e, std::size_t v) const {
        if ((e.op == Op::Load || e.op == Op::Update) && e.a->op == Op::LocalAddress && variable(e.a->local) == v) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && reads(*k, v)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return reads(*k, v); });
    }

    // What the variable is worth among the blocks that are in so many loops: each block counts its reads and one more.
    int worth(std::size_t v, int depth) const {
        int sum = depth == 0 && !f_.locals[v].arrives() ? 2 : 0;
        for (std::size_t b = 0; b < blocks_; ++b)
            if (depth_[b] == depth && reads_[b][v] > 0) sum += reads_[b][v] + 1;
        return sum;
    }
    // The blocks that code can come to after this one, without going through `but`.
    Bits reached_from(std::size_t block, std::size_t but) const {
        Bits reached(blocks_, false);
        std::vector<std::size_t> open{block};
        while (!open.empty()) {
            const std::size_t b = open.back();
            open.pop_back();
            if (b == but) continue;
            for (const std::size_t to : next_[b])
                if (!reached[to]) {
                    reached[to] = true;
                    open.push_back(to);
                }
        }
        return reached;
    }
    // Whether a register pays for a variable that is only read, and in several blocks. It does when one of them comes before all the others, or in a
    // loop; else those that can follow each other have to be worth 6 together.
    Spread spread(std::size_t v) const {
        std::vector<std::size_t> in;
        for (std::size_t b = 0; b < blocks_; ++b)
            if (reads_[b][v] > 0) in.push_back(b);
        if (in.size() < 2) return Spread::No;
        if (std::ranges::any_of(in, [&](std::size_t b) { return depth_[b] > 0; })) return Spread::Pays;
        std::vector<Bits> after;
        for (const std::size_t b : in) after.push_back(reached_from(b, blocks_));
        std::vector<std::size_t> group(in.size());
        for (std::size_t i = 0; i < in.size(); ++i) group[i] = i;
        for (std::size_t i = 0; i < in.size(); ++i)
            for (std::size_t k = 0; k < in.size(); ++k)
                if (after[i][in[k]]) std::ranges::replace(group, std::size_t{group[k]}, std::size_t{group[i]});
        Spread out = Spread::Costs;
        for (std::size_t g = 0; g < in.size(); ++g) {
            int sum = 0, blocks = 0;
            for (std::size_t i = 0; i < in.size(); ++i)
                if (group[i] == g) {
                    sum += reads_[in[i]][v] + 1;
                    ++blocks;
                }
            if (blocks == 1 && sum > 2) out = Spread::Alone;   // (one block with several reads: judged as if there were no other)
            if (blocks < 2) continue;
            if (sum >= 6) return Spread::Pays;
            for (std::size_t first = 0; first < in.size(); ++first) {
                if (group[first] != g) continue;
                const Bits around = reached_from(0, in[first]);
                bool before_all = true;
                for (std::size_t i = 0; i < in.size(); ++i)
                    if (i != first && group[i] == g && (in[i] == 0 || around[in[i]])) before_all = false;
                if (before_all) return Spread::Pays;
            }
        }
        return out;
    }
    // Whether something is called in a block that the variable goes on from, and it has been used by then.
    bool is_held(std::size_t v) const {
        Bits begun(blocks_, false);
        for (std::size_t b = 0; b < blocks_; ++b) {
            if (!used_[b][v]) continue;
            begun[b] = true;
            const Bits after = reached_from(b, blocks_);
            for (std::size_t to = 0; to < blocks_; ++to) begun[to] = begun[to] || after[to];
        }
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            const std::size_t b = block_[s];
            if (!begun[b] || !f_.body[s].value || !has_call(*f_.body[s].value)) continue;
            const auto in_block = [&](std::size_t from, std::size_t to, bool only_reads) {
                for (std::size_t i = from; i < to; ++i)
                    if (block_[i] == b && f_.body[i].value && (reads(*f_.body[i].value, v) || (!only_reads && gives(*f_.body[i].value, v)))) return true;
                return false;
            };
            // (what this very call gives it comes after the call, when no other way brings another value)
            const Node& e = *f_.body[s].value;
            if (e.op == Op::Assign && e.a->op == Op::LocalAddress && variable(e.a->local) == v && !in_block(0, s, false) &&
                (static_cast<std::size_t>(e.a->local) != v || !wanted_[0][v]))
                continue;
            if (in_block(s + 1, f_.body.size(), true) || std::ranges::any_of(next_[b], [&](std::size_t to) { return wanted_[to][v]; })) return true;
        }
        return false;
    }
    bool gives(const Node& e, std::size_t v) const {
        if ((e.op == Op::Assign || e.op == Op::Update) && e.a->op == Op::LocalAddress && variable(e.a->local) == v) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && gives(*k, v)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return gives(*k, v); });
    }
    bool is_word_variable(std::size_t v) const { return out_.variable[v] == static_cast<int>(v) && f_.locals[v].size == 2 && !f_.locals[v].is_record; }
    int words_in(std::size_t block) const {
        int n = 0;
        for (std::size_t v = 0; v < count_; ++v)
            if (is_word_variable(v) && used_[block][v] && std::ranges::any_of(reads_, [&](const std::vector<int>& r) { return r[v] > 0; })) ++n;
        return n;
    }
    // Two ways meet again, and nothing is a loop.
    bool ways_meet() const {
        bool meet = false;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            if (f_.body[s].kind != Step::Kind::Label) continue;
            int ways = 0;
            for (std::size_t from = 0; from < f_.body.size(); ++from) {
                const Step& step = f_.body[from];
                const bool leads = (step.kind != Step::Kind::Label && step.label == f_.body[s].label) || std::ranges::any_of(step.cases, [&](const Case& c) { return c.label == f_.body[s].label; });
                if (leads && from > s) return false;
                ways += leads;
            }
            if (s > 0) {
                const Step::Kind above = f_.body[s - 1].kind;
                ways += above != Step::Kind::Jump && above != Step::Kind::Return && above != Step::Kind::Switch;
            }
            meet = meet || ways > 1;
        }
        return meet;
    }
    // The pieces of code from the first to the last that has to do with the variable.
    std::pair<std::size_t, std::size_t> stretch(std::size_t v) const {
        std::pair<std::size_t, std::size_t> out{blocks_, 0};
        for (std::size_t b = 0; b < blocks_; ++b)
            if (used_[b][v]) out = {std::min(out.first, b), b};
        return out;
    }
    int times_given(std::size_t v) const {
        return static_cast<int>(std::ranges::count_if(f_.body, [&](const Step& s) { return s.value && gives(*s.value, v); }));
    }
    bool held_result(std::size_t v) const { return is_result(v) && is_held(v); }
    // A parameter read in several pieces of code, one of which works out with it a result that is then held: that result.
    std::optional<std::size_t> with_held(std::size_t p) const {
        if (!is_word_variable(p) || !on_stack(p) || times_given(p) > 0 || is_held(p)) return std::nullopt;
        if (std::ranges::count_if(reads_, [&](const std::vector<int>& r) { return r[p] > 0; }) < 2) return std::nullopt;
        for (const Step& s : f_.body) {
            if (!s.value || !reads(*s.value, p)) continue;
            for (std::size_t v = 0; v < count_; ++v)
                if (gives(*s.value, v) && held_result(v)) return v;
        }
        return std::nullopt;
    }
    // Such a parameter has its register first when it is the only one that is read, or when the result is the low word of a long.
    void put_beside_results() {
        std::size_t read = 0;
        for (std::size_t v = 0; v < count_; ++v)
            if (on_stack(v) && std::ranges::any_of(reads_, [&](const std::vector<int>& r) { return r[v] > 0; })) ++read;
        for (std::size_t p = 0; p < count_; ++p) {
            const auto v = with_held(p);
            if (v && (read == 1 || f_.locals[*v].room > 0) && out_.place[p] > out_.place[*v]) std::swap(out_.place[p], out_.place[*v]);
        }
    }
    bool is_result(std::size_t v) const {
        if (!is_word_variable(v) || f_.locals[v].arrives() || times_given(v) != 1) return false;
        return std::ranges::any_of(f_.body, [&](const Step& s) { return s.value && gives(*s.value, v) && has_call(*s.value); });
    }
    // Three variables or more for two registers, where ways meet again: one that goes on over a call to another piece of code has a register only
    // when it is read after a call inside a piece that has no more than two of them.
    bool crowded_out(std::size_t v) const { return f_.locals[v].room > 0 ? !held_result(v) : is_crowded(v) && is_held(v); }
    bool is_crowded(std::size_t v) const {
        if (!is_word_variable(v) || f_.locals[v].arrives() != f_.locals[v].parameter || f_.locals[v].passed >= 0 || !ways_meet()) return false;
        if (times_given(v) != (f_.locals[v].parameter ? 0 : 1)) return false;
        int all = 0;
        const std::size_t to = stretch(v).second;
        for (std::size_t x = 0; x < count_; ++x) {
            if (!is_word_variable(x)) continue;
            const auto [first, last] = stretch(x);
            int reads = 0;
            for (std::size_t b = 0; b < blocks_; ++b) reads += reads_[b][x];
            const bool beside = x != v && first == last && reads > 1;   // (it has a register of its own there)
            if (reads > 0 && !beside && first <= to) ++all;   // (what comes only after it is no matter)
        }
        if (all < 3 || std::ranges::count_if(used_, [&](const Bits& u) { return u[v]; }) < 2) return false;
        std::size_t block = blocks_;
        bool called = false;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            if (block_[s] != block) called = false;
            block = block_[s];
            if (!f_.body[s].value) continue;
            if (called && reads(*f_.body[s].value, v) && words_in(block) < 3) return false;
            called = called || has_call(*f_.body[s].value);
        }
        return true;
    }
    // Whether something is read after a call made in the same step: beside it, not as an argument.
    bool reads_beside_call(const Node& e, std::size_t v) const {
        if (e.op == Op::Call || !has_call(e)) return false;
        const auto outside = [&](const auto& self, const Node& n) -> bool {
            if (n.op == Op::Call) return false;
            if ((n.op == Op::Load || n.op == Op::Update) && n.a->op == Op::LocalAddress && variable(n.a->local) == v) return true;
            return (n.a && self(self, *n.a)) || (n.b && self(self, *n.b)) || (n.c && self(self, *n.c));
        };
        return outside(outside, e);
    }
    // The words that one block, and no other, has to do with; none when one of them is wanted elsewhere too.
    std::vector<std::size_t> words_of_block_alone(std::size_t block) const {
        std::vector<std::size_t> words;
        for (std::size_t v = 0; v < count_; ++v) {
            if (!is_word_variable(v) || reads_[block][v] == 0) continue;
            if (std::ranges::count_if(used_, [&](const Bits& u) { return u[v]; }) != 1 || f_.locals[v].passed >= 0 || f_.locals[v].stays || depth_[block] > 0) return {};
            words.push_back(v);
        }
        return words;
    }
    // Those of a block's words that are wanted after a call by which they have been met, the one that has its turn first in front.
    std::vector<std::size_t> kept_in_block(std::size_t block, const std::vector<std::size_t>& words) const {
        std::vector<std::size_t> kept;
        for (const std::size_t v : words) {
            bool met = false, called = false, found = false;
            for (std::size_t s = 0; s < f_.body.size(); ++s) {
                if (block_[s] != block || !f_.body[s].value) continue;
                const Node& e = *f_.body[s].value;
                if (called && reads(e, v)) found = true;
                met = met || reads(e, v) || gives(e, v);
                called = called || (met && has_call(e));
                if (reads_beside_call(e, v) && reads_[block][v] > 1) found = true;
            }
            if (found) kept.push_back(v);
        }
        std::ranges::sort(kept, [&](std::size_t x, std::size_t y) { return out_.place[x] < out_.place[y]; });
        return kept;
    }
    // One block's words: the first has SI and the second DI. When there are just three and the first call has met them all, the last that is kept
    // stays in the frame.
    void share_out_blocks() {
        out_.in_di.assign(count_, false);
        for (std::size_t block = 0; block < blocks_; ++block) {
            const std::vector<std::size_t> words = words_of_block_alone(block);
            const std::vector<std::size_t> kept = kept_in_block(block, words);
            if (kept.empty()) continue;
            std::size_t first_call = 0;
            while (first_call < f_.body.size() && (block_[first_call] != block || !f_.body[first_call].value || !has_call(*f_.body[first_call].value))) ++first_call;
            const bool all_met = std::ranges::all_of(words, [&](std::size_t v) {
                for (std::size_t s = 0; s <= first_call && s < f_.body.size(); ++s)
                    if (f_.body[s].value && (reads(*f_.body[s].value, v) || gives(*f_.body[s].value, v))) return true;
                return false;
            });
            // (a call that is another one's argument comes before the rest of those are pushed)
            const auto nested = [](const auto& self, const Node& e) -> bool {
                if (e.op == Op::Call && std::ranges::any_of(e.arguments, [](const Node* k) { return has_call(*k); })) return true;
                return (e.a && self(self, *e.a)) || (e.b && self(self, *e.b)) || (e.c && self(self, *e.c));
            };
            const bool one_call = first_call < f_.body.size() && !nested(nested, *f_.body[first_call].value);
            const std::size_t places = std::min<std::size_t>(2, words.size() == 3 && all_met && one_call ? kept.size() - 1 : kept.size());
            for (std::size_t i = places; i < kept.size(); ++i) out_.crowded_out[kept[i]] = true;
            if (places == 2) out_.in_di[kept[1]] = true;
        }
    }
    bool on_stack(std::size_t v) const { return f_.locals[v].parameter && f_.locals[v].passed < 0 && out_.variable[v] == static_cast<int>(v); }
    int beside(std::size_t v) const {
        int most = 0;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            const std::vector<int>& reads = reads_[block_[s]];
            if (!f_.body[s].value || !has_call(*f_.body[s].value) || reads[v] == 0) continue;
            int others = 0;
            for (std::size_t l = 0; l < count_; ++l)
                if (l != v && on_stack(l) && reads[l] > 0) ++others;
            most = std::max(most, others);
        }
        return most;
    }
    // Of the parameters that one block with a call reads, two find a place: the last two, and none when they are four or more.
    // `if (x) v = a; else v = b;` and nothing more in either, with v read straight after them.
    bool is_choice(std::size_t v) const {
        const auto gives_it = [&](std::size_t s) {
            const Step& step = f_.body[s];
            if (step.kind != Step::Kind::Evaluate || !step.value || step.value->op != Op::Assign || step.value->a->op != Op::LocalAddress || step.value->a->local != static_cast<int>(v)) return false;
            return step.value->b->op != Op::Load || step.value->b->a->op != Op::LocalAddress;   // (not another variable, which has a register)
        };
        for (std::size_t s = 0; s + 5 < f_.body.size(); ++s) {
            const Step &test = f_.body[s], &over = f_.body[s + 2], &second = f_.body[s + 3], &end = f_.body[s + 5];
            if (test.kind != Step::Kind::Branch || !gives_it(s + 1) || over.kind != Step::Kind::Jump || second.kind != Step::Kind::Label || second.label != test.label || !gives_it(s + 4) ||
                end.kind != Step::Kind::Label || end.label != over.label)
                continue;
            for (std::size_t r = s + 6; r < f_.body.size() && f_.body[r].kind != Step::Kind::Label; ++r) {
                if (f_.body[r].value && has_call(*f_.body[r].value) && reads(*f_.body[r].value, v)) return true;
                if (f_.body[r].kind != Step::Kind::Evaluate) break;
            }
        }
        return false;
    }
    // What one block gives a variable and another passes on.
    // What a piece of code does that makes Microsoft C 8 keep an address out of BX: it reads a byte, stores two, or stores one after 4 bytes.
    struct Bytes {
        int uses = 0;   // of the variable
        int stores = 0;
        bool wide = false, enough = false;
    };
    void look_for_bytes(const Node& e, std::size_t v, Bytes& found) const {
        if ((e.op == Op::Load || e.op == Op::Update) && e.a->op == Op::LocalAddress && variable(e.a->local) == v) ++found.uses;
        const bool is_part = e.op == Op::AndAnd || e.op == Op::OrOr || e.op == Op::Choose;   // (only the first part is always worked out)
        for (const Node* k : {static_cast<const Node*>(e.b), static_cast<const Node*>(e.c)})
            if (k && !is_part) look_for_bytes(*k, v, found);
        if (e.a) look_for_bytes(*e.a, v, found);
        for (const Node* k : e.arguments) look_for_bytes(*k, v, found);
        if (e.op == Op::Load && size_of(e.type) == 1 && !e.is_narrowed) found.enough = true;
        if (e.op != Op::Assign && e.op != Op::Update) return;
        if (size_of(e.type) == 4 && e.a->op != Op::LocalAddress) found.wide = true;
        if (size_of(e.type) == 1 && e.a->op != Op::LocalAddress && (++found.stores > 1 || found.wide)) found.enough = true;
    }
    bool near_bytes(std::size_t v) const {
        if (!f_.locals[v].parameter || f_.locals[v].size != 2 || f_.locals[v].is_record) return false;
        std::vector<Bytes> of(blocks_);
        for (std::size_t s = 0; s < f_.body.size(); ++s)
            if (f_.body[s].value) look_for_bytes(*f_.body[s].value, v, of[block_[s]]);
        return std::ranges::any_of(of, [](const Bytes& found) { return found.uses > 1 && found.enough; });
    }
    Crowd crowd_of_own(std::size_t v) const {
        if (f_.locals[v].size != 2 || f_.locals[v].arrives() || f_.locals[v].is_record || f_.locals[v].home >= 0) return Crowd::No;
        bool passed = false, carried = false;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            if (!f_.body[s].value) continue;
            const Node& e = *f_.body[s].value;
            if (e.op == Op::Assign && e.a->op == Op::LocalAddress && e.a->local == static_cast<int>(v) && has_call(*e.b)) return Crowd::No;
            if (reads(e, v) && !given_[block_[s]][v]) {
                carried = true;
                passed = passed || has_call(e);
            }
        }
        if (!carried || !passed) return Crowd::No;
        return is_choice(v) ? Crowd::Held : Crowd::Room;
    }
    Crowd crowd(std::size_t v) const {
        if (!f_.locals[v].parameter) return crowd_of_own(v);
        if (!on_stack(v) || f_.locals[v].size != 2 || std::ranges::count_if(used_, [&](const Bits& u) { return u[v]; }) < 2) return Crowd::No;
        if (f_.locals[v].stays || std::ranges::none_of(given_, [&](const Bits& g) { return g[v]; })) return Crowd::No;
        if (is_held(v)) return Crowd::Held;
        // (what a call gives is in AX, and passed on from there)
        const bool from_call = std::ranges::any_of(f_.body, [&](const Step& s) {
            return s.value && s.value->op == Op::Assign && s.value->a->op == Op::LocalAddress && variable(s.value->a->local) == v && has_call(*s.value->b);
        });
        if (from_call) return Crowd::No;
        Crowd out = Crowd::No;
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            const std::size_t b = block_[s];
            if (!f_.body[s].value || !has_call(*f_.body[s].value) || reads_[b][v] == 0) continue;
            int all = 0, after = 0;
            for (std::size_t l = 0; l < count_; ++l) {
                if (!on_stack(l) || reads_[b][l] == 0) continue;
                ++all;
                if (f_.locals[l].offset > f_.locals[v].offset) ++after;
            }
            if (all > 3 || after > 1) return Crowd::Full;
            out = Crowd::Room;
        }
        return out;
    }
    void put_in_order() {
        std::vector<std::size_t> all;
        for (std::size_t v = 0; v < count_; ++v)
            if (out_.variable[v] == static_cast<int>(v) && seen_[v] >= 0) all.push_back(v);
        // more than there are registers for: of two worth the same the one that comes first in the code goes first, else the one that comes last
        bool crowded = std::ranges::count_if(all, [&](std::size_t v) { return f_.locals[v].size == 2 && is_kept(v); }) > 2;
        for (std::size_t block = 0; block < blocks_; ++block) crowded = crowded || words_of_block_alone(block).size() > 2;
        std::ranges::stable_sort(all, [&](std::size_t x, std::size_t y) {
            for (int d = deepest_; d >= 0; --d) {
                const int a = worth(x, d), b = worth(y, d);
                if (a != b) return a > b;
                if (a > 0) break;   // (what is used in a loop is judged by that alone)
            }
            return crowded ? seen_[x] < seen_[y] : seen_[x] > seen_[y];
        });
        out_.place.assign(count_, static_cast<int>(count_));
        for (std::size_t i = 0; i < all.size(); ++i) out_.place[all[i]] = static_cast<int>(i);
    }

    const Function& f_;
    std::size_t count_;
    Kept out_;
    std::size_t blocks_ = 0, now_ = 0;
    std::vector<std::size_t> block_;   // of each step
    std::vector<std::vector<std::size_t>> next_;   // the blocks after each
    std::vector<int> depth_;
    int deepest_ = 0;
    std::vector<std::vector<int>> reads_;
    std::vector<Bits> used_, given_, needed_, wanted_, live_;   // of each block, the variables; live_: wanted at its start, or used in it
    std::vector<int> seen_;            // the order in which the variables are first met
    int order_ = 0;
    bool from_ax_ = false;
};

}  // namespace

void copy_for_loops(Function& function) {
    // (a new tree: the test before a loop and the one in it are the same nodes)
    const auto renamed = [&](const auto& self, const Node& e, int from, int to) -> Node* {
        Node* n = function.make(e.op, e.type);
        *n = e;
        if (n->op == Op::LocalAddress && n->local == from) n->local = to;
        for (Node** k : {&n->a, &n->b, &n->c})
            if (*k) *k = self(self, **k, from, to);
        for (Node*& k : n->arguments) k = self(self, *k, from, to);
        return n;
    };
    auto copies = Finder(function).copies();
    std::ranges::sort(copies, [](const auto& a, const auto& b) { return a.from != b.from ? a.from > b.from : a.local < b.local; });   // (the last loop first: the places of the others stay)
    for (const auto& loop : copies) {
        const int copy = static_cast<int>(function.locals.size());
        Local own = function.locals[static_cast<std::size_t>(loop.local)];
        function.locals[static_cast<std::size_t>(loop.local)].stays = true;
        own.parameter = own.stays = false;
        own.home = loop.local;
        function.locals.push_back(own);
        for (std::size_t s = loop.from; s <= loop.to; ++s)
            if (function.body[s].value) function.body[s].value = renamed(renamed, *function.body[s].value, loop.local, copy);
        const Type type = own.type;
        const auto address = [&](int local) {
            Node* a = function.make(Op::LocalAddress, Type::U16);
            a->local = local;
            return a;
        };
        Node* value = function.make(Op::Load, type);
        value->a = address(loop.local);
        Node* given = function.make(Op::Assign, type);
        given->a = address(copy);
        given->b = value;
        Step load;
        load.kind = Step::Kind::Evaluate;
        load.value = given;
        function.body.insert(function.body.begin() + static_cast<std::ptrdiff_t>(loop.from), load);
    }
}

Kept kept_over_calls(const Function& function) { return Finder(function).run(); }

}  // namespace cb::build::codegen16
