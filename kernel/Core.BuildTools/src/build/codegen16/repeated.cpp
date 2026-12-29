#include "build/codegen16/repeated.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

// One place in the tree where a value is worked out.
struct Place {
    Node** at;
    std::size_t step;
    bool always;    // not only when a condition holds
    bool address;   // a pointer from memory, that something is reached through
};

class Sharer {
public:
    explicit Sharer(Function& f) : f_(f), exposed_(f.locals.size(), false) {}

    void run() {
        for (std::size_t l = 0; l < f_.locals.size(); ++l) exposed_[l] = f_.locals[l].is_volatile || f_.locals[l].is_record;
        for (Step& s : f_.body)
            if (s.value) s.value = copy(*s.value);   // (a loop's test and the one in front of it are the same tree)
        for (const Step& s : f_.body)
            if (s.value) find_exposed(*s.value);
        for (std::size_t from = 0; from < f_.body.size();) {
            std::size_t to = from;
            while (to < f_.body.size() && f_.body[to].kind == Step::Kind::Evaluate) ++to;
            // (what ends the piece works something out in it too)
            if (to < f_.body.size() && f_.body[to].kind != Step::Kind::Label) ++to;
            for (int n = 0; n < 20; ++n) {
                const std::size_t added = share_one(from, to);
                if (added == 0) break;
                to += added - 1;
            }
            from = std::max(to, from + 1);
        }
    }

private:
    Node* copy(const Node& e) {
        Node* n = f_.make(e.op, e.type);
        *n = e;
        for (Node** k : {&n->a, &n->b, &n->c})
            if (*k) *k = copy(**k);
        for (Node*& k : n->arguments) k = copy(*k);
        return n;
    }
    static bool is_direct(const Node& address) { return address.op == Op::LocalAddress; }
    // The locals whose address is used for more than reading or changing them.
    void find_exposed(const Node& e) {
        const Node* a = e.a;
        if ((e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update) && is_direct(*a)) {
            if (a->value != 0 || size_of(e.type) != f_.locals[static_cast<std::size_t>(a->local)].size) exposed_[static_cast<std::size_t>(a->local)] = true;
            a = nullptr;
        }
        if (e.op == Op::LocalAddress) exposed_[static_cast<std::size_t>(e.local)] = true;
        for (const Node* k : {a, static_cast<const Node*>(e.b), static_cast<const Node*>(e.c)})
            if (k) find_exposed(*k);
        for (const Node* k : e.arguments) find_exposed(*k);
    }

    static bool is_worked_out(Op op) { return op == Op::Negate || op == Op::Complement || (op >= Op::Add && op <= Op::Shr); }
    // Nothing but locals and numbers go in.
    bool is_plain(const Node& e) const {
        if (e.op == Op::Constant) return true;
        if (e.op == Op::Load) return is_direct(*e.a) && !e.is_volatile && !exposed_[static_cast<std::size_t>(e.a->local)];
        if (e.op != Op::Cast && !is_worked_out(e.op)) return false;
        return is_plain(*e.a) && (!e.b || is_plain(*e.b));
    }
    // A near pointer that is itself reached through one: `p->q`.
    bool is_pointer(const Node& e) const {
        if (e.op != Op::Load || e.is_volatile || e.type != Type::U16) return false;
        const Node* a = e.a;
        while (a->op == Op::Add && a->b->op == Op::Constant) a = a->a;
        return a->op == Op::Load && is_plain(*a);
    }

    void places(Node*& e, std::size_t step, bool always, bool address, std::vector<Place>& out) {
        if (address) {
            if (e->op == Op::Add) {
                places(e->a, step, always, true, out);
                Node** by = &e->b;   // (a number added to an index is part of the address)
                while ((*by)->op == Op::Add && (*by)->b->op == Op::Constant) by = &(*by)->a;
                places(*by, step, always, false, out);
                return;
            }
            if (is_pointer(*e)) out.push_back({&e, step, always, true});
        } else if (size_of(e->type) == 2 && is_worked_out(e->op) && is_plain(*e)) out.push_back({&e, step, always, false});
        const bool reaches = e->op == Op::Load || e->op == Op::Assign || e->op == Op::Update;
        const bool part = e->op == Op::AndAnd || e->op == Op::OrOr || e->op == Op::Choose;
        if (e->a) places(e->a, step, always, reaches && size_of(e->a->type) == 2, out);
        for (Node** k : {&e->b, &e->c})
            if (*k) places(*k, step, always && !part, false, out);
        for (Node*& k : e->arguments) places(k, step, always, false, out);
    }

    static bool reads(const Node& e, int local) {
        if (e.op == Op::LocalAddress && e.local == local) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && reads(*k, local)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return reads(*k, local); });
    }
    // Whether working `e` out may change what `kept` gives. `inside`: a store that `e` itself is comes too late to matter.
    bool changes(const Node& e, const Node& kept, bool inside) const {
        if ((e.op == Op::Assign || e.op == Op::Update) && !inside && stores_into(e, kept)) return true;
        if (kept.op == Op::Load && (e.op == Op::Call || e.op == Op::Copy || e.op == Op::Fill || e.op == Op::Move || e.op == Op::FloatStep)) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && changes(*k, kept, false)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return changes(*k, kept, false); });
    }
    bool stores_into(const Node& e, const Node& kept) const {
        const Node* a = e.a;
        while (a->op == Op::Add && a->b->op == Op::Constant) a = a->a;
        if (is_direct(*a)) return reads(kept, a->local) || (kept.op == Op::Load && exposed_[static_cast<std::size_t>(a->local)]);
        if (kept.op != Op::Load) return false;
        // (with /Os beside /Oe only a store of what the pointer leads to was seen to be passed over)
        if (a->op == Op::GlobalAddress && f_.reads_pointers_once && (!f_.favour_size || has(*e.b, kept))) return false;
        if (same_tree(*a, kept)) return false;   // through the pointer itself
        const Node* base = kept.a;
        const auto at = [](const Node* n, const Node*& of) {
            std::int32_t sum = 0;
            for (of = n; of->op == Op::Add && of->b->op == Op::Constant; of = of->a) sum += of->b->value;
            return sum;
        };
        const Node* of = nullptr;
        const std::int32_t from = at(base, of), to = at(e.a, a);
        return !same_tree(*a, *of) || (to < from + 2 && from < to + size_of(e.type));
    }

    static bool has(const Node& e, const Node& part) {
        if (same_tree(e, part)) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && has(*k, part)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return has(*k, part); });
    }
    static int weight(const Node& e) {
        int n = 1;
        for (const Node* k : {e.a, e.b, e.c})
            if (k) n += weight(*k);
        return n;
    }

    // Shares one value of the steps from `from` up to `to`; the number of steps there are more, and one: 0 when there is nothing to share.
    std::size_t share_one(std::size_t from, std::size_t to) {
        std::vector<Place> all;
        for (std::size_t s = from; s < to; ++s)
            if (f_.body[s].value) places(f_.body[s].value, s, true, false, all);
        std::vector<std::size_t> best;
        int most = 0;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const Node& kept = **all[i].at;
            if (!all[i].always || weight(kept) <= most || (all[i].address && has_pointer_)) continue;
            std::vector<std::size_t> same{i};
            std::size_t step = all[i].step;
            bool holds = !changes(*f_.body[step].value, kept, true);
            for (std::size_t j = i + 1; j < all.size() && holds; ++j) {
                for (; step < all[j].step && holds; ++step) holds = !changes(*f_.body[step].value, kept, false) && !changes(*f_.body[step + 1].value, kept, true);
                if (holds && all[j].address == all[i].address && same_tree(kept, **all[j].at)) same.push_back(j);
            }
            if (same.size() < 2) continue;
            most = weight(kept);
            best = std::move(same);
        }
        if (best.empty()) return 0;
        const Place first = all[best.front()];
        Node* const value = *first.at;
        const int local = static_cast<int>(f_.locals.size());
        Local& l = f_.locals.emplace_back();
        l.type = value->type;
        l.shared = first.address ? Local::Shared::Pointer : Local::Shared::Value;
        exposed_.push_back(false);
        if (first.address) has_pointer_ = true;
        const auto place = [&] {
            Node* a = f_.make(Op::LocalAddress, Type::U16);
            a->local = local;
            return a;
        };
        Node* give = f_.make(Op::Assign, value->type);
        give->a = place();
        give->b = value;
        const bool alone = all[best[1]].step != first.step;
        for (const std::size_t n : best) {
            Node* load = f_.make(Op::Load, value->type);
            load->a = place();
            *all[n].at = load;
        }
        if (alone) {
            *first.at = give;
            return 1;
        }
        Step step;
        step.value = give;
        f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(first.step), step);
        return 2;
    }

    Function& f_;
    std::vector<bool> exposed_;
    bool has_pointer_ = false;   // (there is one register for them)
};

}  // namespace

void share_repeated(Function& function) { Sharer(function).run(); }

}  // namespace cb::build::codegen16
