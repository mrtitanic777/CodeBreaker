#include "build/codegen32/whole_loops.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace cb::build::codegen32::whole {

namespace {

using Kind = Step::Kind;

template <class F>
void each_below(const Node& n, F&& f) {
    for (const Node* x : {n.a, n.b, n.c})
        if (x != nullptr) f(*x);
    for (const Node* x : n.arguments) f(*x);
}

// The locals whose address is used for nothing but to read and write them whole.
class Simple {
public:
    explicit Simple(const Function& f) : f_(f), is_(f.locals.size(), true) {
        for (const Step& s : f.body)
            if (s.value != nullptr) look(*s.value);
    }
    // The one that a Load, an Assign or an Update is of, or -1.
    int of(const Node& n) const {
        if (!names(n)) return -1;
        return is_[static_cast<std::size_t>(n.a->local)] ? n.a->local : -1;
    }

private:
    bool names(const Node& n) const {
        return (n.op == Op::Load || n.op == Op::Assign || n.op == Op::Update) && n.type != Type::Record && n.a->op == Op::LocalAddress && n.a->local >= 0 && n.a->value == 0 && !n.is_volatile
               && size_of(n.type) == f_.locals[static_cast<std::size_t>(n.a->local)].size;
    }
    void look(const Node& n) {
        if (n.op == Op::LocalAddress && n.local >= 0) is_[static_cast<std::size_t>(n.local)] = false;
        const bool whole = names(n);
        each_below(n, [&](const Node& x) {
            if (!whole || &x != n.a) look(x);
        });
    }

    const Function& f_;
    std::vector<bool> is_;
};

bool is_within(const Node& n, Op op) {
    bool is = n.op == op;
    each_below(n, [&](const Node& x) { is = is || is_within(x, op); });
    return is;
}
Node* copy(Function& f, const Node* n) {
    if (n == nullptr) return nullptr;
    Node* c = f.make(n->op, n->type);
    *c = *n;
    c->a = copy(f, n->a);
    c->b = copy(f, n->b);
    c->c = copy(f, n->c);
    for (Node*& a : c->arguments) a = copy(f, a);
    return c;
}
std::int64_t as(Type t, std::int64_t v) {
    switch (t) {
    case Type::I8: return static_cast<std::int8_t>(v);
    case Type::U8: return static_cast<std::uint8_t>(v);
    case Type::I16: return static_cast<std::int16_t>(v);
    case Type::U16: return static_cast<std::uint16_t>(v);
    case Type::I32: return static_cast<std::int32_t>(v);
    case Type::U32: return static_cast<std::uint32_t>(v);
    default: return v;
    }
}
constexpr bool is_small(Type t) { return t >= Type::I8 && t <= Type::U32; }

// The variables whose values are known, as numbers, at a place of the function.
class Known {
public:
    // Before step `at`: from what the statements in front of it say that come one after the other.
    Known(const Function& f, const Simple& simple, std::size_t at) : simple_(simple) {
        std::size_t from = at;
        while (from > 0 && f.body[from - 1].kind == Kind::Evaluate) --from;
        for (; from < at; ++from) done(*f.body[from].value);
    }
    std::optional<std::int64_t> value_of(const Node& n) const {
        if (!is_small(n.type)) return std::nullopt;
        if (n.op == Op::Constant) return as(n.type, n.value);
        if (n.op == Op::Load) {
            const auto k = numbers_.find(simple_.of(n));
            return k == numbers_.end() ? std::nullopt : std::optional(as(n.type, k->second));
        }
        if (n.op == Op::Cast) {
            const std::optional<std::int64_t> v = value_of(*n.a);
            return v ? std::optional(as(n.type, *v)) : std::nullopt;
        }
        if (n.op != Op::Compare) return std::nullopt;
        const std::optional<std::int64_t> a = value_of(*n.a), b = value_of(*n.b);
        if (!a || !b) return std::nullopt;
        switch (n.relation) {
        case Relation::Equal: return *a == *b;
        case Relation::NotEqual: return *a != *b;
        case Relation::Less: return *a < *b;
        case Relation::LessEqual: return *a <= *b;
        case Relation::Greater: return *a > *b;
        case Relation::GreaterEqual: return *a >= *b;
        }
        return std::nullopt;
    }

private:
    void done(const Node& n) {
        if (n.op == Op::Comma) {
            done(*n.a);
            return done(*n.b);
        }
        std::optional<std::int64_t> v;
        if (n.op == Op::Assign && simple_.of(n) >= 0) v = value_of(*n.b);
        if (is_within(n, Op::RunCleanup)) numbers_.clear();
        forget(n);
        if (v) numbers_[simple_.of(n)] = *v;
    }
    void forget(const Node& n) {
        if (n.op == Op::Assign || n.op == Op::Update) numbers_.erase(simple_.of(n));
        each_below(n, [&](const Node& x) { forget(x); });
    }

    const Simple& simple_;
    std::map<int, std::int64_t> numbers_;
};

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
                if (parts == 0 && body[at].label == body[top].label && stands_at(at + 1, body[top + 1].label)) return at;
                break;
            default: break;
            }
        }
        return 0;
    }
    bool stands_at(std::size_t at, int label) const {
        for (; at < f_.body.size() && f_.body[at].kind == Kind::Label; ++at)
            if (f_.body[at].label == label) return true;
        return false;
    }
    int uses_of(int label) const {
        int uses = 0;
        for (const Step& s : f_.body) {
            if (s.kind == Kind::Jump || s.kind == Kind::Branch || s.kind == Kind::Switch || s.kind == Kind::EndCatch) uses += s.label == label;
            for (const Case& c : s.cases) uses += c.label == label;
        }
        return uses;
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
        if (jumps || uses_of(label.label) > 1) now.push_back(label);
        now.push_back(again);

        const auto from = body.erase(body.begin() + static_cast<std::ptrdiff_t>(top), body.begin() + static_cast<std::ptrdiff_t>(back) + 1);
        body.insert(from, now.begin(), now.end());
    }

    Function& f_;
    const Simple simple_;
};

}  // namespace

void turn_loops(Function& f) { Turner(f).run(); }

}  // namespace cb::build::codegen32::whole
