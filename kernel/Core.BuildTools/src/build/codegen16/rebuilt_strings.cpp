#include "build/codegen16/rebuilt_strings.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "build/codegen16/simplify.hpp"

namespace cb::build::codegen16 {

namespace {

bool is_word(Type t) { return size_of(t) == 2; }
bool is_number(const Node& e, std::int32_t n) { return e.op == Op::Constant && static_cast<std::int16_t>(e.value) == n; }
const Node& bare(const Node& e) { return e.op == Op::Cast && size_of(e.type) == size_of(e.a->type) ? bare(*e.a) : e; }
// The variable that is read whole, or -1.
int read_of(const Node& e) {
    const Node& x = bare(e);
    return x.op == Op::Load && !x.is_volatile && x.a->op == Op::LocalAddress && x.a->value == 0 ? x.a->local : -1;
}
int given_by(const Step& s) {
    return s.kind == Step::Kind::Evaluate && s.value && s.value->op == Op::Assign && s.value->a->op == Op::LocalAddress && s.value->a->value == 0 ? s.value->a->local : -1;
}
bool mentions(const Node& e, int local) {
    if (e.op == Op::LocalAddress && e.local == local) return true;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && mentions(*k, local)) return true;
    return std::ranges::any_of(e.arguments, [&](const Node* k) { return mentions(*k, local); });
}
// Whether the variable's address is used otherwise than to read or change it there.
bool lends(const Node& e, int local) {
    const bool direct = (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update) && e.a->op == Op::LocalAddress;
    if (e.op == Op::LocalAddress && e.local == local) return true;
    if (e.a && !direct && lends(*e.a, local)) return true;
    for (const Node* k : {e.b, e.c})
        if (k && lends(*k, local)) return true;
    return std::ranges::any_of(e.arguments, [&](const Node* k) { return lends(*k, local); });
}

// `for (i = n; i != 0; i--) { a = MK_FP(s, p); p = p + size; ... *a = value; }`
struct Loop {
    std::size_t first = 0, last = 0;   // its steps, with the test in front of it
    bool is_guarded = false;           // that test is there: it may be done 0 times
    int counter = -1, to = -1, from = -1;   // variables: the count, and the two that move along. No `from`: it fills
    int size = 0;
    const Node* to_segment = nullptr;
    const Node* from_segment = nullptr;
    const Node* value = nullptr;
};

class Rebuilder {
public:
    explicit Rebuilder(Function& f) : f_(f) {}

    void run() {
        for (std::size_t s = 0; s < f_.body.size(); ++s) {
            if (f_.body[s].kind != Step::Kind::Label) continue;
            const std::optional<Loop> one = loop_at(s);
            if (!one) {
                scan_at(s);
                continue;
            }
            std::vector<Step> instead;
            const std::size_t first = one->first;
            std::size_t last = one->last;
            if (const auto two = rest_of(*one)) {
                last = two->first.last;
                instead = steps(two->first, *two->second, true, {one->counter});
            } else {
                Node* const count = count_of(*one);
                if (count) instead = steps(*one, *count, false, {});
            }
            if (instead.empty()) continue;
            f_.body.erase(at(first), at(last + 1));
            f_.body.insert(at(first), instead.begin(), instead.end());
            std::erase_if(f_.body, [&](const Step& x) { return x.kind == Step::Kind::Label && ways_to(x.label) == 0; });
            s = first;
        }
    }

private:
    std::vector<Step>::iterator at(std::size_t s) { return f_.body.begin() + static_cast<std::ptrdiff_t>(s); }

    std::ptrdiff_t ways_to(int label) const {
        std::ptrdiff_t ways = 0;
        for (const Step& s : f_.body) {
            if (s.kind != Step::Kind::Label && s.label == label) ++ways;
            ways += std::ranges::count_if(s.cases, [&](const Case& c) { return c.label == label; });
        }
        return ways;
    }
    std::size_t place_of(int label) const {
        return static_cast<std::size_t>(std::ranges::find_if(f_.body, [&](const Step& s) { return s.kind == Step::Kind::Label && s.label == label; }) - f_.body.begin());
    }
    // A variable that only its own name reaches.
    bool is_private(int local) const {
        const Local& l = f_.locals[static_cast<std::size_t>(local)];
        return !l.is_volatile && !l.is_record && std::ranges::none_of(f_.body, [&](const Step& s) { return s.value && lends(*s.value, local); });
    }
    // Whether what the variable holds behind this step is read on some way from there.
    bool is_read_after(std::size_t step, int local) const {
        std::vector<bool> seen(f_.body.size() + 1, false);
        std::vector<std::size_t> open;
        const auto go = [&](std::size_t to) {
            if (to < f_.body.size() && !seen[to]) {
                seen[to] = true;
                open.push_back(to);
            }
        };
        const auto leave = [&](std::size_t from) {
            const Step& s = f_.body[from];
            if (s.kind == Step::Kind::Jump || s.kind == Step::Kind::Branch || s.kind == Step::Kind::Switch)
                if (s.label >= 0) go(place_of(s.label));
            for (const Case& c : s.cases) go(place_of(c.label));
            if (s.kind != Step::Kind::Jump && s.kind != Step::Kind::Return) go(from + 1);
        };
        leave(step);
        while (!open.empty()) {
            const std::size_t s = open.back();
            open.pop_back();
            const Node* const e = f_.body[s].value;
            if (given_by(f_.body[s]) == local && size_of(e->type) == f_.locals[static_cast<std::size_t>(local)].size) {
                if (mentions(*e->b, local)) return true;
                continue;
            }
            if (e && mentions(*e, local)) return true;
            leave(s);
        }
        return false;
    }

    // It is the same every time round, wherever the loop stores.
    bool stays(const Node& e, const Loop& l, const std::vector<int>& given) const {
        if (e.op == Op::Constant || e.op == Op::SegmentRegister || e.op == Op::SegmentOf) return true;
        if (e.op == Op::Cast) return stays(*e.a, l, given);
        if (e.op != Op::Load || e.is_volatile || e.a->op != Op::LocalAddress) return false;
        const int local = e.a->local;
        return local != l.counter && local != l.to && local != l.from && std::ranges::find(given, local) == given.end() && is_private(local);
    }

    // `p = p + 2`
    static std::optional<std::pair<int, std::int32_t>> step_of(const Step& s) {
        if (s.kind != Step::Kind::Evaluate || !s.value) return std::nullopt;
        const Node& e = *s.value;
        if (e.op != Op::Update || e.is_volatile || !is_word(e.type) || e.a->op != Op::LocalAddress || e.a->value != 0 || e.b->op != Op::Constant || (e.binary != Op::Add && e.binary != Op::Sub)) return std::nullopt;
        return std::pair{e.a->local, static_cast<std::int32_t>(static_cast<std::int16_t>(e.binary == Op::Add ? e.b->value : -e.b->value))};
    }

    std::optional<Loop> loop_at(std::size_t top) const {
        const std::vector<Step>& body = f_.body;
        // an address: of a variable that holds it (none: written out in the store), the segment, and the variable that moves along
        struct Address {
            int held = -1;
            const Node* segment = nullptr;
            int moves = -1;
            std::int32_t by = 0;
        };
        std::vector<Address> addresses;
        const auto address = [&](const Node& e) -> std::optional<Address> {
            if (const int held = read_of(e); held >= 0) {
                const auto a = std::ranges::find_if(addresses, [&](const Address& x) { return x.held == held; });
                return a == addresses.end() ? std::nullopt : std::optional(*a);
            }
            const Node& far = bare(e);
            if (far.op != Op::MakeFar) return std::nullopt;
            const int moves = read_of(*far.b);
            return moves < 0 ? std::nullopt : std::optional(Address{-1, far.a, moves, 0});
        };
        const Node* store = nullptr;
        std::size_t s = top + 1;
        for (; s < body.size(); ++s) {
            const Step& x = body[s];
            if (x.kind != Step::Kind::Evaluate || !x.value) break;
            if (const auto step = step_of(x)) {
                if (step->second == -1 && s + 1 < body.size() && body[s + 1].kind == Step::Kind::Branch) break;
                const auto a = std::ranges::find_if(addresses, [&](const Address& y) { return y.moves == step->first; });
                if (store || a == addresses.end() || a->by != 0) return std::nullopt;
                a->by = step->second;
            } else if (const int held = given_by(x); held >= 0) {
                const auto a = address(*x.value->b);
                if (store || x.value->type != Type::Far || x.value->is_volatile || !a || a->held >= 0) return std::nullopt;
                if (std::ranges::any_of(addresses, [&](const Address& y) { return y.held == held || y.moves == a->moves; })) return std::nullopt;
                addresses.push_back({held, a->segment, a->moves, 0});
            } else if (x.value->op == Op::Assign && !store) store = x.value;
            else return std::nullopt;
        }
        if (!store || store->is_volatile || s + 1 >= body.size() || (size_of(store->type) != 1 && !is_word(store->type))) return std::nullopt;
        const Step& again = body[s + 1];
        Loop l;
        l.size = size_of(store->type);
        l.last = s + 1;
        l.counter = step_of(body[s])->first;
        if (again.kind != Step::Kind::Branch || !again.when || again.label != body[top].label || !again.value || read_of(*again.value) != l.counter || ways_to(again.label) != 1) return std::nullopt;

        const auto to = address(*store->a);
        if (!to || to->held < 0 || to->by != l.size) return std::nullopt;
        l.to = to->moves;
        l.to_segment = to->segment;
        std::size_t used = 1;
        if (const Node& v = *store->b; v.op == Op::Load && read_of(v) < 0) {
            const auto from = address(*v.a);
            if (v.is_volatile || size_of(v.type) != l.size || !from || from->held < 0 || from->held == to->held || from->by != l.size) return std::nullopt;
            l.from = from->moves;
            l.from_segment = from->segment;
            ++used;
        } else l.value = &v;
        if (used != addresses.size() || l.counter == l.to || l.counter == l.from) return std::nullopt;

        std::vector<int> given;
        for (const Address& a : addresses) given.push_back(a.held);
        if (!stays(*l.to_segment, l, given) || (l.from_segment && !stays(*l.from_segment, l, given)) || (l.value && !stays(*l.value, l, given))) return std::nullopt;
        for (const int v : {l.counter, l.to, l.from})
            if (v >= 0 && (!is_private(v) || !is_word(f_.locals[static_cast<std::size_t>(v)].type))) return std::nullopt;
        for (const int v : given)
            if (!is_private(v) || is_read_after(l.last, v)) return std::nullopt;

        l.first = top;
        while (l.first > 0 && body[l.first - 1].kind == Step::Kind::Label && ways_to(body[l.first - 1].label) == 0) --l.first;
        if (l.first > 0) {
            const Step& guard = body[l.first - 1];
            const std::size_t behind = l.last + 1;
            const bool goes_past = guard.kind == Step::Kind::Branch && !guard.when && guard.value && read_of(*guard.value) == l.counter && [&] {
                for (std::size_t k = behind; k < body.size() && body[k].kind == Step::Kind::Label; ++k)
                    if (body[k].label == guard.label) return true;
                return false;
            }();
            if (goes_past) {
                l.is_guarded = true;
                --l.first;
            }
        }
        return l;
    }

    Node* load(int local) {
        Node* a = f_.make(Op::LocalAddress, Type::U16);
        a->local = local;
        Node* n = f_.make(Op::Load, Type::U16);
        n->a = a;
        return n;
    }

    // How often it is done, as the counter has it. Null: it may begin with 0, and is done 65536 times then.
    Node* count_of(const Loop& l) {
        if (l.first > 0 && given_by(f_.body[l.first - 1]) == l.counter && f_.body[l.first - 1].value->b->op == Op::Constant) {
            const std::int32_t n = f_.body[l.first - 1].value->b->value & 0xFFFF;
            return n == 0 ? nullptr : f_.constant(Type::U16, n);
        }
        return l.is_guarded ? load(l.counter) : nullptr;
    }

    // Behind a loop on words one for the odd byte: that loop, and the bytes of both. (`i = n >> 1; ... j = n & 1; ...`)
    std::optional<std::pair<Loop, Node*>> rest_of(const Loop& words) {
        if (words.size != 2 || !words.is_guarded || words.first == 0 || given_by(f_.body[words.first - 1]) != words.counter) return std::nullopt;
        const Node& half = bare(*f_.body[words.first - 1].value->b);
        if (half.op != Op::Shr || is_signed(half.type) || !is_number(*half.b, 1)) return std::nullopt;
        const int bytes = read_of(*half.a);
        if (bytes < 0 || bytes == words.counter || bytes == words.to || bytes == words.from || !is_private(bytes) || !is_word(f_.locals[static_cast<std::size_t>(bytes)].type)) return std::nullopt;
        std::size_t s = words.last + 1;
        while (s < f_.body.size() && f_.body[s].kind == Step::Kind::Label) {
            const bool is_ours = f_.body[s].label == f_.body[words.first].label;
            if (ways_to(f_.body[s].label) != (is_ours ? 1 : 0)) return std::nullopt;   // (something else leads here)
            ++s;
        }
        if (s >= f_.body.size() || given_by(f_.body[s]) < 0) return std::nullopt;
        const Node* odd = &bare(*f_.body[s].value->b);
        if (odd->op == Op::Compare && odd->relation == Relation::NotEqual && is_number(*odd->b, 0)) odd = &bare(*odd->a);
        if (odd->op != Op::And || !is_number(*odd->b, 1) || read_of(*odd->a) != bytes) return std::nullopt;
        std::size_t top = s + 1;
        while (top < f_.body.size() && (f_.body[top].kind == Step::Kind::Branch || (f_.body[top].kind == Step::Kind::Label && ways_to(f_.body[top].label) == 0))) ++top;
        if (top >= f_.body.size() || f_.body[top].kind != Step::Kind::Label) return std::nullopt;
        const auto byte = loop_at(top);
        if (!byte || byte->size != 1 || !byte->is_guarded || byte->first != s + 1 || byte->counter != given_by(f_.body[s]) || byte->to != words.to || byte->from != words.from) return std::nullopt;
        if (!same_tree(*byte->to_segment, *words.to_segment) || (words.from >= 0 && !same_tree(*byte->from_segment, *words.from_segment))) return std::nullopt;
        for (const Node* segment : {words.to_segment, words.from_segment})   // (the odd byte's count is given in between)
            if (segment && mentions(*segment, byte->counter)) return std::nullopt;
        if (words.from < 0) {
            const Node &w = *words.value, &b = *byte->value;
            if (w.op != Op::Constant || b.op != Op::Constant || (w.value & 0xFFFF) != (b.value & 0xFF) * 0x101) return std::nullopt;
        }
        return std::pair{*byte, load(bytes)};
    }

    // The string instruction, and what the variables hold behind it where something reads that.
    std::vector<Step> steps(const Loop& l, Node& count, bool by_words, const std::vector<int>& other_counters) {
        std::vector<Step> out;
        const auto put = [&](Node* e) {
            Step s;
            s.value = e;
            out.push_back(s);
        };
        const auto far = [&](const Node& segment, int offset) {
            Node* n = f_.make(Op::MakeFar, Type::Far);
            n->a = f_.make(segment.op, segment.type);
            *n->a = segment;
            n->b = load(offset);
            return n;
        };
        Node* string = f_.make(l.from >= 0 ? Op::Move : Op::Fill, Type::Void);
        string->a = far(*l.to_segment, l.to);
        if (l.from >= 0) {
            string->b = far(*l.from_segment, l.from);
            string->value = l.size;
        } else {
            string->b = f_.make(l.value->op, l.value->type);
            *string->b = *l.value;
        }
        string->c = &count;
        string->by_bytes = l.size == 1 && !by_words;
        put(string);
        for (const int moved : {l.to, l.from}) {
            if (moved < 0 || !is_read_after(l.last, moved)) continue;
            Node* by = &count;
            if (count.op == Op::Constant) by = f_.constant(Type::U16, count.value * l.size);
            else if (l.size == 2) {
                by = f_.make(Op::Shl, Type::U16);
                by->a = &count;
                by->b = f_.constant(Type::U16, 1);
            }
            Node* further = f_.make(Op::Update, Type::U16);
            further->binary = Op::Add;
            further->a = load(moved)->a;
            further->b = by;
            put(further);
        }
        std::vector<int> counters = other_counters;
        counters.push_back(l.counter);
        for (std::size_t i = 0; i < counters.size(); ++i) {
            if (std::ranges::find(counters.begin(), counters.begin() + static_cast<std::ptrdiff_t>(i), counters[i]) != counters.begin() + static_cast<std::ptrdiff_t>(i)) continue;
            if (!is_read_after(l.last, counters[i])) continue;
            Node* nothing = f_.make(Op::Assign, Type::U16);
            nothing->a = load(counters[i])->a;
            nothing->b = f_.constant(Type::U16, 0);
            put(nothing);
        }
        return out;
    }

    // `n = 0xFFFF; do { if (n == 0) break; n--; a = MK_FP(s, p); p++; } while (*a != 0);`
    void scan_at(std::size_t top) {
        std::vector<Step>& body = f_.body;
        const std::size_t back = top + 5;
        if (back + 1 >= body.size() || body[top + 1].kind != Step::Kind::Branch || body[back].kind != Step::Kind::Branch) return;
        const Step &ends = body[top + 1], &again = body[back];
        const int counter = ends.value ? read_of(*ends.value) : -1;
        if (counter < 0 || ends.when || !is_word(ends.value->type) || !again.when || !again.value || again.label != body[top].label || ways_to(again.label) != 1) return;
        const auto down = step_of(body[top + 2]), on = step_of(body[top + 4]);
        const int held = given_by(body[top + 3]);
        if (!down || down->first != counter || down->second != -1 || !on || on->second != 1 || held < 0) return;
        const Node &taken = *body[top + 3].value, &address = bare(*taken.b);
        if (taken.type != Type::Far || taken.is_volatile || address.op != Op::MakeFar || read_of(*address.b) != on->first) return;
        const Node* read = again.value;
        if (read->op == Op::Compare && read->relation == Relation::NotEqual && is_number(*read->b, 0)) read = read->a;
        if (read->op == Op::Cast && size_of(read->a->type) == 1) read = read->a;
        if (read->op != Op::Load || read->is_volatile || size_of(read->type) != 1 || read_of(*read->a) != held) return;
        bool goes_on = false;
        for (std::size_t s = back + 1; s < body.size() && body[s].kind == Step::Kind::Label; ++s) goes_on = goes_on || body[s].label == ends.label;
        Loop l;
        l.counter = counter;
        l.to = on->first;
        if (!goes_on || counter == l.to || !stays(*address.a, l, {held})) return;
        for (const int v : {counter, l.to, held})
            if (!is_private(v)) return;
        for (const int v : {counter, l.to})
            if (!is_word(f_.locals[static_cast<std::size_t>(v)].type)) return;
        if (is_read_after(back, held)) return;
        // the number it starts with
        std::size_t start = top;
        while (start > 0 && body[start - 1].kind == Step::Kind::Evaluate && given_by(body[start - 1]) != counter && !(body[start - 1].value && mentions(*body[start - 1].value, counter))) --start;
        const Node* const first = start > 0 && given_by(body[start - 1]) == counter && body[start - 1].value->b->op == Op::Constant ? body[start - 1].value->b : nullptr;
        const bool moves = is_read_after(back, l.to);
        if (moves && !first) return;

        const std::int32_t most = first ? first->value & 0xFFFF : 0;
        Node* scan = f_.make(Op::Scan, Type::U16);
        scan->a = f_.make(Op::MakeFar, Type::Far);
        scan->a->a = address.a;
        scan->a->b = load(l.to);
        scan->c = first ? f_.constant(Type::U16, most) : load(counter);
        std::vector<Step> instead(1);
        instead[0].value = f_.make(Op::Assign, Type::U16);
        instead[0].value->a = load(counter)->a;
        instead[0].value->b = scan;
        if (moves) {
            Node* read_bytes = f_.make(most == 0xFFFF ? Op::Complement : Op::Sub, Type::U16);
            read_bytes->a = most == 0xFFFF ? load(counter) : f_.constant(Type::U16, most);
            if (most != 0xFFFF) read_bytes->b = load(counter);
            Step past;
            past.value = f_.make(Op::Update, Type::U16);
            past.value->binary = Op::Add;
            past.value->a = load(l.to)->a;
            past.value->b = read_bytes;
            instead.push_back(past);
        }
        body.erase(at(top), at(back + 1));
        body.insert(at(top), instead.begin(), instead.end());
        std::erase_if(body, [&](const Step& x) { return x.kind == Step::Kind::Label && ways_to(x.label) == 0; });
    }

    Function& f_;
};

}  // namespace

void find_rebuilt_strings(Function& function) { Rebuilder(function).run(); }

}  // namespace cb::build::codegen16
