#include "build/codegen16/simplify.hpp"
#include "build/codegen16/rebuilt_longs.hpp"
#include "build/codegen16/rebuilt_switches.hpp"

#include "build/codegen16/factors.hpp"

#include <algorithm>
#include <bit>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>

#include "build/codegen16/originals.hpp"
#include "build/codegen16/rebuilt_strings.hpp"
#include "build/codegen16/step_pointers.hpp"
#include "build/codegen16/string_loops.hpp"
#include "build/codegen16/switches.hpp"
#include "build/codegen16/webs.hpp"

namespace cb::build::codegen16 {

std::int32_t as_type(std::int32_t value, Type type) {
    switch (type) {
    case Type::I8: return static_cast<std::int8_t>(value);
    case Type::U8: return static_cast<std::uint8_t>(value);
    case Type::I16: return static_cast<std::int16_t>(value);
    case Type::U16: return static_cast<std::uint16_t>(value);
    default: return value;
    }
}

bool has_effect(const Node& e) {
    if (e.op == Op::Assign || e.op == Op::Update || e.op == Op::Call || e.op == Op::Copy || e.op == Op::Fill || e.op == Op::Move || e.op == Op::Scan || e.is_volatile) return true;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && has_effect(*k)) return true;
    return false;
}

bool has_call(const Node& e) {
    if (e.op == Op::Call) return true;
    for (const Node* k : {e.a, e.b, e.c})
        if (k && has_call(*k)) return true;
    return false;
}

bool same_tree(const Node& a, const Node& b) {
    if (a.op != b.op || a.type != b.type || a.value != b.value || a.local != b.local || a.symbol != b.symbol || a.relation != b.relation || a.far_symbol != b.far_symbol ||
        a.binary != b.binary || a.old_value != b.old_value || a.by_bytes != b.by_bytes || a.op == Op::Call)
        return false;
    for (const auto& [x, y] : {std::pair{a.a, b.a}, std::pair{a.b, b.b}, std::pair{a.c, b.c}}) {
        if (!x != !y) return false;
        if (x && !same_tree(*x, *y)) return false;
    }
    return true;
}

bool lends_a_variable(const Function& f) {
    const auto is_own = [&](const Node* e) {
        while (e->op == Op::Add || e->op == Op::Cast || e->op == Op::MakeFar) e = e->op == Op::MakeFar ? e->b : e->a;
        return e->op == Op::LocalAddress && !f.locals[static_cast<std::size_t>(e->local)].arrives();
    };
    const auto lends = [&](const auto& self, const Node& e) -> bool {
        if (std::ranges::any_of(e.arguments, is_own)) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && self(self, *k)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return self(self, *k); });
    };
    return std::ranges::any_of(f.body, [&](const Step& s) { return s.value && lends(lends, *s.value); });
}

namespace {

bool is_constant(const Node* e) { return e->op == Op::Constant; }
bool is_word(Type t) { return t == Type::I16 || t == Type::U16; }
bool is_byte(Type t) { return size_of(t) == 1; }

bool is_commutative(Op op) { return op == Op::Add || op == Op::Mul || op == Op::And || op == Op::Or || op == Op::Xor; }
bool is_binary(Op op) { return op >= Op::Add && op <= Op::Shr; }
// The low bits of its result need only the low bits of what goes in.
bool works_on_low_bits(Op op) {
    return op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or || op == Op::Xor || op == Op::Negate || op == Op::Complement;
}

std::optional<std::int32_t> compute(Op op, Type type, std::int32_t a, std::int32_t b) {
    const auto ua = static_cast<std::uint32_t>(a), ub = static_cast<std::uint32_t>(b);
    const bool with_sign = is_signed(type);
    const int bits = size_of(type) * 8;
    std::uint32_t r = 0;
    switch (op) {
    case Op::Add: r = ua + ub; break;
    case Op::Sub: r = ua - ub; break;
    case Op::Mul: r = ua * ub; break;
    case Op::Div:
    case Op::Mod: {
        if (b == 0 || (with_sign && b == -1)) return std::nullopt;
        const bool div = op == Op::Div;
        r = with_sign ? static_cast<std::uint32_t>(div ? a / b : a % b) : (div ? ua / ub : ua % ub);
        break;
    }
    case Op::And: r = ua & ub; break;
    case Op::Or: r = ua | ub; break;
    case Op::Xor: r = ua ^ ub; break;
    case Op::Shl:
        if (b < 0 || b >= bits) return std::nullopt;
        r = ua << b;
        break;
    case Op::Shr:
        if (b < 0 || b >= bits) return std::nullopt;
        r = with_sign ? static_cast<std::uint32_t>(a >> b) : ua >> b;
        break;
    default: return std::nullopt;
    }
    return as_type(static_cast<std::int32_t>(r), type);
}

bool holds(Relation r, Type type, std::int32_t a, std::int32_t b) {
    const bool less = is_signed(type) ? a < b : static_cast<std::uint32_t>(a) < static_cast<std::uint32_t>(b);
    switch (r) {
    case Relation::Equal: return a == b;
    case Relation::NotEqual: return a != b;
    case Relation::Less: return less;
    case Relation::LessEqual: return less || a == b;
    case Relation::Greater: return !less && a != b;
    case Relation::GreaterEqual: return !less;
    }
    return false;
}

class Simplifier {
public:
    explicit Simplifier(Function& f) : f_(f) {}

    void run() {
        drop_unreached();
        if (f_.chains != 0) {
            work_out();
            find_rebuilt_switches(f_);
            drop_unreached();
        }
        settle_switches(f_);
        drop_unreached();
        work_out();
        if (split_values(f_)) work_out();
        for (int n = 0; n < 10 && use_constants(); ++n) work_out();
        for (int n = 0; f_.shortest && n < 10 && use_originals(f_); ++n) work_out();
        if (f_.shortest) {
            find_rebuilt_longs(f_);
            work_out();
        }
        narrow_longs();
        number_before_call();
        use_at_once();
        test_results();
        part_tests();
        if (commas_in_tests()) {
            split_values(f_);
            use_at_once();
            test_results();
        }
        choose_numbers();
        if (f_.steps_pointers) step_pointers(f_);
        count_times();
        over_jumps();
        returns_at_end();
        ends_after_loops();
        tests_at_the_end();
        turn_loops();
        find_string_loops(f_);
        if (f_.shortest) find_rebuilt_strings(f_);
    }

private:
    // What follows a return or a jump and has no label is never done.
    void drop_unreached() {
        bool reached = true;
        std::erase_if(f_.body, [&](const Step& s) {
            if (s.kind == Step::Kind::Label) reached = true;
            const bool drop = !reached;
            if (s.kind == Step::Kind::Return || s.kind == Step::Kind::Jump || s.kind == Step::Kind::Switch) reached = false;
            return drop;
        });
    }
    void work_out() {
        for (Step& s : f_.body)
            if (s.value) s.value = s.kind == Step::Kind::Branch ? condition(expr(s.value), s.when) : expr(s.value);
        for (Step& s : f_.body) {
            if (s.kind != Step::Kind::Branch || !is_constant(s.value)) continue;
            const bool jumps = (s.value->value != 0) == s.when;
            const int label = s.label;
            s = {};
            if (jumps) {
                s.kind = Step::Kind::Jump;
                s.label = label;
            }
        }
        std::erase_if(f_.body, [](const Step& s) { return s.kind == Step::Kind::Evaluate && (!s.value || !has_effect(*s.value)); });
    }

    // --- a long of which only the low word is ever read: a word, with the place of a long ---
    // What is done with a long: `low` reads of its low word, `given` whole values it is given as steps of their own, `others` anything else.
    struct LongUse {
        int low = 0, given = 0, others = 0;
        int block = 0;         // the straight piece of code it was given last
        bool across = false;   // read in another one
    };
    void count_long(const Node& e, std::vector<LongUse>& of, bool is_step, int block) {
        const auto local_of = [](const Node& x) { return x.op == Op::LocalAddress ? x.local : -1; };
        const auto use = [&](int local) -> LongUse& { return of[static_cast<std::size_t>(local)]; };
        const auto read_low = [&](LongUse& u) {
            ++u.low;
            u.across = u.across || u.block != block;
        };
        if (e.op == Op::Cast && size_of(e.type) == 2 && e.a->op == Op::Load && size_of(e.a->type) == 4 && local_of(*e.a->a) >= 0 && e.a->a->value == 0) {
            read_low(use(local_of(*e.a->a)));
            return;
        }
        if (e.op == Op::Load && local_of(*e.a) >= 0) {
            if (size_of(e.type) == 2 && e.a->value == 0) read_low(use(e.a->local));
            else ++use(e.a->local).others;
            return;
        }
        if (e.op == Op::Assign && local_of(*e.a) >= 0) {
            LongUse& u = use(e.a->local);
            ++(is_step && size_of(e.type) == 4 && e.a->value == 0 ? u.given : u.others);
            u.block = block;
            count_long(*e.b, of, false, block);
            return;
        }
        if (e.op == Op::LocalAddress) ++use(e.local).others;
        for (const Node* k : {e.a, e.b, e.c})
            if (k) count_long(*k, of, false, block);
        for (const Node* k : e.arguments) count_long(*k, of, false, block);
    }
    void narrow_longs() {
        std::vector<LongUse> of(f_.locals.size());
        int block = 0;
        for (const Step& s : f_.body) {
            if (s.value) count_long(*s.value, of, s.kind == Step::Kind::Evaluate, block);
            if (s.kind != Step::Kind::Evaluate) ++block;
        }
        std::vector<bool> narrow(f_.locals.size(), false);
        for (std::size_t i = 0; i < f_.locals.size(); ++i) {
            const Local& l = f_.locals[i];
            const bool shares = l.home >= 0 || std::ranges::any_of(f_.locals, [&](const Local& other) { return other.home == static_cast<int>(i); });
            narrow[i] = l.size == 4 && !l.arrives() && !l.is_volatile && !l.is_record && !shares && (of[i].low > 1 || of[i].across) && of[i].given > 0 && of[i].others == 0;
        }
        if (std::ranges::find(narrow, true) == narrow.end() || lends_a_variable(f_)) return;
        for (Step& s : f_.body) {
            if (!s.value) continue;
            if (s.kind == Step::Kind::Evaluate && s.value->op == Op::Assign && s.value->a->op == Op::LocalAddress && narrow[static_cast<std::size_t>(s.value->a->local)]) {
                s.value->type = Type::I16;
                s.value->b = convert(s.value->b, Type::I16);
            }
            read_low_words(s.value, narrow);
        }
        for (std::size_t i = 0; i < narrow.size(); ++i) {
            if (!narrow[i]) continue;
            Local& l = f_.locals[i];
            l.type = Type::I16;
            l.size = 2;
            l.room = 4;
            l.has_place = true;
        }
        work_out();
    }
    static void read_low_words(Node* e, const std::vector<bool>& narrow) {
        if (e->op == Op::Load && size_of(e->type) == 4 && e->a->op == Op::LocalAddress && narrow[static_cast<std::size_t>(e->a->local)]) e->type = Type::I16;
        for (Node* k : {e->a, e->b, e->c})
            if (k) read_low_words(k, narrow);
        for (Node* k : e->arguments) read_low_words(k, narrow);
    }

    // --- a local given a value for the next step only ---
    struct Count {
        int reads = 0, writes = 0, others = 0;
        bool shared = false;   // its address is taken: what it holds may be read or changed through a pointer
    };
    static void count(const Node& e, std::vector<Count>& of) {
        const bool direct = e.a && e.a->op == Op::LocalAddress;
        if (e.op == Op::LocalAddress) {
            ++of[static_cast<std::size_t>(e.local)].others;
            of[static_cast<std::size_t>(e.local)].shared = true;
        }
        if (direct && (e.op == Op::Load || e.op == Op::Assign) && e.a->value == 0) {
            Count& c = of[static_cast<std::size_t>(e.a->local)];
            ++(e.op == Op::Load ? c.reads : c.writes);
        } else if (direct && (e.op == Op::Load || e.op == Op::Assign || e.op == Op::Update)) {
            ++of[static_cast<std::size_t>(e.a->local)].others;
        } else if (e.a) count(*e.a, of);
        for (const Node* k : {e.b, e.c})
            if (k) count(*k, of);
        for (const Node* k : e.arguments) count(*k, of);
    }
    // A local that only ever holds one number: the number, wherever it is read.
    bool use_constants() {
        std::vector<Count> of(f_.locals.size());
        for (const Step& s : f_.body)
            if (s.value) count(*s.value, of);
        bool changed = false;
        for (Step& give : f_.body) {
            if (give.kind != Step::Kind::Evaluate || !give.value || give.value->op != Op::Assign || give.value->a->op != Op::LocalAddress || !is_constant(give.value->b)) continue;
            const Node& a = *give.value;
            const int local = a.a->local;
            const Local& l = f_.locals[static_cast<std::size_t>(local)];
            const Count& c = of[static_cast<std::size_t>(local)];
            if (l.arrives() || l.is_volatile || l.is_record || a.a->value != 0 || size_of(a.type) != l.size || c.writes != 1 || c.others != 0) continue;
            const std::int32_t number = a.b->value;
            // (Microsoft C 8 leaves the variable its place when the number is used in another block than the one that gives it)
            const auto at = static_cast<std::size_t>(&give - f_.body.data());
            const auto ends_block = [](const Step& s) { return s.kind != Step::Kind::Evaluate; };
            const bool shared_home = l.home >= 0 || std::ranges::any_of(f_.locals, [&](const Local& other) { return other.home == local; });
            std::size_t end = at + 1;
            while (end < f_.body.size() && !ends_block(f_.body[end])) ++end;
            for (std::size_t n = 0; n < f_.body.size() && !shared_home; ++n) {
                const bool same_block = n >= at && (n < end || (n == end && f_.body[n].kind != Step::Kind::Label));
                if (!same_block && f_.body[n].value && find_read(f_.body[n].value, local)) f_.locals[static_cast<std::size_t>(local)].has_place = true;
            }
            for (Step& s : f_.body)
                if (s.value && &s != &give) put_number(s.value, local, number);
            give.value = nullptr;
            changed = true;
        }
        if (changed) std::erase_if(f_.body, [](const Step& s) { return s.kind == Step::Kind::Evaluate && !s.value; });
        return changed;
    }
    void put_number(Node*& e, int local, std::int32_t number) {
        if (e->op == Op::Load && e->a->op == Op::LocalAddress && e->a->local == local) {
            e = f_.constant(e->type, as_type(number, e->type));
            return;
        }
        for (Node** k : {&e->a, &e->b, &e->c})
            if (*k) put_number(*k, local, number);
        for (Node*& k : e->arguments) put_number(k, local, number);
    }
    static Node** find_read(Node*& e, int local) {
        if (e->op == Op::Load && e->a->op == Op::LocalAddress && e->a->local == local) return &e;
        for (Node** k : {&e->a, &e->b, &e->c})
            if (*k)
                if (Node** found = find_read(*k, local)) return found;
        for (Node*& k : e->arguments)
            if (Node** found = find_read(k, local)) return found;
        return nullptr;
    }
    // Whether something in it is done only sometimes, or changes memory: nothing may be moved into that.
    static bool is_plain(const Node& e) {
        if (e.op == Op::Assign || e.op == Op::Update || e.op == Op::Call || e.op == Op::Choose || e.op == Op::AndAnd || e.op == Op::OrOr || e.op == Op::Comma || e.is_volatile)
            return false;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !is_plain(*k)) return false;
        return true;
    }
    // Whether it reads memory that a call could change; what is read through `value`, which the call gives, is read after it anyway.
    static bool reads_shared(const Node& e, const std::vector<Count>& of, const Node* value) {
        if (e.op == Op::Load && !(e.a->op == Op::LocalAddress && !of[static_cast<std::size_t>(e.a->local)].shared) && !contains(*e.a, value)) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && reads_shared(*k, of, value)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return reads_shared(*k, of, value); });
    }
    // Whether `value` gives a variable something that `e` reads: `a = b = v; return b * 5 - a;` is not `b * 5 - (b = v)`.
    static bool gives_what_is_read(const Node& value, Node*& e) {
        if ((value.op == Op::Assign || value.op == Op::Update) && value.a->op == Op::LocalAddress && find_read(e, value.a->local)) return true;
        for (const Node* k : {value.a, value.b, value.c})
            if (k && gives_what_is_read(*k, e)) return true;
        return std::ranges::any_of(value.arguments, [&](const Node* k) { return gives_what_is_read(*k, e); });
    }
    // Whether a value may be worked out where it reads the local: nothing else in it changes memory, but for the calls
    // the value is an argument of, which come after it. (So Microsoft C 8 puts a value that is used once in the arguments.)
    static bool takes_value(const Node& e, const Node* read) {
        if (&e == read || is_plain(e)) return true;
        if (e.op == Op::Assign || e.op == Op::Update || e.op == Op::Choose || e.op == Op::AndAnd || e.op == Op::OrOr || e.op == Op::Comma || e.is_volatile) return false;
        if (e.op == Op::Call && std::ranges::none_of(e.arguments, [&](const Node* k) { return contains(*k, read); })) return false;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && !takes_value(*k, read)) return false;
        return std::ranges::all_of(e.arguments, [&](const Node* k) { return takes_value(*k, read); });
    }
    static bool contains(const Node& e, const Node* what) {
        if (&e == what) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && contains(*k, what)) return true;
        return std::ranges::any_of(e.arguments, [&](const Node* k) { return contains(*k, what); });
    }
    // `v = f(); w = 0; if (v)`: the number first, so that what the call gives is tested where it comes.
    void number_before_call() {
        std::vector<Step>& body = f_.body;
        const auto gives = [&](const Step& s) { return s.kind == Step::Kind::Evaluate && s.value && s.value->op == Op::Assign && !s.value->is_volatile && s.value->a->op == Op::LocalAddress && s.value->a->value == 0; };
        std::vector<Count> of(f_.locals.size());
        for (const Step& s : body)
            if (s.value) count(*s.value, of);
        for (std::size_t i = 0; i + 2 < body.size(); ++i) {
            if (!gives(body[i]) || !gives(body[i + 1]) || body[i].value->b->op != Op::Call || !is_constant(body[i + 1].value->b) || !body[i + 2].value) continue;
            const int v = body[i].value->a->local, w = body[i + 1].value->a->local;
            const Count &result = of[static_cast<std::size_t>(v)], &number = of[static_cast<std::size_t>(w)];
            const Local &a = f_.locals[static_cast<std::size_t>(v)], &b = f_.locals[static_cast<std::size_t>(w)];
            if (v == w || a.is_record || b.is_record || a.is_volatile || b.is_volatile || a.size > 2 || result.reads != 1 || result.others != 0 || number.others != 0) continue;
            if (find_read(body[i].value->b, w) || !find_read(body[i + 2].value, v) || has_effect(*body[i].value->b->a)) continue;
            std::swap(body[i], body[i + 1]);
        }
    }
    void use_at_once() {
        for (std::size_t i = 0; i + 1 < f_.body.size(); ++i) {
            Step &give = f_.body[i], &use = f_.body[i + 1];
            if (give.kind != Step::Kind::Evaluate || !give.value || give.value->op != Op::Assign || give.value->is_volatile || give.value->a->op != Op::LocalAddress || !use.value) continue;
            const Node& a = *give.value;
            const int local = a.a->local;
            const Local& l = f_.locals[static_cast<std::size_t>(local)];
            if (l.arrives() || l.is_volatile || l.is_record || l.size > 4 || a.a->value != 0 || size_of(a.type) != l.size) continue;
            std::vector<Count> of(f_.locals.size());
            for (const Step& s : f_.body)
                if (s.value) count(*s.value, of);
            const Count& c = of[static_cast<std::size_t>(local)];
            if (c.reads + c.others != 1 || c.writes != 1) continue;
            Node** read = find_read(use.value, local);
            if (!read) continue;
            // (its high byte alone may be what is read)
            const std::int32_t at = (*read)->a->value;
            if (size_of((*read)->type) > l.size || (at != 0 && (at != 1 || l.size != 2 || size_of((*read)->type) != 1))) continue;
            // the next step may store what it works out; the rest of it only reads, or is a call that is given the value
            const bool stores = use.kind == Step::Kind::Evaluate && use.value->op == Op::Assign && !use.value->is_volatile;
            if (stores ? !is_plain(*use.value->a) || !takes_value(*use.value->b, *read) : !takes_value(*use.value, *read)) continue;
            if (has_effect(*a.b) && (stores ? reads_shared(*use.value->a, of, *read) || reads_shared(*use.value->b, of, *read) : reads_shared(*use.value, of, *read))) continue;
            if (gives_what_is_read(*a.b, use.value)) continue;
            Node* v = a.b;
            if (v->op == Op::Call) v->of_variable = l.home >= 0 || std::ranges::any_of(f_.locals, [&](const Local& other) { return other.home == local; });
            if (at != 0) {
                Node* const high = f_.make(Op::Shr, Type::U16);
                high->a = convert(v, Type::U16);
                high->b = f_.constant(Type::U16, 8);
                v = high;
            }
            if (v->type != (*read)->type) v = convert(v, (*read)->type);
            *read = v;
            if (use.kind == Step::Kind::Branch) use.value = condition(expr(use.value), use.when);
            else use.value = expr(use.value);
            f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(i));
            i = i >= 1 ? i - 2 : static_cast<std::size_t>(-1);   // (what was before it may go in there too)
        }
    }

    // A result of 4 bytes that is kept and tested next: it is tested in the registers it comes in.
    void test_results() {
        for (std::size_t i = 0; i + 1 < f_.body.size(); ++i) {
            const Step& give = f_.body[i];
            Step& use = f_.body[i + 1];
            if (give.kind != Step::Kind::Evaluate || use.kind != Step::Kind::Branch || !give.value || !use.value) continue;
            Node* const a = give.value;
            if (a->op != Op::Assign || a->is_volatile || size_of(a->type) != 4 || a->a->op != Op::LocalAddress || a->b->op != Op::Call) continue;
            // (or beside another local)
            const auto is_local = [&](const Node& n) { return n.op == Op::Load && !n.is_volatile && n.a->op == Op::LocalAddress && !f_.locals[static_cast<std::size_t>(n.a->local)].is_record; };
            const bool two = use.value->op == Op::Compare && is_local(*use.value->a) && is_local(*use.value->b) && use.value->a->a->local != use.value->b->a->local;
            Node** read = use.value->op == Op::Compare && (is_constant(use.value->b) || two) ? &use.value->a : &use.value;
            if (two && (*read)->a->local != a->a->local) read = &use.value->b;
            const Node& r = **read;
            if (r.op != Op::Load || r.is_volatile || r.a->op != Op::LocalAddress || r.a->local != a->a->local || r.a->value != a->a->value || r.type != a->type) continue;
            *read = a;
            f_.body.erase(f_.body.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }

    // A test of more than one part: a step for each.
    void part_tests() {
        for (std::size_t i = 0; i < f_.body.size();) {
            const Step s = f_.body[i];
            if (s.kind != Step::Kind::Branch || (s.value->op != Op::AndAnd && s.value->op != Op::OrOr)) {
                ++i;
                continue;
            }
            const bool any = s.value->op == Op::OrOr;
            Step one = s, two = s;
            const int past = any == s.when ? -1 : f_.labels++;
            one.label = past < 0 ? s.label : past;
            one.when = any;
            one.value = condition(s.value->a, one.when);
            two.value = condition(s.value->b, two.when);
            f_.body[i] = one;
            f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(i) + 1, two);
            if (past >= 0) {
                Step label;
                label.kind = Step::Kind::Label;
                label.label = past;
                f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(i) + 2, label);
            }
        }
    }

    // `(v = f(), v == 0)` as a test: what comes before the comma is a step of its own, when it gives a long variable a new value, which then needs
    // nothing of the place the old one has.
    bool commas_in_tests() {
        bool found = false;
        for (std::size_t i = 0; i < f_.body.size(); ++i) {
            Node* const test = f_.body[i].value;
            if (f_.body[i].kind != Step::Kind::Branch || test->op != Op::Comma) continue;
            const Node& first = *test->a;
            if (first.op != Op::Assign || size_of(first.type) != 4 || first.a->op != Op::LocalAddress) continue;
            Step give;
            give.value = test->a;
            f_.body[i].value = condition(test->b, f_.body[i].when);
            f_.body.insert(f_.body.begin() + static_cast<std::ptrdiff_t>(i), give);
            found = true;
        }
        return found;
    }

    // Two ways that only give one of two numbers, by whether something is 0: a choice, which needs no jump.
    void choose_numbers() {
        std::vector<Step>& body = f_.body;
        const auto stores_number = [](const Step& s) { return s.kind == Step::Kind::Evaluate && s.value->op == Op::Assign && !s.value->is_volatile && is_constant(s.value->b) && !has_effect(*s.value->a); };
        const auto uses = [&](int label) {
            std::ptrdiff_t n = 0;
            for (const Step& s : body) {
                if (s.kind != Step::Kind::Label && s.label == label) ++n;
                n += std::count_if(s.cases.begin(), s.cases.end(), [&](const Case& c) { return c.label == label; });
            }
            return n;
        };
        for (std::size_t i = 0; i + 3 < body.size(); ++i) {
            const Step& test = body[i];
            if (test.kind != Step::Kind::Branch || test.value->op == Op::Compare || test.value->op == Op::Not || size_of(test.value->type) > 2 || uses(test.label) != 1) continue;
            const Step& one = body[i + 1];
            const bool returns = one.kind == Step::Kind::Return && one.value && is_constant(one.value);
            if (!returns && !(stores_number(one) && body[i + 2].kind == Step::Kind::Jump)) continue;
            const std::size_t at = i + (returns ? 2 : 3);
            if (at + 1 >= body.size() || body[at].kind != Step::Kind::Label || body[at].label != test.label) continue;
            const Step& two = body[at + 1];
            Node *first = nullptr, *second = nullptr;
            if (returns) {
                if (two.kind != Step::Kind::Return || !two.value || !is_constant(two.value) || two.value->type != one.value->type) continue;
                first = one.value;
                second = two.value;
            } else {
                if (!two.value || !stores_number(two) || two.value->type != one.value->type || !same_tree(*two.value->a, *one.value->a)) continue;
                if (at + 2 >= body.size() || body[at + 2].kind != Step::Kind::Label || body[at + 2].label != body[i + 2].label) continue;
                first = one.value->b;
                second = two.value->b;
            }
            if (size_of(first->type) != 2) continue;
            Node* choice = f_.make(Op::Choose, first->type);
            choice->a = test.value;
            choice->b = test.when ? second : first;
            choice->c = test.when ? first : second;
            Step made = one;
            if (returns) {
                made.value = choice;
            } else {
                made.value = f_.make(Op::Assign, one.value->type);
                made.value->a = one.value->a;
                made.value->b = choice;
            }
            body[i] = made;
            body.erase(body.begin() + static_cast<std::ptrdiff_t>(i) + 1, body.begin() + static_cast<std::ptrdiff_t>(at) + 2);
        }
    }

    // A test: only whether it is 0 matters.
    Node* condition(Node* e, bool& when) {
        while (e->op == Op::Not) {
            e = e->a;
            when = !when;
        }
        if (e->op == Op::Cast && size_of(e->type) >= size_of(e->a->type) && e->type != Type::Far) return condition(e->a, when);
        if (e->op == Op::Compare && is_constant(e->b) && e->b->value == 0 && (e->relation == Relation::Equal || e->relation == Relation::NotEqual) &&
            e->a->type != Type::Far) {
            if (e->relation == Relation::Equal) when = !when;
            return condition(e->a, when);
        }
        if (e->op == Op::Negate && is_word(e->type)) return condition(e->a, when);
        if (e->op == Op::Sub && is_word(e->type) && !is_constant(e->b) && is_word(e->a->type) && is_word(e->b->type)) {   // a - b: a != b
            Node* n = f_.make(Op::Compare, Type::I16);
            n->relation = Relation::NotEqual;
            n->a = e->a;
            n->b = e->b;
            return n;
        }
        // bits of a byte that was made an int for it
        if (e->op == Op::And && is_constant(e->b) && e->a->op == Op::Cast && is_byte(e->a->a->type) && is_word(e->type) && e->b->value >= 0 &&
            e->b->value <= (is_signed(e->a->a->type) ? 0x7F : 0xFF)) {
            Node* n = f_.make(Op::And, e->a->a->type);
            n->a = e->a->a;
            n->b = f_.constant(n->type, as_type(e->b->value, n->type));
            return n;
        }
        return e;
    }

    Node* expr(Node* e) {
        for (Node** k : {&e->a, &e->b, &e->c})
            if (*k) *k = expr(*k);
        for (Node*& k : e->arguments) k = expr(k);
        return one(e);
    }

    Node* convert(Node* e, Type type) {
        Node* c = f_.make(Op::Cast, type);
        c->a = e;
        return one(c);
    }

    // What a value gives when only its low byte is wanted; null when that is no simpler.
    Node* narrowed(Node* e, Type type) {
        if (e->type == type) return e;
        if (is_byte(e->type)) {   // the same bits
            if (e->op == Op::Load || e->op == Op::Constant) {
                Node* n = f_.make(e->op, type);
                const Node was = *e;
                *n = was;
                n->type = type;
                n->value = e->op == Op::Constant ? as_type(e->value, type) : e->value;
                return n;
            }
            return nullptr;
        }
        if (e->op == Op::Constant) return f_.constant(type, as_type(e->value, type));
        if (e->op == Op::Load && !e->is_volatile && e->type != Type::Far) {
            Node* n = f_.make(Op::Load, type);
            n->a = e->a;
            n->is_narrowed = true;
            return n;
        }
        if (e->op == Op::Cast && size_of(e->type) <= 4) return narrowed(e->a, type);
        if (!works_on_low_bits(e->op) || e->type == Type::Far) return nullptr;
        Node* a = narrowed(e->a, type);
        if (!a) return nullptr;
        Node* b = nullptr;
        if (e->b) {
            b = narrowed(e->b, type);
            if (!b) return nullptr;
        }
        Node* n = f_.make(e->op, type);
        n->a = a;
        n->b = b;
        return n;
    }

    // What an expression came down to, with a sign or without one as the expression itself was: `(unsigned)(v + 0)` is not `v`.
    Node* with_type(Node* e, Type type) { return e->type != type && size_of(e->type) == size_of(type) && is_signed(e->type) != is_signed(type) ? convert(e, type) : e; }
    Node* one(Node* e) {
        const Type type = e->type;
        switch (e->op) {
        case Op::Cast: return conversion(e);
        case Op::Negate:
        case Op::Complement:
            if (e->op == Op::Negate)
                if (Node* const n = turned_over(f_, *e->a, made())) return with_type(n, type);
            if (is_constant(e->a)) return f_.constant(e->type, as_type(e->op == Op::Negate ? static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(e->a->value)) : ~e->a->value, e->type));
            return e;
        case Op::Not:
            if (is_constant(e->a)) return f_.constant(e->type, e->a->value == 0);
            if (e->a->op == Op::Compare) {
                e->a->relation = opposite(e->a->relation);
                return e->a;
            }
            return e;
        case Op::Compare: return comparison(e);
        case Op::AndAnd:
        case Op::OrOr:
            if (is_constant(e->a)) {
                if ((e->a->value != 0) == (e->op == Op::OrOr)) return f_.constant(e->type, e->op == Op::OrOr);
                bool when = true;
                Node* b = condition(e->b, when);
                if (!when) {
                    Node* n = f_.make(Op::Not, e->type);
                    n->a = b;
                    return one(n);
                }
            }
            return f_.shortest ? both_at_once(e) : e;
        case Op::MakeFar:   // (long)5 << 16
            if (f_.shortest && e->a->op == Op::Load && e->b->op == Op::Load && size_of(e->b->type) == 2 && !e->a->is_volatile && !e->b->is_volatile && same_tree(*e->a->a, *moved(e->b->a, 2)) && !has_effect(*e->a->a)) {
                Node* n = f_.make(Op::Load, e->type);   // (the halves of what is there whole)
                n->a = e->b->a;
                return n;
            }
            if (is_constant(e->a) && is_constant(e->b) && e->type != Type::Far)
                return f_.constant(e->type, static_cast<std::int32_t>(static_cast<std::uint32_t>(e->a->value) << 16 | (static_cast<std::uint32_t>(e->b->value) & 0xFFFF)));
            return e;
        case Op::Choose:
            if (is_constant(e->a)) return with_type(e->a->value != 0 ? e->b : e->c, type);
            return e;
        case Op::Comma:
            return has_effect(*e->a) ? e : with_type(e->b, type);
        case Op::Assign: return assignment(e);
        case Op::Update: return update(e);
        default:
            return is_binary(e->op) ? with_type(binary(e), type) : e;
        }
    }

    // The word that a test asks to be 0 or not, and which of them; null when it is another test.
    static Node* asked_for_zero(Node* e, bool& zero) {
        if (e->op == Op::Not) {
            Node* const what = asked_for_zero(e->a, zero);
            zero = !zero;
            return what;
        }
        zero = false;
        if (e->op == Op::Compare) {
            if (!is_constant(e->b) || e->b->value != 0 || (e->relation != Relation::Equal && e->relation != Relation::NotEqual)) return nullptr;
            zero = e->relation == Relation::Equal;
            e = e->a;
        }
        return is_word(e->type) ? e : nullptr;
    }
    // `a == 0 && b == 0`: whether `a | b` is 0. What b is has to be there whatever a is.
    Node* both_at_once(Node* e) {
        bool first = false, second = false;
        Node *const a = asked_for_zero(e->a, first), *const b = asked_for_zero(e->b, second);
        const bool zero = e->op == Op::AndAnd;
        if (!a || !b || first != zero || second != zero || has_effect(*a) || b->op != Op::Load || b->is_volatile) return e;
        if (b->a->op != Op::LocalAddress && (b->a->op != Op::GlobalAddress || b->a->type == Type::Far)) return e;
        Node* const both = f_.make(Op::Or, Type::U16);
        both->a = convert(a, Type::U16);
        both->b = convert(b, Type::U16);
        Node* const n = f_.make(Op::Compare, e->type);
        n->a = both;
        n->b = f_.constant(Type::U16, 0);
        n->relation = zero ? Relation::Equal : Relation::NotEqual;
        return n;
    }

    Node* conversion(Node* e) {
        Node* a = e->a;
        if (e->type == a->type) return a;
        if (e->type == Type::Void) return e;
        if (is_constant(a) && e->type != Type::Far && a->type != Type::Far) return f_.constant(e->type, as_type(a->value, e->type));
        if (e->type == Type::Far || a->type == Type::Far) return e;
        if (size_of(e->type) == size_of(a->type) && size_of(a->type) > 1) {   // int and unsigned: the operator that uses it says which it means
            if (a->op == Op::Add || a->op == Op::Sub || a->op == Op::And || a->op == Op::Or || a->op == Op::Xor || a->op == Op::Shl || a->op == Op::Negate ||
                a->op == Op::Complement || a->op == Op::Load || a->op == Op::GlobalAddress || a->op == Op::LocalAddress) {
                Node* n = f_.make(a->op, e->type);
                const Node was = *a;
                *n = was;
                n->type = e->type;
                return n;
            }
            return e;
        }
        if (a->op == Op::Cast && a->a->type != Type::Far && size_of(a->type) >= size_of(e->type)) return convert(a->a, e->type);   // wider on the way
        if (size_of(e->type) == 1) {
            if (Node* n = narrowed(a, e->type)) return n;
        }
        if (is_word(e->type) && size_of(a->type) == 4) {
            if (a->op == Op::Load && !a->is_volatile) {
                Node* n = f_.make(Op::Load, e->type);
                n->a = a->a;
                return n;
            }
            if (a->op == Op::MakeFar && !has_effect(*a->a)) return convert(a->b, e->type);
            if (a->op == Op::Mul) {
                Node* n = f_.make(Op::Mul, e->type);
                n->in_place = a->in_place;
                n->a = convert(a->a, e->type);
                n->b = convert(a->b, e->type);
                return one(n);
            }
            if (a->op == Op::Shr && is_constant(a->b) && a->b->value == 16) {   // the high word
                const Node* whole = a->a;
                while (whole->op == Op::Cast && size_of(whole->a->type) == 4) whole = whole->a;
                if (whole->op == Op::MakeFar && !has_effect(*whole->b)) return convert(whole->a, e->type);
                if ((whole->op == Op::GlobalAddress || whole->op == Op::CodeAddress) && whole->type == Type::Far) {
                    Node* n = f_.make(Op::SegmentOf, e->type);
                    n->symbol = whole->symbol;
                    n->of_code = whole->op == Op::CodeAddress;
                    return n;
                }
                if (whole->op == Op::Load && !whole->is_volatile) {
                    Node* n = f_.make(Op::Load, e->type);
                    n->a = moved(whole->a, 2);
                    return n;
                }
            }
            if (works_on_low_bits(a->op)) {
                Node* n = f_.make(a->op, e->type);
                n->a = convert(a->a, e->type);
                if (a->b) n->b = convert(a->b, e->type);
                return one(n);
            }
        }
        return e;
    }

    // The address, some bytes further.
    Node* moved(Node* address, std::int32_t by) {
        if (address->op == Op::LocalAddress || address->op == Op::GlobalAddress) {
            Node* n = f_.make(address->op, address->type);
            const Node was = *address;
            *n = was;
            n->value += by;
            return n;
        }
        Node* n = f_.make(Op::Add, address->type);
        n->a = address;
        n->b = f_.constant(Type::U16, by);
        n->of_address = true;
        return one(n);
    }

    static bool is_same_value(const Node& a, const Node& b) {
        const auto changes = [](const auto& self, const Node& e) -> bool {
            if (e.is_volatile || e.op == Op::Call) return true;
            for (const Node* k : {e.a, e.b, e.c})
                if (k && self(self, *k)) return true;
            return false;
        };
        return same_tree(a, b) && !has_effect(a) && !changes(changes, a);
    }

    // Whether C has it that no int is too large for its bits. (The C of a rebuilt module is what machine code did: there -(-32768) is -32768.)
    bool int_never_overflows() const { return !f_.shortest; }

    Node* comparison(Node* e) {
        if (is_constant(e->a) && !is_constant(e->b)) {
            std::swap(e->a, e->b);
            e->relation = swapped(e->relation);
        }
        if (is_constant(e->a) && is_constant(e->b)) return f_.constant(e->type, holds(e->relation, e->a->type, e->a->value, e->b->value));
        const Type type = e->a->type;
        const bool equality = e->relation == Relation::Equal || e->relation == Relation::NotEqual;
        const bool of_words = is_word(type) && is_word(e->b->type);
        if (of_words && !is_constant(e->b) && is_same_value(*e->a, *e->b))
            return f_.constant(e->type, e->relation == Relation::Equal || e->relation == Relation::LessEqual || e->relation == Relation::GreaterEqual);
        if (of_words && (equality || (is_signed(type) && int_never_overflows())) && e->a->op == Op::Negate && e->b->op == Op::Negate) {   // -a < -b: b < a
            e->a = convert(e->a->a, type);   // (what is negated may be unsigned, the comparison not)
            e->b = convert(e->b->a, e->b->type);
            e->relation = swapped(e->relation);
            return comparison(e);
        }
        if (!is_constant(e->b)) return e;
        std::int32_t v = e->b->value;
        if (of_words && (equality || (is_signed(type) && int_never_overflows() && v != as_type(0x8000, Type::I16))) && e->a->op == Op::Negate) {   // -a < 5: a > -5
            e->a = convert(e->a->a, type);
            e->b = f_.constant(e->b->type, as_type(-v, e->b->type));
            e->relation = swapped(e->relation);
            return comparison(e);
        }
        if (of_words && equality && e->a->op == Op::Add && is_constant(e->a->b)) {   // a + 5 == 7: a == 2
            e->b = f_.constant(e->b->type, as_type(v - e->a->b->value, e->b->type));
            e->a = e->a->a;
            return comparison(e);
        }
        if (of_words && equality && v == 0 && e->a->op == Op::Sub && !is_constant(e->a->b) && is_word(e->a->a->type) && is_word(e->a->b->type)) {   // a - b == 0: a == b
            Node* const difference = e->a;
            e->a = difference->a;
            e->b = difference->b;
            return comparison(e);
        }
        // a byte made an int for it, and a number a byte can be: the byte is compared
        if (e->a->op == Op::Cast && is_byte(e->a->a->type) && as_type(v, e->a->a->type) == v && is_word(type) &&
            (equality || is_signed(type) || !is_signed(e->a->a->type))) {
            const Type byte = e->a->a->type;
            e->a = e->a->a;
            e->b = f_.constant(byte, v);
            return comparison(e);
        }
        if (!is_signed(type) && type != Type::Far) {
            if (v == 0 && e->relation == Relation::Greater) e->relation = Relation::NotEqual;
            if (v == 0 && e->relation == Relation::LessEqual) e->relation = Relation::Equal;
            if (v == 1 && e->relation == Relation::Less) {
                e->relation = Relation::Equal;
                e->b = f_.constant(type, 0);
            } else if (v == 1 && e->relation == Relation::GreaterEqual) {
                e->relation = Relation::NotEqual;
                e->b = f_.constant(type, 0);
            }
            v = e->b->value;
            if (v == 0 && (e->relation == Relation::Less || e->relation == Relation::GreaterEqual) && !has_effect(*e->a))
                return f_.constant(e->type, e->relation == Relation::GreaterEqual);
        }
        return e;
    }

    Node* assignment(Node* e) {
        // x = x + y, and x = y + x: x changed where it is
        Node* b = e->b;
        if (e->is_volatile || !is_binary(b->op) || b->type != e->type || has_effect(*e->a)) return e;
        // (a long that is not a variable of the function's own: a routine is given its address)
        const bool by_routine = size_of(e->type) == 4 && e->type != Type::Far && e->a->op != Op::LocalAddress;
        const auto is_target = [&](const Node* x) { return x->op == Op::Load && x->type == e->type && !x->is_volatile && same_tree(*x->a, *e->a); };
        if (!is_target(b->a) && is_commutative(b->op) && is_target(b->b)) std::swap(b->a, b->b);
        if (!is_target(b->a)) return e;
        if (!by_routine && (b->op == Op::Mul || b->op == Op::Div || b->op == Op::Mod)) {
            const bool doubles = b->op == Op::Mul && is_word(e->type) && is_constant(b->b) && b->b->value > 1 && std::has_single_bit(static_cast<std::uint32_t>(b->b->value));
            if (!doubles) {
                b->in_place = true;
                return e;
            }
            b->op = Op::Shl;
            b->b = f_.constant(Type::U16, std::countr_zero(static_cast<std::uint32_t>(b->b->value)));
        }
        Node* n = f_.make(Op::Update, e->type);
        n->a = e->a;
        n->b = b->b;
        n->binary = b->op;
        return update(n);
    }

    // What a number is divided by, when the rest is asked for: its sign says nothing about that.
    Node* positive_divisor(Node* b) {
        const bool turns = (b->type == Type::I32 || b->type == Type::I16) && is_constant(b) && b->value < 0 && b->value != (b->type == Type::I32 ? std::numeric_limits<std::int32_t>::min() : std::numeric_limits<std::int16_t>::min());
        return turns ? f_.constant(b->type, -b->value) : b;
    }

    // Whether a product of longs by this is the other sign's, turned over.
    static bool turns_sign(std::int32_t v) { return v < 0 && v != std::numeric_limits<std::int32_t>::min() && (v >= -15 || std::has_single_bit(static_cast<std::uint32_t>(-v))); }

    Node* update(Node* e) {
        if (e->binary == Op::Sub && is_constant(e->b) && e->type != Type::Far) {
            e->binary = Op::Add;
            e->b = f_.constant(e->b->type, as_type(-e->b->value, e->b->type));
        }
        if (e->binary == Op::Mod) e->b = positive_divisor(e->b);
        if (e->binary == Op::Sub && is_word(e->type))
            if (Node* const less = turned_over(f_, *e->b, made())) {
                e->binary = Op::Add;
                e->b = less;
            }
        if (e->type == Type::I32 && e->binary == Op::Mul && is_constant(e->b) && !e->old_value && !e->is_volatile && !has_effect(*e->a) && turns_sign(e->b->value)) {
            Node* now = f_.make(Op::Load, e->type);
            now->a = e->a;
            Node* n = f_.make(Op::Assign, e->type);
            n->a = e->a;
            n->b = made()(Op::Mul, e->type, now, e->b);
            return n;
        }
        if (size_of(e->type) == 4 && e->type != Type::Far && is_constant(e->b) && std::has_single_bit(static_cast<std::uint32_t>(e->b->value))) {
            const auto u = static_cast<std::uint32_t>(e->b->value);
            const Op by = e->binary == Op::Mul ? Op::Shl : e->binary == Op::Div && !is_signed(e->type) ? Op::Shr : e->binary;
            if (by != e->binary) {
                e->binary = by;
                e->b = f_.constant(Type::U16, std::countr_zero(u));
            } else if (e->binary == Op::Mod && !is_signed(e->type)) {
                e->binary = Op::And;
                e->b = f_.constant(e->type, static_cast<std::int32_t>(u - 1));
            }
        }
        if (is_byte(e->type) && (e->binary == Op::Shl || works_on_low_bits(e->binary)) && e->binary != Op::Shl) {
            if (Node* n = narrowed(e->b, e->type)) e->b = n;
        }
        return e;
    }

    static bool is_plain_load(const Node* e) { return e->op == Op::Load && is_word(e->type) && !e->is_volatile; }
    // One byte of a word in memory, made a word again (with its sign, when the type has one).
    Node* byte_of(Node* load, std::int32_t at, Type type) {
        Node* b = f_.make(Op::Load, is_signed(type) ? Type::I8 : Type::U8);
        b->a = at ? moved(load->a, at) : load->a;
        Node* c = f_.make(Op::Cast, type);
        c->a = b;
        return c;
    }

    // A value of 4 bytes made of its halves.
    Node* halves(Node* low, Node* high, Type type) {
        Node* n = f_.make(Op::MakeFar, type);
        n->a = high;
        n->b = low;
        return n;
    }
    // (long)high << 16 | low, either way round.
    Node* joined(Node* e) {
        if (e->type == Type::Far || (e->op != Op::Or && e->op != Op::Add && e->op != Op::Xor)) return e;
        const auto is_high = [](const Node* x) { return x->op == Op::MakeFar && x->type != Type::Far && is_constant(x->b) && x->b->value == 0; };
        const auto is_low = [](const Node* x) { return x->op == Op::Cast && size_of(x->a->type) <= 2 && !is_signed(x->a->type); };
        if (is_high(e->a) && is_low(e->b)) return halves(convert(e->b, Type::U16), e->a->a, e->type);
        if (is_high(e->b) && is_low(e->a)) return halves(convert(e->a, Type::U16), e->b->a, e->type);
        if (is_constant(e->b) && e->b->value != 0 && (e->b->value & 0xFFFF) == 0 && is_low(e->a))
            return halves(convert(e->a, Type::U16), f_.constant(Type::U16, static_cast<std::int32_t>(static_cast<std::uint32_t>(e->b->value) >> 16)), e->type);
        return e;
    }

    MakeNode made() {
        return [this](Op op, Type type, Node* a, Node* b) {
            Node* n = f_.make(op, type);
            n->a = a;
            n->b = b;
            return with_type(one(n), type);
        };
    }
    // An address and what is added to it: the numbers there go to a name's own.
    void in_an_address(Node* e) {
        if (is_constant(e->b)) return;
        e->b = taken_out(f_, e->b, made());
        if ((e->a->op != Op::LocalAddress && e->a->op != Op::GlobalAddress) || e->b->op != Op::Add || !is_constant(e->b->b)) return;
        e->a = moved(e->a, as_type(e->b->b->value, Type::I16));
        e->b = e->b->a;
    }

    Node* binary(Node* e) {
        if (is_constant(e->a) && is_constant(e->b) && e->type != Type::Far) {
            if (const auto v = compute(e->op, e->type, e->a->value, e->b->value)) return f_.constant(e->type, *v);
            return e;
        }
        if (is_constant(e->a) && is_commutative(e->op)) std::swap(e->a, e->b);
        if (e->of_address || e->type == Type::Far) {
            if (e->op == Op::Add) in_an_address(e);
        } else if (Node* const n = put_together(f_, *e, made())) return n;
        if (is_word(e->type) && !is_constant(e->b) && (e->op == Op::Sub || e->op == Op::And || e->op == Op::Or) && is_same_value(*e->a, *e->b)) return e->op == Op::Sub ? f_.constant(e->type, 0) : e->a;
        if (!is_constant(e->b)) return size_of(e->type) == 4 ? joined(e) : e;
        if (size_of(e->type) == 4)
            if (Node* made = joined(e); made != e) return made;
        std::int32_t v = e->b->value;
        if (e->op == Op::Sub) {   // (one way to add a constant)
            e->op = Op::Add;
            v = as_type(-v, e->b->type);
            e->b = f_.constant(e->b->type, v);
        }
        switch (e->op) {
        case Op::Add:
            if (v == 0) return e->a;
            if (e->a->op == Op::LocalAddress || e->a->op == Op::GlobalAddress) return moved(e->a, as_type(v, Type::I16));
            if (e->a->op == Op::Add && is_constant(e->a->b)) {
                Node* n = f_.make(Op::Add, e->type);
                n->a = e->a->a;
                n->b = f_.constant(e->b->type, as_type(static_cast<std::int32_t>(static_cast<std::uint32_t>(v) + static_cast<std::uint32_t>(e->a->b->value)), e->b->type));
                n->of_address = e->of_address || e->a->of_address;
                return one(n);
            }
            break;
        case Op::Mul:
            if (v == 1) return e->a;
            if (v == 0 && !has_effect(*e->a)) return f_.constant(e->type, 0);
            if ((e->type == Type::I32 && turns_sign(v)) || (is_word(e->type) && as_type(v, Type::I16) == -1)) {   // the other sign's product, and that turned over
                Node* n = f_.make(Op::Negate, e->type);
                e->b = f_.constant(e->type, as_type(is_word(e->type) ? 1 : -v, e->type));
                n->a = binary(e);
                return n;
            }
            if (size_of(e->type) == 4 && e->type != Type::Far && std::has_single_bit(static_cast<std::uint32_t>(v))) {
                e->op = Op::Shl;
                e->b = f_.constant(Type::U16, std::countr_zero(static_cast<std::uint32_t>(v)));
                return binary(e);
            }
            break;
        case Op::Div:
        case Op::Mod: {
            if (v == 1 && e->op == Op::Div) return e->a;
            if (e->op == Op::Mod) e->b = positive_divisor(e->b);
            if (int_never_overflows() && e->op == Op::Div && e->type == Type::I16 && e->a->op == Op::Negate && e->a->type == e->type && v > 2 && !std::has_single_bit(static_cast<std::uint32_t>(v))) {   // -x / 7
                e->a = e->a->a;
                e->b = f_.constant(e->type, -v);
                return e;
            }
            const auto u = static_cast<std::uint32_t>(v);
            if (is_signed(e->type) || e->type == Type::Far || u == 0 || (u & (u - 1)) != 0) break;
            const bool rest = e->op == Op::Mod;
            e->op = rest ? Op::And : Op::Shr;
            e->b = f_.constant(rest ? e->type : Type::U16, rest ? static_cast<std::int32_t>(u - 1) : std::countr_zero(u));
            return binary(e);
        }
        case Op::Shl:
            if (v == 0) return e->a;
            if (v == 16 && size_of(e->type) == 4 && e->type != Type::Far) return halves(f_.constant(Type::U16, 0), convert(e->a, Type::U16), e->type);
            break;
        case Op::Or: case Op::Xor:
            if (v == 0) return e->a;
            break;
        case Op::Shr:
            if (v == 0) return e->a;
            if (v == 8 && is_word(e->type) && is_plain_load(e->a)) return byte_of(e->a, 1, e->type);
            break;
        case Op::And:
            if (v == 0 && !has_effect(*e->a)) return f_.constant(e->type, 0);
            if (as_type(v, Type::I16) == -1 && is_word(e->type)) return e->a;
            if (size_of(e->type) == 4 && e->type != Type::Far && (static_cast<std::uint32_t>(v) >> 16) == 0) {   // the low half's bits only
                Node* n = f_.make(Op::And, Type::U16);
                n->a = convert(e->a, Type::U16);
                n->b = f_.constant(Type::U16, v);
                return convert(one(n), e->type);
            }
            // a byte made wider, and bits it has
            if (e->a->op == Op::Cast && e->a->a->type == Type::U8 && is_word(e->type) && (v & 0xFF) == 0xFF) return e->a;
            if ((v & 0xFFFF) == 0xFF && is_word(e->type) && is_plain_load(e->a)) return byte_of(e->a, 0, Type::U16);
            break;
        default: break;
        }
        return e;
    }

    // `top: if (!test) goto out; ...; goto top; out:` has its test at the bottom, and once more before the loop.
    // What a comparison of a variable with a number gives before step `at`, when a number was put in the variable just before.
    std::optional<bool> known_at(std::size_t at, const Node& test) const {
        const bool compares = test.op == Op::Compare && is_constant(test.b);   // (else: whether it is not 0)
        const Node& read = compares ? *test.a : test;
        if (read.op != Op::Load || read.is_volatile || read.a->op != Op::LocalAddress || size_of(read.type) > 2) return std::nullopt;
        const Node& variable = *read.a;
        while (at-- > 0 && f_.body[at].kind == Step::Kind::Evaluate && f_.body[at].value) {
            const Node& e = *f_.body[at].value;
            if (e.op != Op::Assign || e.a->op != Op::LocalAddress || e.is_volatile || has_effect(*e.b)) return std::nullopt;
            if (e.a->local != variable.local) continue;
            if (e.a->value != variable.value || size_of(e.type) != size_of(read.type) || !is_constant(e.b)) return std::nullopt;
            return compares ? holds(test.relation, read.type, as_type(e.b->value, read.type), as_type(test.b->value, read.type)) : as_type(e.b->value, read.type) != 0;
        }
        return std::nullopt;
    }

    // The comparison before step `at`, with the number a variable has just been given there in the variable's place; null when there is none.
    Node* with_number(std::size_t at, const Node& test) {
        if (test.op != Op::Compare || is_constant(test.b)) return nullptr;
        for (Node* Node::* side : {&Node::a, &Node::b}) {
            const Node& read = *(test.*side);
            if (read_local(read) < 0 || size_of(read.type) != 2) continue;
            for (std::size_t s = at; s-- > 0 && f_.body[s].kind == Step::Kind::Evaluate && f_.body[s].value;) {
                const Node& e = *f_.body[s].value;
                if (e.op != Op::Assign || e.a->op != Op::LocalAddress || e.is_volatile || has_effect(*e.b)) break;
                if (e.a->local != read.a->local) continue;
                if (e.a->value != 0 || size_of(e.type) != 2 || !is_constant(e.b)) break;
                Node* n = f_.make(test.op, test.type);
                *n = test;
                n->*side = f_.constant(read.type, as_type(e.b->value, read.type));
                n = comparison(n);
                if (is_constant(n)) return nullptr;
                if (n->op == Op::Compare && is_constant(n->b) && n->b->value == as_type(e.b->value, read.type)) n->b->local = read.a->local;
                return n;
            }
        }
        return nullptr;
    }

    static const Node* without_casts(const Node* e) {
        while (e->op == Op::Cast && size_of(e->type) >= size_of(e->a->type)) e = e->a;
        return e;
    }
    // The local that is read, and nothing else.
    static int read_local(const Node& e) {
        return e.op == Op::Load && !e.is_volatile && e.a->op == Op::LocalAddress && e.a->value == 0 ? e.a->local : -1;
    }
    struct Enclosing {
        std::size_t from, to;
    };
    // `for (i = 0; i < n; i++)` where nothing else asks for i: how often it runs is counted, down to 0.
    void count_times() {
        std::vector<Enclosing> counted;
        for (std::size_t top = 1; top + 2 < f_.body.size(); ++top)
            if (f_.body[top].kind == Step::Kind::Label && f_.body[top + 1].kind == Step::Kind::Branch) count_times(top, counted);
    }
    void count_times(std::size_t top, std::vector<Enclosing>& counted) {
        std::vector<Step>& body = f_.body;
        const Step test = body[top + 1];
        if (test.value->op != Op::Compare) return;
        std::size_t back = top + 2;
        while (back < body.size() && !(body[back].kind == Step::Kind::Jump && body[back].label == body[top].label)) ++back;
        if (back + 1 >= body.size() || body[back + 1].kind != Step::Kind::Label) return;
        // the step: the last thing it does, or the first
        const auto steps = [&](std::size_t s) { return s > top + 1 && body[s].kind == Step::Kind::Evaluate && body[s].value && body[s].value->op == Op::Update; };
        const bool at_the_start = !steps(back - 1) && steps(top + 2);
        const std::size_t stepped = at_the_start ? top + 2 : back - 1;
        const Step last = body[stepped];
        if (stepped <= top + 1 || last.kind != Step::Kind::Evaluate || !last.value || last.value->op != Op::Update || last.value->is_volatile ||
            last.value->a->op != Op::LocalAddress || last.value->a->value != 0 || !is_constant(last.value->b) ||
            (last.value->binary != Op::Add && last.value->binary != Op::Sub)) return;
        const int counter = last.value->a->local;
        const Type type = last.value->type;
        const std::int32_t step = last.value->binary == Op::Add ? last.value->b->value : -last.value->b->value;
        // the number it starts with
        std::size_t start = top;
        while (start-- > 0) {
            const Step& s = body[start];
            if (s.kind != Step::Kind::Evaluate) return;
            if (s.value && s.value->op == Op::Assign && s.value->a->op == Op::LocalAddress && s.value->a->local == counter) break;
        }
        if (start >= top) return;
        const Node& first = *body[start].value;
        if (first.is_volatile || first.a->value != 0 || first.type != type || !is_constant(first.b)) return;
        // the test: it goes on while the counter `goes_on` the limit
        Relation goes_on = test.when ? opposite(test.value->relation) : test.value->relation;
        const Node* limit = test.value->b;
        if (read_local(*without_casts(test.value->a)) != counter) {
            if (read_local(*without_casts(limit)) != counter) return;
            limit = test.value->a;
            goes_on = swapped(goes_on);
        }
        const Type compared = test.value->a->type;
        // nothing else has to do with the counter, nothing in the loop changes the limit, and there is one way in and one way out
        std::vector<Count> of(f_.locals.size()), inside(f_.locals.size());
        std::vector<bool> own(static_cast<std::size_t>(f_.labels), false);
        const auto is_inside = [&](std::size_t s) { return s >= top && s <= back; };
        for (std::size_t s = 0; s < body.size(); ++s) {
            if (body[s].value) {
                count(*body[s].value, of);
                if (is_inside(s)) count(*body[s].value, inside);
            }
            if (is_inside(s) && body[s].kind == Step::Kind::Label) own[static_cast<std::size_t>(body[s].label)] = true;
        }
        const auto at = static_cast<std::size_t>(counter);
        const Local& variable = f_.locals[at];
        if (variable.is_volatile || variable.is_record || variable.arrives() || size_of(type) != variable.size || of[at].reads != 1 || of[at].writes != 1 || of[at].others != 1) return;
        for (std::size_t s = 0; s < body.size(); ++s) {
            if (body[s].kind == Step::Kind::Label || s == top + 1) continue;
            if (is_inside(s) && body[s].kind == Step::Kind::Return) return;
            const auto crosses = [&](int label) { return label >= 0 && own[static_cast<std::size_t>(label)] != is_inside(s); };
            if (crosses(body[s].label) || std::any_of(body[s].cases.begin(), body[s].cases.end(), [&](const Case& c) { return crosses(c.label); })) return;
            if (s != back && body[s].label == body[top].label && body[s].kind != Step::Kind::Evaluate) return;
        }
        Node* times = nullptr;
        Node* never = nullptr;   // whether it does not run at all
        if (is_constant(limit)) {
            std::int32_t runs = 0;
            for (std::int32_t v = as_type(first.b->value, type); holds(goes_on, compared, as_type(v, compared), as_type(limit->value, compared)); ++runs) {
                if (runs == 32767) return;
                v = as_type(v + step, type);
            }
            if (runs == 0) return;
            times = f_.constant(Type::I16, runs);
        } else {
            const int bound = read_local(*limit);
            if (bound < 0 || !is_word(type) || !is_word(compared) || limit->type != compared) return;
            const auto b = static_cast<std::size_t>(bound);
            if (f_.locals[b].is_volatile || f_.locals[b].is_record || of[b].others != 0 || inside[b].writes != 0) return;
            const bool with_sign = is_signed(compared), through = goes_on == Relation::LessEqual, until = goes_on == Relation::NotEqual;
            if (!(goes_on == Relation::Less || until || (through && with_sign))) return;
            const std::int32_t from = as_type(first.b->value, compared);
            if (from < 0 || step < 1 || (step & (step - 1)) != 0 || (step != 1 && (!with_sign || until))) return;
            if (until && from != 0) return;
            const std::int32_t more = step - 1 - from + (through ? 1 : 0);
            const auto read = [&] {
                Node* n = f_.make(Op::Load, compared);
                *n = *limit;
                return n;
            };
            times = read();
            if (more != 0) {
                Node* n = f_.make(more > 0 ? Op::Add : Op::Sub, compared);
                n->a = times;
                n->b = f_.constant(compared, more > 0 ? more : -more);
                times = n;
            }
            if (step != 1) {
                Node* n = f_.make(Op::Shr, Type::U16);
                n->a = with_type(times, Type::U16);
                n->b = f_.constant(Type::U16, step == 2 ? 1 : step == 4 ? 2 : 3);
                if (step > 8) return;
                times = n;
            }
            never = f_.make(Op::Compare, test.value->type);
            never->a = read();
            never->b = f_.constant(compared, from);
            never->relation = opposite(until || (!with_sign && from == 0) ? Relation::NotEqual : swapped(through ? Relation::LessEqual : Relation::Less));
        }
        if (!goes_on_at(back + 1, test.label)) {   // (the test that leads out goes: a case's code may have been moved behind the loop)
            Step out;
            out.kind = Step::Kind::Jump;
            out.label = test.label;
            body.insert(body.begin() + static_cast<std::ptrdiff_t>(back) + 1, out);
            for (Enclosing& e : counted) {
                if (e.from > back) ++e.from;
                if (e.to > back) ++e.to;
            }
        }
        Local down;
        down.type = Type::I16;
        const int left = static_cast<int>(f_.locals.size());
        f_.locals.push_back(down);
        const auto address = [&] {
            Node* n = f_.make(Op::LocalAddress, Type::U16);
            n->local = left;
            return n;
        };
        Step give;
        give.value = f_.make(Op::Assign, Type::I16);
        give.value->a = address();
        give.value->b = with_type(times, Type::I16);
        Step take = last;
        take.value = f_.make(Op::Update, Type::I16);
        take.value->binary = Op::Add;
        take.value->a = address();
        take.value->b = f_.constant(Type::I16, -1);
        Step again;
        again.kind = Step::Kind::Branch;
        again.repeats = true;
        again.label = f_.labels++;
        again.value = f_.make(Op::Compare, Type::I16);
        again.value->relation = Relation::NotEqual;
        again.value->a = f_.make(Op::Load, Type::I16);
        again.value->a->a = address();
        again.value->b = f_.constant(Type::I16, 0);
        give.enters = give.counts = never != nullptr;
        Step in;
        in.kind = Step::Kind::Label;
        in.label = again.label;
        for (std::size_t s = stepped; s + 1 < back; ++s) body[s] = body[s + 1];
        body[back - 1] = take;
        body[back] = again;
        if (never) {
            const auto around = std::count_if(counted.begin(), counted.end(), [&](const Enclosing& e) { return e.from < top && top < e.to; });
            f_.spare_words = std::max(f_.spare_words, static_cast<int>(around) + 1);
            body[top] = test;
            body[top].value = never;
            body[top].when = true;
            body[top + 1] = give;
            body.insert(body.begin() + static_cast<std::ptrdiff_t>(top) + 2, in);
            enter_behind(top);
            for (Enclosing& e : counted)
                if (e.to > top) ++e.to;
            counted.push_back({top, back + 1});
        } else {
            body[top] = give;
            body[top + 1] = in;
        }
        body.erase(body.begin() + static_cast<std::ptrdiff_t>(start));
        for (Enclosing& e : counted) {
            if (e.from > start) --e.from;
            if (e.to > start) --e.to;
        }
    }

    // The test at the bottom of a loop that is entered only while a variable is over 0, and takes 1 off it last of all: whether it is 0 yet.
    void count_down(std::size_t top, std::size_t back) {
        std::vector<Step>& body = f_.body;
        Step& again = body[back];
        const Node& test = *again.value;
        if (test.op != Op::Compare || !is_constant(test.b) || test.b->value != 0 || test.a->op != Op::Load || test.a->is_volatile || test.a->a->op != Op::LocalAddress ||
            test.a->a->value != 0 || size_of(test.a->type) > 2 || !is_signed(test.a->type) || test.relation != (again.when ? Relation::Greater : Relation::LessEqual)) return;
        const int local = test.a->a->local;
        const Step& last = body[back - 1];
        if (last.kind != Step::Kind::Evaluate || !last.value || last.value->op != Op::Update || last.value->a->op != Op::LocalAddress || last.value->a->local != local ||
            last.value->type != test.a->type || !is_constant(last.value->b)) return;
        const std::int32_t by = as_type(last.value->b->value, last.value->type);
        if (!(last.value->binary == Op::Sub && by == 1) && !(last.value->binary == Op::Add && by == -1)) return;
        std::vector<Count> of(f_.locals.size()), inside(f_.locals.size());
        const auto is_inside = [&](std::size_t s) { return s > top && s <= back; };
        std::vector<bool> own(static_cast<std::size_t>(f_.labels), false);
        for (std::size_t s = 0; s < body.size(); ++s) {
            if (body[s].value) count(*body[s].value, is_inside(s) ? inside : of);
            if (is_inside(s) && body[s].kind == Step::Kind::Label) own[static_cast<std::size_t>(body[s].label)] = true;
        }
        const auto at = static_cast<std::size_t>(local);
        if (f_.locals[at].is_volatile || f_.locals[at].is_record || of[at].others != 0 || inside[at].others != 1 || inside[at].writes != 0) return;   // (that one is the change)
        const auto enters = [&](int label) { return label >= 0 && own[static_cast<std::size_t>(label)]; };
        for (std::size_t s = 0; s < body.size(); ++s)
            if (!is_inside(s) && body[s].kind != Step::Kind::Label &&
                (enters(body[s].label) || std::any_of(body[s].cases.begin(), body[s].cases.end(), [&](const Case& c) { return enters(c.label); }))) return;
        Node* n = f_.make(Op::Compare, test.type);
        *n = test;
        n->relation = again.when ? Relation::NotEqual : Relation::Equal;
        again.value = n;
    }

    // (a call alone does not count: Microsoft C asks it once more where the loop begins)
    static bool changes_variable(const Node& e) {
        if (e.op == Op::Assign || e.op == Op::Update || e.op == Op::Copy) return true;
        for (const Node* k : {e.a, e.b, e.c})
            if (k && changes_variable(*k)) return true;
        return std::ranges::any_of(e.arguments, [](const Node* k) { return changes_variable(*k); });
    }
    std::ptrdiff_t ways_to(int label) const {
        std::ptrdiff_t n = 0;
        for (const Step& s : f_.body) {
            if (s.kind != Step::Kind::Label && s.label == label) ++n;
            n += std::ranges::count_if(s.cases, [&](const Case& c) { return c.label == label; });
        }
        return n;
    }
    // What is done when a loop is entered goes behind the test at `test`.
    void enter_behind(std::size_t test) {
        std::size_t from = test;
        while (from > 0 && f_.body[from - 1].enters) --from;
        const auto at = [&](std::size_t s) { return f_.body.begin() + static_cast<std::ptrdiff_t>(s); };
        std::rotate(at(from), at(test), at(test + 1));
    }

    // A test that only leaves out a jump is made the other way round.
    void over_jumps() {
        std::vector<Step>& body = f_.body;
        for (std::size_t i = 0; i + 2 < body.size(); ++i) {
            if (body[i].kind != Step::Kind::Branch || body[i + 1].kind != Step::Kind::Jump || body[i + 2].kind != Step::Kind::Label || body[i].label != body[i + 2].label) continue;
            const bool alone = ways_to(body[i].label) == 1;
            body[i].when = !body[i].when;
            body[i].label = body[i + 1].label;
            body[i].leaves = true;
            body.erase(body.begin() + static_cast<std::ptrdiff_t>(i) + 1, body.begin() + static_cast<std::ptrdiff_t>(i) + (alone ? 3 : 2));
        }
    }
    // The last jump back to the label at `top`; 0: no loop.
    std::size_t end_of_loop(std::size_t top) const {
        for (std::size_t n = f_.body.size(); n-- > top + 1;) {
            const Step& s = f_.body[n];
            if ((s.kind == Step::Kind::Jump || s.kind == Step::Kind::Branch) && s.label == f_.body[top].label) return n;
        }
        return 0;
    }
    // Where the steps from `at` on, which only work something out, end the function; 0: they do not.
    std::size_t end_of_function(std::size_t at) const {
        while (at < f_.body.size() && f_.body[at].kind == Step::Kind::Evaluate) ++at;
        return at < f_.body.size() && f_.body[at].kind == Step::Kind::Return ? at : 0;
    }
    // The first test of a loop gives no variable a value, and nothing before it does.
    bool only_asks(std::size_t top) const {
        for (std::size_t i = top + 1; i < f_.body.size(); ++i) {
            const Step& s = f_.body[i];
            if (s.value && changes_variable(*s.value)) return false;
            if (s.kind != Step::Kind::Evaluate) return s.kind == Step::Kind::Branch;
        }
        return false;
    }
    // Whether there is nothing but the function's end at a label, with no result.
    bool gives_nothing_at(int label) const {
        const auto is_it = [&](const Step& s) { return s.kind == Step::Kind::Label && s.label == label; };
        const auto here = std::ranges::find_if(f_.body, is_it);
        const auto next = std::find_if(here, f_.body.end(), [](const Step& s) { return s.kind != Step::Kind::Label; });
        return here != f_.body.end() && (next == f_.body.end() || (next->kind == Step::Kind::Return && !next->value));
    }
    // Whether no label between two places is asked for from elsewhere.
    bool closed(std::size_t from, std::size_t to) const {
        for (std::size_t i = from; i < to; ++i) {
            if (f_.body[i].kind != Step::Kind::Label) continue;
            const int label = f_.body[i].label;
            for (std::size_t k = 0; k < f_.body.size(); ++k) {
                if (k >= from && k < to) continue;
                const Step& s = f_.body[k];
                if (k + 1 != from && s.kind != Step::Kind::Label && s.label == label && !entered_by_test(from, i, k)) return false;
                if (std::ranges::any_of(s.cases, [&](const Case& c) { return c.label == label; })) return false;
            }
        }
        return true;
    }
    // (`if (x || y) return 3;`: the first test leads to the label straight behind the second)
    bool entered_by_test(std::size_t from, std::size_t label, std::size_t way) const {
        return way < from && std::all_of(f_.body.begin() + static_cast<std::ptrdiff_t>(from), f_.body.begin() + static_cast<std::ptrdiff_t>(label), [](const Step& s) { return s.kind == Step::Kind::Label; });
    }
    // `while (x) { ...; if (y) return 3; }`: back to the test, which is then made in one place, and what ends the function stays where it is. When the
    // loop is left by a `break` at its start, what ends the function is moved behind it all the same.
    void returns_at_end() {
        std::vector<Step>& body = f_.body;
        for (std::size_t top = 0; top + 1 < body.size(); ++top) {
            if (body[top].kind != Step::Kind::Label) continue;
            const std::size_t back = end_of_loop(top);
            if (back == 0 || body[back].kind != Step::Kind::Jump) continue;
            const auto at = [&](std::size_t n) { return body.begin() + static_cast<std::ptrdiff_t>(n); };
            std::size_t test = top + 1;
            while (body[test].kind == Step::Kind::Evaluate) ++test;
            if (body[test].kind != Step::Kind::Branch) continue;
            const std::size_t first_end = end_of_function(test + 1);
            if (first_end != 0 && (first_end + 1 >= back || body[first_end + 1].kind != Step::Kind::Label || body[first_end + 1].label != body[test].label)) continue;
            if (Step& last = body[back - 1]; first_end == 0 && back - 1 > test && last.kind == Step::Kind::Branch && gives_nothing_at(last.label)) {
                last.label = body[top].label;
                last.when = !last.when;
                body[back] = {};
                body[back].kind = Step::Kind::Return;
                continue;
            }
            // the labels that lead to the test once more, and those behind the loop
            std::size_t on = back;
            while (body[on - 1].kind == Step::Kind::Label && on - 1 > test) --on;
            std::size_t past = back + 1;
            while (past < body.size() && body[past].kind == Step::Kind::Label) ++past;
            const auto one_of = [&](int label, std::size_t from, std::size_t to) { return std::any_of(at(from), at(to), [&](const Step& s) { return s.kind == Step::Kind::Label && s.label == label; }); };
            if (on == back || body[on - 1].kind != Step::Kind::Return) continue;
            std::size_t over = on - 1;
            while (over > test && !(body[over].kind == Step::Kind::Branch && one_of(body[over].label, on, back))) --over;
            if (over <= std::max(test, first_end) || !closed(over + 1, on)) continue;
            if (std::ranges::any_of(body, [&](const Step& s) { return std::ranges::any_of(s.cases, [&](const Case& c) { return one_of(c.label, on, back); }); })) continue;
            std::ptrdiff_t out = 0;
            for (std::size_t i = 1; i < body.size(); ++i) {
                if (body[i].kind == Step::Kind::Label || !one_of(body[i].label, back + 1, past)) continue;
                // (`if (x || y) break;` has a jump of its own, which both tests lead to)
                out += 1 + (body[i].kind == Step::Kind::Jump && body[i - 1].kind == Step::Kind::Label ? ways_to(body[i - 1].label) : 0);
            }
            const bool in_place = first_end == 0 && (out > 1 || (!body[test].leaves && one_of(body[test].label, back + 1, past)));
            for (Step& s : body)
                if (s.kind != Step::Kind::Label && one_of(s.label, on, back)) s.label = body[top].label;
            body[over].leaves = true;
            std::vector<Step> ends(at(over + 1), at(on));
            if (in_place) {
                body.erase(at(on), at(back + 1));
                continue;
            }
            Step label;
            label.kind = Step::Kind::Label;
            label.label = f_.labels++;
            after_loops_.push_back(label.label);
            Step away;
            away.kind = Step::Kind::Jump;
            away.label = label.label;
            away.leaves = true;
            body.erase(at(over + 1), at(back + 1));
            body.insert(at(over + 1), away);
            if (first_end != 0) {   // `while (1) { if (x) return 0; ...; if (y) return 3; }`: the first one stands behind the loop, too
                Step here = label;
                here.label = f_.labels++;
                after_loops_.push_back(here.label);
                body[test].when = !body[test].when;
                body[test].label = here.label;
                std::vector<Step> first(at(test + 1), at(first_end + 1));
                body.insert(at(over + 2), first.begin(), first.end());
                body.insert(at(over + 2), here);
                body.erase(at(test + 1), at(first_end + 1));
            }
            body.push_back(label);
            body.insert(body.end(), ends.begin(), ends.end());
        }
    }
    // `if (x) return 3;` in a loop: what ends the function stands after the loop. Not where the loop begins (see below).
    void ends_after_loops() {
        std::vector<Step>& body = f_.body;
        for (std::size_t top = 0; top < body.size(); ++top) {
            if (body[top].kind != Step::Kind::Label) continue;
            const std::size_t back = end_of_loop(top);
            if (back == 0) continue;
            std::vector<Step> moved;
            bool begins = body[back].kind == Step::Kind::Jump && only_asks(top);
            std::size_t end = back;
            for (std::size_t i = top + 1; i < end; ++i) {
                if (body[i].kind == Step::Kind::Evaluate) continue;
                const bool first = std::exchange(begins, false);
                if (body[i].kind != Step::Kind::Branch) continue;
                const std::size_t last = end_of_function(i + 1);
                if (first || last == 0 || last + 1 >= end || body[last + 1].kind != Step::Kind::Label || body[last + 1].label != body[i].label) continue;
                Step label;
                label.kind = Step::Kind::Label;
                label.label = f_.labels++;
                body[i].when = !body[i].when;
                body[i].label = label.label;
                moved.push_back(label);
                after_loops_.push_back(label.label);
                const auto from = body.begin() + static_cast<std::ptrdiff_t>(i) + 1, to = body.begin() + static_cast<std::ptrdiff_t>(last) + 1;
                std::move(from, to, std::back_inserter(moved));
                body.erase(from, to);
                end -= last - i;
            }
            if (moved.empty()) continue;
            if (const std::size_t last = body[end].leaves ? end_of_function(end + 1) : 0; last != 0) {   // (see `returns_at_end`)
                body.insert(body.begin() + static_cast<std::ptrdiff_t>(last) + 1, moved.begin(), moved.end());
                continue;
            }
            Step past;
            past.kind = Step::Kind::Jump;
            past.leaves = true;
            const bool falls = body[end].kind == Step::Kind::Branch || (end + 1 < body.size() && body[end + 1].kind == Step::Kind::Label);
            if (falls) {
                const bool labelled = end + 1 < body.size() && body[end + 1].kind == Step::Kind::Label;
                past.label = labelled ? body[end + 1].label : f_.labels++;
                moved.insert(moved.begin(), past);
                if (!labelled) {
                    Step label;
                    label.kind = Step::Kind::Label;
                    label.label = past.label;
                    moved.push_back(label);
                }
            }
            body.insert(body.begin() + static_cast<std::ptrdiff_t>(end) + 1, moved.begin(), moved.end());
        }
    }
    // A loop that begins with `if (x) return 0;`: the test and what ends the function stand at its end, and it is entered there.
    void tests_at_the_end() {
        std::vector<Step>& body = f_.body;
        for (std::size_t top = 0; top + 1 < body.size(); ++top) {
            if (body[top].kind != Step::Kind::Label) continue;
            const std::size_t back = end_of_loop(top);
            if (back == 0 || body[back].kind != Step::Kind::Jump) continue;
            std::size_t test = top + 1;
            while (body[test].kind == Step::Kind::Evaluate) ++test;
            const std::size_t last = body[test].kind == Step::Kind::Branch ? end_of_function(test + 1) : 0;
            if (last == 0 || last + 2 >= back || !only_asks(top) || body[last + 1].kind != Step::Kind::Label || body[last + 1].label != body[test].label) continue;
            Step enter;
            enter.kind = Step::Kind::Jump;
            enter.label = body[top].label;
            // (top .. last) and (last + 1 .. back - 1) change places
            const auto at = [&](std::size_t n) { return body.begin() + static_cast<std::ptrdiff_t>(n); };
            body.erase(at(back));
            std::rotate(at(top), at(last + 1), at(back));
            body.insert(at(top), enter);
            top += back - last;
        }
    }

    // `if (x) break;` at the end of the loop from `top` to the jump at `back`: the other way round, back to the test, which is then made in one place.
    bool breaks_at_end(std::size_t top, std::size_t back, int out) {
        std::vector<Step>& body = f_.body;
        std::size_t after = back + 1;
        while (after < body.size() && body[after].kind == Step::Kind::Label && body[after].label != out) ++after;
        if (after == body.size() || body[after].kind != Step::Kind::Label) return false;
        const auto erase = [&](std::size_t from) { body.erase(body.begin() + static_cast<std::ptrdiff_t>(from), body.begin() + static_cast<std::ptrdiff_t>(back) + 1); };
        if (Step& last = body[back - 1]; back > top + 2 && last.kind == Step::Kind::Branch && last.label == out) {
            last.when = !last.when;
            last.label = body[top].label;
            erase(back);
            return true;
        }
        if (back < top + 5 || body[back - 1].kind != Step::Kind::Label || body[back - 2].kind != Step::Kind::Jump || body[back - 2].label != out) return false;
        Step& over = body[back - 3];
        const int label = body[back - 1].label;
        const auto leads = [&](const Step& s) { return (s.kind != Step::Kind::Label && s.label == label) || std::ranges::any_of(s.cases, [&](const Case& c) { return c.label == label; }); };
        if (over.kind != Step::Kind::Branch || over.label != label || std::ranges::count_if(body, leads) != 1) return false;
        over.label = body[top].label;
        erase(back - 2);
        return true;
    }
    // Whether what stands at `at` is the label, or a jump there.
    bool goes_on_at(std::size_t at, int label) const {
        for (; at < f_.body.size() && f_.body[at].kind == Step::Kind::Label; ++at)
            if (f_.body[at].label == label) return true;
        return at < f_.body.size() && f_.body[at].kind == Step::Kind::Jump && f_.body[at].label == label;
    }
    void turn_loops() {
        std::vector<Step>& body = f_.body;
        for (std::size_t top = 0; top + 1 < body.size(); ++top) {
            if (body[top].kind != Step::Kind::Label || body[top + 1].kind != Step::Kind::Branch) continue;
            const Step test = body[top + 1];
            if (std::ranges::find(after_loops_, test.label) != after_loops_.end()) continue;
            const auto back = std::find_if(body.begin() + static_cast<std::ptrdiff_t>(top) + 2, body.end(),
                                           [&](const Step& s) { return s.kind == Step::Kind::Jump && s.label == body[top].label; });
            if (back == body.end()) continue;
            const auto last = std::find_if(back + 1, body.end(), [&](const Step& s) { return s.kind == Step::Kind::Jump && s.label == body[top].label; });
            if (last != body.end() || back + 1 == body.end() || ((back + 1)->kind != Step::Kind::Label && (back + 1)->kind != Step::Kind::Jump)) continue;
            const bool leaves = std::any_of(back + 1, body.end(), [&](const Step& s) { return s.kind == Step::Kind::Label && s.label == test.label; });
            if (!leaves) continue;
            if (!goes_on_at(static_cast<std::size_t>(back - body.begin()) + 1, test.label)) {   // (a case's code may have been moved behind the loop)
                Step out;
                out.kind = Step::Kind::Jump;
                out.label = test.label;
                body.insert(back + 1, out);
                --top;   // (the same loop again)
                continue;
            }
            if (breaks_at_end(top, static_cast<std::size_t>(back - body.begin()), test.label)) continue;
            const int inside = f_.labels++;
            Step again = test;
            again.repeats = true;
            const bool empty = back - body.begin() == static_cast<std::ptrdiff_t>(top) + 2;
            if (empty && (changes_variable(*test.value) || has_effect(*test.value))) {   // nothing but a test
                again.when = !test.when;
                again.label = inside;
                *back = again;
                body[top + 1] = {};
                body[top + 1].kind = Step::Kind::Label;
                body[top + 1].label = inside;
                continue;
            }
            if (changes_variable(*test.value)) {   // the test is made in one place: the loop starts by jumping to it
                again.when = !test.when;
                again.label = inside;
                const int asks = body[top].label;
                const auto at = back - body.begin();
                body[top] = {};
                body[top].kind = Step::Kind::Jump;
                body[top].label = asks;
                body[top + 1] = {};
                body[top + 1].kind = Step::Kind::Label;
                body[top + 1].label = inside;
                Step label;
                label.kind = Step::Kind::Label;
                label.label = asks;
                body[static_cast<std::size_t>(at)] = label;
                body.insert(body.begin() + at + 1, again);
                continue;
            }
            again.when = !test.when;
            again.label = inside;
            *back = again;
            const int old = body[top].label;
            const auto known = known_at(top, *test.value);
            body[top] = test;
            const bool asked_from_elsewhere = std::any_of(body.begin(), body.end(), [&](const Step& s) {
                return (s.kind != Step::Kind::Label && s.label == old) || std::any_of(s.cases.begin(), s.cases.end(), [&](const Case& c) { return c.label == old; });
            });
            if (known && *known != test.when && !asked_from_elsewhere) {   // `i = 0; i < 10`: it goes in, whatever happens
                body[top] = {};
                body[top].kind = Step::Kind::Label;
                body[top].label = f_.labels++;
            } else if (Node* first = asked_from_elsewhere ? nullptr : with_number(top, *test.value)) {
                body[top].value = condition(first, body[top].when);
            }
            body[top + 1] = {};
            body[top + 1].kind = Step::Kind::Label;
            body[top + 1].label = inside;
            const bool used = std::any_of(body.begin(), body.end(), [&](const Step& s) {
                return s.label == old || std::any_of(s.cases.begin(), s.cases.end(), [&](const Case& c) { return c.label == old; });
            });
            if (used) {   // (something else jumps to the test)
                Step label;
                label.kind = Step::Kind::Label;
                label.label = old;
                body.insert(body.begin() + static_cast<std::ptrdiff_t>(top), label);
            }
            const auto bottom = std::find_if(body.begin(), body.end(), [&](const Step& s) { return s.kind == Step::Kind::Branch && s.repeats && s.label == inside; });
            for (std::size_t s = 0; s + 1 < body.size(); ++s)
                if (body[s].kind == Step::Kind::Branch && body[s + 1].kind == Step::Kind::Label && body[s + 1].label == inside) enter_behind(s);
            count_down(static_cast<std::size_t>(std::find_if(body.begin(), body.end(), [&](const Step& s) { return s.kind == Step::Kind::Label && s.label == inside; }) - body.begin()) - 1,
                       static_cast<std::size_t>(bottom - body.begin()));
        }
    }

    Function& f_;
    std::vector<int> after_loops_;   // the labels of what ends the function and was moved behind a loop
};

}  // namespace

void simplify(Function& function) { Simplifier(function).run(); }

}  // namespace cb::build::codegen16
