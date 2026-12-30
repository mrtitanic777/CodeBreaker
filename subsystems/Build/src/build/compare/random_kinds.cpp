// cb-unity: alone
#include "build/compare/random_kinds.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <utility>

#include "build/compare/compiler_run_32.hpp"

namespace cb::build::compare {

namespace {

struct Type {
    int bytes = 2;
    bool is_signed = true, is_float = false;
    bool operator==(const Type&) const = default;
};
struct Value {
    std::int64_t i = 0;   // (an unsigned number of 8 bytes: its bits)
    double f = 0;
};

// A number as its type holds it.
std::int64_t held(std::int64_t v, Type t, int width = 0) {
    const int bits = width != 0 ? width : 8 * t.bytes;
    if (bits >= 64) return v;
    const std::uint64_t mask = (std::uint64_t{1} << bits) - 1, low = static_cast<std::uint64_t>(v) & mask;
    return static_cast<std::int64_t>(t.is_signed && (low >> (bits - 1)) != 0 ? low | ~mask : low);
}
// Floats keep to what 4 bytes hold exactly, whatever the number of bits a compiler works with.
bool is_exact(double v) { return std::abs(v) <= 1048576.0 && std::floor(v * 8) == v * 8; }

struct Node;
using NodeP = std::shared_ptr<Node>;

// Where a value is: a variable, a member, or an element whose index is `index & mask`.
struct Place {
    std::string before, after;
    Type type;
    int slot = 0, mask = 0, stride = 0, width = 0;   // width: of a bit field; a mask below 0: the index as it is, of so many elements
    bool is_global = false;
    NodeP index;
};
// ... and a record.
struct Whole {
    Place at;
    int record = 0;
};
struct Function;
struct Argument {
    NodeP value;
    std::optional<Whole> whole;
};
enum class Op : std::uint8_t { Number, Load, Negate, Complement, Not, Cast, Add, Sub, Mul, Div, Mod, And, Or, Xor, Shl, Shr, Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual, AndAnd, OrOr, Choose, Call };
struct Node {
    Op op = Op::Number;
    Type type;
    std::vector<NodeP> of;
    Value value;                       // Number
    Place place;                       // Load; Call: the member of the record that is given
    bool is_silent = false;            // Cast: C does it by itself
    bool is_safe = false;              // in the form that nothing goes wrong in
    const Function* called = nullptr;
    std::vector<Argument> arguments;
};

// The C written.
struct Writer {
    int word = 2;
    std::string out;
    int indent = 0;
    void line(const std::string& s) { out += std::string(static_cast<std::size_t>(indent) * 4, ' ') + s + "\n"; }

    std::string name(Type t) const {
        if (t.is_float) return t.bytes == 4 ? "float" : "double";
        const std::string_view sign = t.is_signed ? "" : "unsigned ";
        if (t.bytes == 1) return t.is_signed ? "char" : "unsigned char";
        if (t.bytes == word) return t.is_signed ? "int" : "unsigned";
        return std::string(sign) + (t.bytes == 2 ? "short" : t.bytes == 4 ? "long" : word == 2 ? "long long" : "__int64");
    }
    std::string number(std::int64_t v, Type t) const {
        if (t.bytes == 8 && word == 2) {        // (no number of the C is as big)
            const std::uint64_t bits = static_cast<std::uint64_t>(v);
            const std::string low = std::format("(unsigned long long)0x{:X}UL", bits & 0xFFFFFFFFu);
            return std::format("({}){}", name(t), bits >> 32 == 0 ? low.substr(20) : std::format("((unsigned long long)0x{:X}UL << 32 | {})", bits >> 32, low));
        }
        const std::string_view end = t.bytes == 8 ? (t.is_signed ? "i64" : "ui64") : t.bytes > word ? (t.is_signed ? "L" : "UL") : t.is_signed ? "" : "U";
        if (!t.is_signed) return std::format("{}{}", static_cast<std::uint64_t>(v), end);
        if (v >= 0) return std::format("{}{}", v, end);
        const std::int64_t least = held(std::int64_t{1} << (8 * std::max(t.bytes, word) - 1), {std::max(t.bytes, word), true});
        return v == least ? std::format("(-{}{} - 1)", -(v + 1), end) : std::format("(-{}{})", -v, end);
    }
    std::string text(const Place& p) const { return p.before + (!p.index ? "" : p.mask < 0 ? text(*p.index) : std::format("({}) & {}", text(*p.index), p.mask)) + p.after; }
    std::string text(const std::vector<Argument>& arguments) const {
        std::string all;
        for (const Argument& a : arguments) all += (all.empty() ? "" : ", ") + (a.whole ? text(a.whole->at) : text(*a.value));
        return all;
    }
    std::string text(const Node& n) const;
};

std::string_view sign_of(Op op) {
    switch (op) {
    case Op::Add: return "+"; case Op::Sub: return "-"; case Op::Mul: return "*"; case Op::Div: return "/"; case Op::Mod: return "%"; case Op::And: return "&"; case Op::Or: return "|";
    case Op::Xor: return "^"; case Op::Shl: return "<<"; case Op::Shr: return ">>"; case Op::Equal: return "=="; case Op::NotEqual: return "!="; case Op::Less: return "<"; case Op::LessEqual: return "<=";
    case Op::Greater: return ">"; case Op::GreaterEqual: return ">="; case Op::AndAnd: return "&&"; case Op::OrOr: return "||";
    default: return "?";
    }
}

struct Frame {
    std::vector<Value> slots, given;   // given: what the function returns
};
enum class Flow : std::uint8_t { Next, Break, Continue, Return };
struct TooLong {};

// The program worked out.
class Run {
public:
    Run(int word, std::vector<Value> globals) : word_(word), globals_(std::move(globals)) {}

    Value& at(const Place& p, Frame& f) {
        int more = 0;
        if (p.index) {
            const std::int64_t i = value(*p.index, f).i;
            if (p.mask < 0 && (i < 0 || i >= -p.mask)) throw TooLong{};     // (past the end: another program)
            more = static_cast<int>(p.mask < 0 ? i : i & p.mask) * p.stride;
        }
        return (p.is_global ? globals_ : f.slots).at(static_cast<std::size_t>(p.slot + more));
    }
    Value value(Node& n, Frame& f);
    std::vector<Value> called(const Function& f, const std::vector<Argument>& arguments, Frame& from);
    void copy(const Whole& to, std::vector<Value> from, Frame& f) {
        for (std::size_t i = 0; i < from.size(); ++i) slot(to, i, f) = from[i];
    }
    std::vector<Value> whole(const Whole& w, int slots, Frame& f) {
        std::vector<Value> out;
        for (int i = 0; i < slots; ++i) out.push_back(slot(w, static_cast<std::size_t>(i), f));
        return out;
    }
    void step() {
        if (++steps_ > 150'000) throw TooLong{};
    }
    // a op b in the type of both, or nothing where C leaves open what it gives. `wraps`: as unsigned numbers.
    static std::optional<Value> arithmetic(Op op, Value a, Value b, Type t, bool wraps = false);

    bool rewrote = false;                          // an expression has another form now: once more from the start
    std::map<std::pair<int, long>, Value> huge;    // the elements of the huge arrays that something was put in
    std::vector<std::uint32_t> results;

private:
    Value& slot(const Whole& w, std::size_t i, Frame& f) {
        const int more = w.at.index ? static_cast<int>(value(*w.at.index, f).i & w.at.mask) * w.at.stride : 0;
        return (w.at.is_global ? globals_ : f.slots).at(static_cast<std::size_t>(w.at.slot + more) + i);
    }
    int word_;
    std::vector<Value> globals_;
    std::size_t steps_ = 0;
};

struct Statement {
    std::function<void(Writer&)> write;
    std::function<Flow(Run&, Frame&)> run;
};
using Block = std::shared_ptr<std::vector<Statement>>;

struct Field {
    std::string name;
    Type type;
    int count = 0, width = 0;   // 0: no array, no bit field
};
struct Record {
    std::string name;
    std::vector<Field> fields;
    int slots = 0;
};
struct Function {
    std::string name, head;   // head: all in front of `{`
    Type result;
    int record = -1;          // of the result
    std::vector<Type> parameters;
    std::vector<int> records;   // of the parameters; -1: none
    int slots = 0;
    bool is_pure = false;       // changes nothing outside: any number of calls may stand in an expression
    Block body;
};

Flow run_block(const Block& b, Run& r, Frame& f) {
    for (const Statement& s : *b) {
        r.step();
        if (const Flow flow = s.run(r, f); flow != Flow::Next) return flow;
    }
    return Flow::Next;
}
void write_block(const Block& b, Writer& w) {
    ++w.indent;
    for (const Statement& s : *b) s.write(w);
    --w.indent;
}

std::string Writer::text(const Node& n) const {
    const Type t = n.type, u = {t.bytes, false};
    const auto k = [&](std::size_t i) { return text(*n.of[i]); };
    switch (n.op) {
    case Op::Number: {
        if (!t.is_float) return number(n.value.i, t);
        const std::string s = std::format("{:.3f}{}", std::abs(n.value.f), t.bytes == 4 ? "F" : "");
        return n.value.f < 0 ? "(-" + s + ")" : s;
    }
    case Op::Load: return n.place.width != 0 ? std::format("(({}){})", name(t), text(n.place)) : text(n.place);   // (what a bit field is made is not the same with every compiler)
    case Op::Negate: return n.is_safe && !t.is_float ? std::format("(({})(0 - ({}){}))", name(t), name(u), k(0)) : std::format("(-{})", k(0));
    case Op::Complement: return std::format("(~{})", k(0));
    case Op::Not: return std::format("(!{})", k(0));
    case Op::Cast:
        if (n.is_safe) return t.is_float ? std::format("(({})({} & 1023))", name(t), k(0)) : std::format("(({})1)", name(t));
        return n.is_silent ? k(0) : std::format("(({}){})", name(t), k(0));
    case Op::Choose: return std::format("({} ? {} : {})", k(0), k(1), k(2));
    case Op::Call: return std::format("{}({}){}", n.called->name, text(n.arguments), n.place.after);
    case Op::Div: case Op::Mod:
        if (n.is_safe && !t.is_float) return std::format("({} {} ({})(({} & 15) + 1))", k(0), sign_of(n.op), name(t), k(1));
        break;
    default: break;
    }
    if (n.is_safe && t.is_float) return k(0);
    if (n.is_safe && n.op == Op::Shl) return std::format("(({})(({}){} << {}))", name(t), name(u), k(0), k(1));
    if (n.is_safe) return std::format("(({0})(({1}){2} {3} ({1}){4}))", name(t), name(u), k(0), sign_of(n.op), k(1));
    return std::format("({} {} {})", k(0), sign_of(n.op), k(1));
}

std::optional<Value> Run::arithmetic(Op op, Value a, Value b, Type t, bool wraps) {
    if (t.is_float) {
        const double v = op == Op::Add ? a.f + b.f : op == Op::Sub ? a.f - b.f : op == Op::Mul ? a.f * b.f : b.f == 0 ? 1e30 : a.f / b.f;
        return is_exact(v) ? std::optional(Value{0, v}) : std::nullopt;
    }
    const std::int64_t x = held(a.i, t), y = held(b.i, t);
    const auto ux = static_cast<std::uint64_t>(x), uy = static_cast<std::uint64_t>(y);
    const auto whole = [&](std::uint64_t v) { return Value{held(static_cast<std::int64_t>(v), t), 0}; };
    const std::int64_t least = held(static_cast<std::int64_t>(std::uint64_t{1} << (8 * t.bytes - 1)), t);
    const bool counts = t.is_signed && !wraps;
    switch (op) {
    case Op::Add: case Op::Sub: {
        const Value v = whole(op == Op::Add ? ux + uy : ux - uy);
        if (counts && (op == Op::Add ? (y >= 0 ? v.i < x : v.i >= x) : (y >= 0 ? v.i > x : v.i <= x))) return std::nullopt;
        return v;
    }
    case Op::Mul: {
        const Value v = whole(ux * uy);
        if (!counts || x == 0 || y == 0) return v;
        if ((x == -1 && y == least) || (y == -1 && x == least)) return std::nullopt;
        if (t.bytes < 8 ? x * y != v.i : v.i / y != x) return std::nullopt;
        return v;
    }
    case Op::Div: case Op::Mod:
        if (y == 0 || (t.is_signed && y == -1 && x == least)) return std::nullopt;
        if (!t.is_signed) return Value{static_cast<std::int64_t>(op == Op::Div ? ux / uy : ux % uy), 0};
        return Value{op == Op::Div ? x / y : x % y, 0};
    case Op::And: return whole(ux & uy);
    case Op::Or: return whole(ux | uy);
    case Op::Xor: return whole(ux ^ uy);
    default: return std::nullopt;
    }
}

Value Run::value(Node& n, Frame& f) {
    step();
    const Type t = n.type;
    const auto k = [&](std::size_t i) { return value(*n.of[i], f); };
    const auto rewrite = [&] {
        n.is_safe = true;
        rewrote = true;
    };
    switch (n.op) {
    case Op::Number: return n.value;
    case Op::Load: return at(n.place, f);
    case Op::Call: {
        const std::vector<Value> given = called(*n.called, n.arguments, f);
        return given.at(static_cast<std::size_t>(n.place.slot));
    }
    case Op::Not: return {n.of[0]->type.is_float ? k(0).f == 0 : k(0).i == 0, 0};
    case Op::Complement: return {held(~k(0).i, t), 0};
    case Op::Negate: {
        const Value a = k(0);
        if (t.is_float) return {0, a.f == 0 ? 0.0 : -a.f};
        const auto v = arithmetic(Op::Sub, {}, a, t, n.is_safe);
        if (v) return *v;
        rewrite();
        return a;
    }
    case Op::Cast: {
        const Type from = n.of[0]->type;
        if (n.is_safe && !t.is_float) return {1, 0};
        const Value a = k(0);
        if (from.is_float && t.is_float) return a;
        if (t.is_float) {
            const double v = from.bytes == 8 && !from.is_signed ? static_cast<double>(static_cast<std::uint64_t>(a.i)) : static_cast<double>(a.i);
            if (n.is_safe) return {0, static_cast<double>(a.i & 1023)};
            if (is_exact(v)) return {0, v};
            rewrite();
            return {};
        }
        if (!from.is_float) return {held(a.i, t), 0};
        const auto v = static_cast<std::int64_t>(a.f);
        if (held(v, t) == v) return {v, 0};
        rewrite();
        return {1, 0};
    }
    case Op::AndAnd: return {(n.of[0]->type.is_float ? k(0).f != 0 : k(0).i != 0) && (n.of[1]->type.is_float ? k(1).f != 0 : k(1).i != 0), 0};
    case Op::OrOr: return {(n.of[0]->type.is_float ? k(0).f != 0 : k(0).i != 0) || (n.of[1]->type.is_float ? k(1).f != 0 : k(1).i != 0), 0};
    case Op::Choose: {
        const Value v = k(k(0).i != 0 ? 1 : 2);
        return t.is_float ? v : Value{held(v.i, t), 0};
    }
    case Op::Equal: case Op::NotEqual: case Op::Less: case Op::LessEqual: case Op::Greater: case Op::GreaterEqual: {
        const Type a = n.of[0]->type, b = n.of[1]->type;
        const Value x = k(0), y = k(1);
        int order = 0;
        if (a.is_float) order = x.f < y.f ? -1 : x.f > y.f ? 1 : 0;
        else {
            const int bytes = std::max({a.bytes, b.bytes, word_});
            const Type both = {bytes, !((!a.is_signed && a.bytes == bytes) || (!b.is_signed && b.bytes == bytes))};
            const std::int64_t p = held(x.i, both), q = held(y.i, both);
            order = p == q ? 0 : both.is_signed ? (p < q ? -1 : 1) : static_cast<std::uint64_t>(p) < static_cast<std::uint64_t>(q) ? -1 : 1;
        }
        const Op op = n.op;
        return {op == Op::Equal ? order == 0 : op == Op::NotEqual ? order != 0 : op == Op::Less ? order < 0 : op == Op::LessEqual ? order <= 0 : op == Op::Greater ? order > 0 : order >= 0, 0};
    }
    case Op::Shl: case Op::Shr: {
        const std::int64_t a = held(k(0).i, t);
        const auto by = static_cast<int>(k(1).i);
        if (n.op == Op::Shr) return {t.is_signed ? a >> by : static_cast<std::int64_t>(static_cast<std::uint64_t>(a) >> by), 0};
        const std::int64_t v = held(static_cast<std::int64_t>(static_cast<std::uint64_t>(a) << by), t);
        if (t.is_signed && !n.is_safe && (a < 0 || (v >> by) != a)) rewrite();
        return {v, 0};
    }
    default: break;
    }
    const Value a = k(0);
    if (n.is_safe && t.is_float) return a;
    Value b = k(1);
    if (n.is_safe && (n.op == Op::Div || n.op == Op::Mod)) b.i = (b.i & 15) + 1;
    const auto v = arithmetic(n.op, a, b, t, n.is_safe);
    if (v) return *v;
    rewrite();
    return a;
}

std::vector<Value> Run::called(const Function& f, const std::vector<Argument>& arguments, Frame& from) {
    Frame own;
    for (const Argument& a : arguments) {
        if (a.whole) {
            const std::vector<Value> all = whole(*a.whole, static_cast<int>(a.whole->at.width), from);
            own.slots.insert(own.slots.end(), all.begin(), all.end());
        } else own.slots.push_back(value(*a.value, from));
    }
    own.slots.resize(static_cast<std::size_t>(f.slots));
    run_block(f.body, *this, own);
    return own.given;
}

class Maker {
public:
    Maker(std::uint32_t seed, Kind kind, int word, bool own_stack, bool long_long)
        : random_(seed), kind_(kind), word_(word), own_stack_(own_stack), has_eight_(word == 4 || long_long), has_floats_(seed % 2 != 0), has_wide_(seed % 4 == 0) {}

    std::optional<KindProgram> run();

private:
    // --- drawing ---
    int pick(int n) { return static_cast<int>(random_() % static_cast<std::uint32_t>(n)); }
    template <class T>
    const T& any(const std::vector<T>& of) { return of[static_cast<std::size_t>(pick(static_cast<int>(of.size())))]; }
    // (the loops with several ways in are for numbers of all kinds)
    bool has(Kind k) const { return kind_ == k || kind_ == Kind::All || (kind_ == Kind::Jumps && ((k == Kind::Floats && has_floats_) || (k == Kind::Wide && has_wide_))); }

    Type int_type() const { return {word_, true}; }
    Type widest(Type a) const { return a.bytes < word_ ? int_type() : a; }
    Type of_both(Type a, Type b) const {
        if (a.is_float || b.is_float) return {8, true, true};
        a = widest(a);
        b = widest(b);
        return a.bytes != b.bytes ? (a.bytes > b.bytes ? a : b) : Type{a.bytes, a.is_signed && b.is_signed};
    }
    Type whole_type() {
        if (kind_ == Kind::Longs && pick(2)) return {4, pick(2) == 0};
        const bool is_wide = has(Kind::Wide) && pick(2) == 0;
        const int bytes = is_wide ? (has_eight_ && pick(3) != 0 ? 8 : 4) : pick(8) == 0 ? 4 : pick(2) ? word_ : pick(2) ? 1 : 2;
        return {bytes, pick(3) != 0};
    }
    Type type() { return has(Kind::Floats) && pick(3) == 0 ? Type{pick(2) ? 4 : 8, true, true} : whole_type(); }

    // --- expressions ---
    static NodeP make(Op op, Type t, std::vector<NodeP> of) {
        auto n = std::make_shared<Node>();
        n->op = op;
        n->type = t;
        n->of = std::move(of);
        return n;
    }
    static NodeP number(std::int64_t v, Type t) {
        NodeP n = make(Op::Number, t, {});
        n->value.i = held(v, t);
        return n;
    }
    NodeP number() {
        static const std::vector<std::int64_t> kNumbers = {0, 1, 2, 3, 4, 5, 7, 8, 10, 15, 16, 31, 48, 100, 127, 128, 255, 256, 1000, 4096, 32767, 32768, 65535, 65536, 100000, 0x7FFFFFFF, 0x80000000LL, 0xFFFF0000LL, 0x123456789LL, -1, -2, -3, -7, -100, -128, -129, -32768, -65536};
        return number(any(kNumbers), widest(whole_type()));
    }
    static NodeP load(const Place& p, int word) {
        NodeP n = make(Op::Load, p.width != 0 ? Type{word, p.type.is_signed} : p.type, {});
        n->place = p;
        return n;
    }
    NodeP cast(NodeP v, Type t, bool is_silent) {
        // (of an unsigned number of 8 bytes Visual C++ 2.0 makes no floating one)
        if (word_ == 4 && t.is_float && v->type == Type{8, false}) v = cast(v, {8, true}, false);
        if (is_silent && v->type.is_float == t.is_float && (t.is_float || v->type == t)) return v;
        NodeP n = make(Op::Cast, t, {std::move(v)});
        n->is_silent = is_silent;
        return n;
    }
    static bool is_known(const Node& n) { return n.op != Op::Load && n.op != Op::Call && std::ranges::all_of(n.of, [](const NodeP& k) { return is_known(*k); }); }
    NodeP binary(Op op, NodeP a, NodeP b) {
        const Type t = of_both(a->type, b->type);
        NodeP n = make(op, t, {cast(a, t.is_float ? t : a->type, true), cast(b, t.is_float ? t : b->type, true)});
        // (a division by something that is known to be 0 is an error, even where it is never done)
        n->is_safe = !t.is_float && (op == Op::Div || op == Op::Mod) && is_known(*b);
        return n;
    }
    NodeP compared(Op op, NodeP a, NodeP b) {
        NodeP n = binary(op, std::move(a), std::move(b));
        n->type = int_type();
        return n;
    }
    NodeP shifted(Op op, NodeP a, NodeP by) {
        const Type t = widest(a->type);
        return make(op, t, {std::move(a), binary(Op::And, std::move(by), number(8 * t.bytes - 1, int_type()))});
    }

    // All that can be read or, `changed`, written here.
    std::vector<Place> places(bool changed, bool floats) {
        std::vector<Place> all;
        const auto add = [&](const Place& p) { if (p.type.is_float == floats) all.push_back(p); };
        for (int again = 0; again < 2; ++again)
            for (const Place& p : variables_) add(p);
        if (!changed)
            for (const Place& p : counters_) add(p);
        for (const Whole& w : wholes_) add(member(w, !changed));
        if (changed && is_pure_) return all;
        for (const Place& p : globals_) add(p);
        for (const Place& p : arrays_)
            if (p.type.is_float == floats) all.push_back(element(p, true));
        for (const Whole& w : global_wholes_) add(member(one_of(w, true), !changed));
        return all;
    }
    Place element(Place array, bool may_vary) {   // (its slot, mask and stride are there)
        if (may_vary && pick(3)) array.index = simple();
        else {
            const int i = pick(array.mask + 1);
            array.before += std::to_string(i);
            array.slot += i * array.stride;
        }
        return array;
    }
    Whole one_of(Whole array, bool may_vary) {
        array.at = element(array.at, may_vary);
        return array;
    }
    Place member(const Whole& w, bool /*read*/) {
        const Record& r = records_[static_cast<std::size_t>(w.record)];
        const int which = pick(static_cast<int>(r.fields.size()));
        return member(w, which, r.fields[static_cast<std::size_t>(which)].count == 0 ? 0 : pick(r.fields[static_cast<std::size_t>(which)].count));
    }
    Place member(const Whole& w, int which, int element) const {
        const Record& r = records_[static_cast<std::size_t>(w.record)];
        int slot = 0;
        for (int i = 0; i < which; ++i) slot += std::max(r.fields[static_cast<std::size_t>(i)].count, 1);
        const Field& f = r.fields[static_cast<std::size_t>(which)];
        Place p = w.at;
        p.after += "." + f.name + (f.count != 0 ? std::format("[{}]", element) : "");
        p.slot += slot + element;
        p.type = f.type;
        p.width = f.width;
        return p;
    }
    // A variable or a number, without a call.
    NodeP simple() {
        std::vector<Place> all = counters_;
        for (const Place& p : variables_)
            if (!p.type.is_float) all.push_back(p);
        return all.empty() || pick(6) == 0 ? number() : load(any(all), word_);
    }
    NodeP leaf(bool floats) {
        if (recent_ && !floats && pick(3) == 0) return pick(3) ? half(recent_) : recent_;
        if (pick(4) == 0) {
            if (!floats) return number();
            NodeP n = make(Op::Number, {pick(2) ? 4 : 8, true, true}, {});
            n->value.f = (pick(800) - 300) / 8.0;
            return n;
        }
        const std::vector<Place> all = places(false, floats);
        return all.empty() ? (floats ? cast(simple(), {8, true, true}, false) : number()) : load(any(all), word_);
    }
    std::vector<Argument> arguments_for(const Function& f, int depth) {
        std::vector<Argument> out;
        for (std::size_t i = 0; i < f.parameters.size(); ++i) {
            if (f.records[i] >= 0) out.push_back({nullptr, whole_of(f.records[i])});
            else out.push_back({cast(value(depth, f.parameters[i].is_float), f.parameters[i], true), std::nullopt});
        }
        return out;
    }
    // (a parameter of a record is as wide as its slots: `width` of its place says how many)
    Whole whole_of(int record) {
        std::vector<Whole> all;
        for (const Whole& w : wholes_)
            if (w.record == record) all.push_back(w);
        for (const Whole& w : global_wholes_)
            if (w.record == record) all.push_back(one_of(w, true));
        Whole w = any(all);
        w.at.width = records_[static_cast<std::size_t>(record)].slots;
        return w;
    }
    NodeP call_of(const Function& f, int depth) {
        NodeP n = make(Op::Call, f.result, {});
        n->called = &f;
        n->arguments = arguments_for(f, depth);
        if (f.record >= 0) {   // one of the members of what it gives
            const Place m = member(Whole{{}, f.record}, true);
            n->place = m;
            n->type = m.type;
        }
        return n;
    }
    NodeP pure_call(int depth, bool floats) {
        std::vector<const Function*> all;
        for (const Function& f : functions_)
            if (f.is_pure && (f.record >= 0 || f.result.is_float == floats)) all.push_back(&f);
        if (all.empty()) return leaf(floats);
        NodeP n = call_of(*any(all), depth);
        if (n->place.width != 0) {   // (a bit field: a cast says what it is made)
            const Type t = {word_, n->type.is_signed};
            n->type = t;
            n = cast(n, t, false);
        }
        return n->type.is_float == floats ? n : floats ? cast(n, {8, true, true}, false) : cast(n, int_type(), false);
    }
    NodeP value(int depth, bool floats = false) {
        if (depth <= 0 || pick(5) == 0) return leaf(floats);
        if (pick(has(Kind::Inline) || has(Kind::Records) || has(Kind::Conventions) ? 4 : 10) == 0) return pure_call(depth - 1, floats);
        const auto a = [&] { return value(depth - 1, floats); };
        if (floats) {
            switch (pick(10)) {
            case 0: case 1: return binary(Op::Add, a(), a());
            case 2: case 3: return binary(Op::Sub, a(), a());
            case 4: case 5: return binary(Op::Mul, a(), a());
            case 6: {
                NodeP n = make(Op::Number, {8, true, true}, {});
                n->value.f = 1 << (1 + pick(3));
                return binary(Op::Div, a(), n);
            }
            case 7: return make(Op::Negate, {8, true, true}, {cast(a(), {8, true, true}, true)});
            case 8: return cast(value(depth - 1), {pick(2) ? 4 : 8, true, true}, false);
            default: return choose(depth, floats);
            }
        }
        static constexpr Op kPlain[] = {Op::Add, Op::Add, Op::Sub, Op::Sub, Op::Mul, Op::And, Op::Or, Op::Xor, Op::Div, Op::Mod};
        if (has(Kind::Floats) && pick(8) == 0) return cast(value(depth - 1, true), widest(whole_type()), false);
        switch (pick(20)) {
        case 0: case 1: return shifted(pick(2) ? Op::Shl : Op::Shr, a(), pick(3) ? number(pick(8 * word_), int_type()) : simple());
        case 2: {
            NodeP v = a();
            const Type t = widest(v->type);
            return make(pick(2) ? Op::Negate : Op::Complement, t, {std::move(v)});
        }
        case 3: return make(Op::Not, int_type(), {a()});
        case 4: case 5: return cast(a(), whole_type(), false);
        case 6: return choose(depth, floats);
        case 7: case 8: return test(depth - 1);
        case 9: return binary(Op::Mul, cast(a(), {has(Kind::Wide) && has_eight_ ? 8 : 4, pick(2) == 0}, false), a());
        default: return binary(kPlain[pick(10)], a(), a());
        }
    }
    NodeP choose(int depth, bool floats) {
        NodeP a = value(depth - 1, floats), b = value(depth - 1, floats);
        const Type t = of_both(a->type, b->type);
        return make(Op::Choose, t, {test(depth - 1), cast(a, floats ? t : a->type, true), cast(b, floats ? t : b->type, true)});
    }
    NodeP test(int depth) {
        static constexpr Op kRelations[] = {Op::Equal, Op::NotEqual, Op::Less, Op::LessEqual, Op::Greater, Op::GreaterEqual};
        const int kind = pick(8);
        if (depth > 0 && kind < 2) return make(kind == 0 ? Op::AndAnd : Op::OrOr, int_type(), {test(depth - 1), test(depth - 1)});
        const bool floats = has(Kind::Floats) && pick(3) == 0;
        return compared(kRelations[pick(6)], value(depth, floats), value(depth, floats));
    }

    // --- statements ---
    void put(Statement s) { block_->push_back(std::move(s)); }
    Block inside(const std::function<void()>& make_it) {
        const Block outer = std::exchange(block_, std::make_shared<std::vector<Statement>>());
        make_it();
        return std::exchange(block_, outer);
    }
    Block body(int depth) {
        return inside([&] {
            for (int n = 1 + pick(3); n > 0; --n) statement(depth);
        });
    }
    std::string fresh(std::string_view letter) { return std::format("{}{}", letter, named_++); }
    // One of the words of a long, as LOWORD and HIWORD take it.
    NodeP half(const NodeP& of) {
        const Type word = {2, pick(2) == 0};
        if (pick(3) == 0) return cast(of, word, false);
        const NodeP from = pick(2) ? cast(of, {4, false}, true) : of;
        return cast(make(Op::Shr, from->type, {from, number(16, int_type())}), word, false);
    }
    // A long that is put somewhere, compared in the very next step, and wanted after that: as a whole, or a word of it.
    void longs() {
        const auto only_longs = [&](bool changed) {
            std::vector<Place> all = places(changed, false);
            std::erase_if(all, [](const Place& p) { return p.type.bytes != 4 || p.width != 0; });
            return all;
        };
        const std::vector<Place> to = only_longs(true), from = only_longs(false);
        if (to.empty() || from.empty()) return assignment();
        const auto one = [&] { return load(any(from), word_); };
        static constexpr Op kPlain[] = {Op::Sub, Op::Sub, Op::Add, Op::And, Op::Or, Op::Xor};
        const int kind = pick(6);
        const NodeP put_there = kind < 2 ? one() : kind < 4 ? binary(kPlain[pick(6)], one(), pick(2) ? one() : number()) : kind == 4 ? cast(value(1), {4, pick(2) == 0}, false) : value(2);
        const Place place = any(to);
        std::vector<Place> all{place};
        if (const Place other = any(to); pick(3) == 0 && !place.index && !other.index && (other.slot != place.slot || other.is_global != place.is_global)) all.push_back(other);
        assign(std::move(all), put_there);
        const NodeP kept = load(place, word_);
        if (!place.index) recent_ = kept;
        static constexpr Op kRelations[] = {Op::Less, Op::LessEqual, Op::Greater, Op::GreaterEqual, Op::Equal, Op::NotEqual};
        const NodeP asked = compared(kRelations[pick(6)], pick(3) ? kept : put_there, pick(3) ? number(number()->value.i, {4, pick(2) == 0}) : one());
        const auto wanted = [&] {
            const std::vector<Place> places_for_it = places(true, false);
            const NodeP first = pick(4) ? half(kept) : kept;
            assign({any(places_for_it)}, pick(2) ? first : binary(kPlain[pick(6)], first, pick(2) ? half(kept) : simple()));
        };
        const auto few = [&] {
            return inside([&] {
                if (pick(2)) wanted();
                else assignment();
            });
        };
        if (pick(4) == 0) {     // (its answer is a number)
            assign({any(places(true, false))}, pick(2) ? asked : make(Op::Choose, int_type(), {asked, cast(half(kept), int_type(), false), number(pick(100), int_type())}));
        } else if (pick(4) == 0) {
            const Statement out = leave();
            put({[=](Writer& w) { w.line(std::format("if ({}) {{", w.text(*asked))); ++w.indent; out.write(w); --w.indent; w.line("}"); },
                 [=](Run& r, Frame& f) { return r.value(*asked, f).i != 0 ? out.run(r, f) : Flow::Next; }});
        } else {
            put_condition(asked, few(), pick(2) ? few() : nullptr);
        }
        if (pick(3)) wanted();
        else if (pick(2)) call_statement();
    }
    // A variable of a block inside, which the C there declares itself.
    Place inner_variable(std::string_view letter, Type t) {
        Place p;
        p.before = fresh(letter);
        p.type = t;
        p.slot = slots_++;
        return p;
    }

    // to = value, a = b = value, a = b += value; a sum that overflows is a plain `=` instead.
    void assign(std::vector<Place> to, NodeP v) {
        struct Step {
            Place place;
            Op op = Op::Number;   // Number: =
        };
        static constexpr Op kChanges[] = {Op::Add, Op::Sub, Op::Mul, Op::And, Op::Or, Op::Xor};
        const auto steps = std::make_shared<std::vector<Step>>();
        const Type last = to.back().type;
        for (Place& p : to) steps->push_back({std::move(p), pick(has(Kind::Chains) ? 2 : 4) == 0 && !v->type.is_float && !last.is_float ? kChanges[pick(6)] : Op::Number});
        for (Step& s : *steps)
            if (s.place.type.is_float || (s.place.width != 0 && s.op == Op::Mul)) s.op = Op::Number;
        const NodeP from = cast(std::move(v), last, true);
        put({[=](Writer& w) {
                 std::string all;
                 for (const Step& s : *steps) all += w.text(s.place) + (s.op == Op::Number ? " = " : std::format(" {}= ", sign_of(s.op)));
                 w.line(all + w.text(*from) + ";");
             },
             [=, this](Run& r, Frame& f) {
                 Value v = r.value(*from, f);
                 Type t = from->type;
                 for (auto s = steps->rbegin(); s != steps->rend(); ++s) {
                     Value& at = r.at(s->place, f);
                     if (s->op != Op::Number) {
                         const Type mine = s->place.width != 0 ? Type{word_, s->place.type.is_signed} : s->place.type;
                         const auto made = Run::arithmetic(s->op, at, v, of_both(mine, t));
                         if (made) v = *made;
                         else {
                             s->op = Op::Number;
                             r.rewrote = true;
                         }
                     }
                     if (!s->place.type.is_float) v.i = held(v.i, s->place.type, s->place.width);
                     at = v;
                     t = s->place.width != 0 ? Type{word_, s->place.type.is_signed} : s->place.type;
                 }
                 return Flow::Next;
             }});
    }
    void assignment() {
        const bool floats = has(Kind::Floats) && pick(3) == 0;
        std::vector<Place> all = places(true, floats);
        if (all.empty()) return assign({variables_.front()}, value(2, variables_.front().type.is_float));
        std::vector<Place> to{any(all)};
        if (has(Kind::Chains) && pick(3))
            for (int n = 1 + pick(3); n > 0; --n) {   // (places of their own, whose addresses nothing in the statement changes)
                const Place p = any(all);
                if (p.index || to.front().index || std::ranges::any_of(to, [&](const Place& q) { return q.slot == p.slot && q.is_global == p.is_global; })) continue;
                to.push_back(p);
            }
        assign(std::move(to), value(2, floats));
    }
    void copy_record(const Whole& to, int record) {
        std::vector<const Function*> all;
        for (const Function& f : functions_)
            if (f.record == record && (f.is_pure || !is_pure_)) all.push_back(&f);
        const int slots = records_[static_cast<std::size_t>(record)].slots;
        if (all.empty() || pick(3) == 0) {
            const Whole from = whole_of(record);
            put({[=](Writer& w) { w.line(std::format("{} = {};", w.text(to.at), w.text(from.at))); },
                 [=](Run& r, Frame& f) {
                     r.copy(to, r.whole(from, slots, f), f);
                     return Flow::Next;
                 }});
            return;
        }
        const Function* const called = any(all);
        const auto arguments = std::make_shared<std::vector<Argument>>(arguments_for(*called, 1));
        put({[=](Writer& w) { w.line(std::format("{} = {}({});", w.text(to.at), called->name, w.text(*arguments))); },
             [=](Run& r, Frame& f) {
                 r.copy(to, r.called(*called, *arguments, f), f);
                 return Flow::Next;
             }});
    }
    void record_statement() {
        std::vector<Whole> all = wholes_;
        if (!is_pure_)
            for (const Whole& w : global_wholes_) all.push_back(one_of(w, false));
        if (all.empty()) return assignment();
        const Whole to = any(all);
        copy_record(to, to.record);
    }
    // One call that may change what is outside, into a variable of its own.
    void call_statement() {
        std::vector<const Function*> all;
        for (const Function& f : functions_)
            if (f.is_pure || !is_pure_) all.push_back(&f);
        if (all.empty()) return assignment();
        const Function& f = *any(all);
        if (f.record >= 0) {
            for (const Whole& w : wholes_)
                if (w.record == f.record) return copy_record(w, f.record);
            return assignment();
        }
        std::vector<Place> to;
        for (const Place& p : variables_)
            if (p.type.is_float == f.result.is_float) to.push_back(p);
        if (to.empty()) return assignment();
        const Place place = any(to);
        const NodeP n = call_of(f, 1);
        put({[=](Writer& w) { w.line(std::format("{} = {};", w.text(place), w.text(*n))); },
             [=](Run& r, Frame& frame) {
                 Value v = r.value(*n, frame);
                 v.i = held(v.i, place.type);
                 r.at(place, frame) = v;
                 return Flow::Next;
             }});
    }
    void condition(int depth) {
        const NodeP t = test(1);
        const Block yes = body(depth - 1);
        put_condition(t, yes, pick(2) ? body(depth - 1) : nullptr);
    }
    void put_condition(const NodeP& t, const Block& yes, const Block& no) {
        put({[=](Writer& w) {
                 w.line(std::format("if ({}) {{", w.text(*t)));
                 write_block(yes, w);
                 if (no) {
                     w.line("} else {");
                     write_block(no, w);
                 }
                 w.line("}");
             },
             [=](Run& r, Frame& f) { return r.value(*t, f).i != 0 ? run_block(yes, r, f) : no ? run_block(no, r, f) : Flow::Next; }});
    }
    void loop(int depth) {
        const Place n = inner_variable("n", int_type());
        const int kind = pick(4), times = 1 + pick(6);
        const NodeP until = pick(2) ? number(times, int_type()) : binary(Op::And, simple(), number(7, int_type()));
        counters_.push_back(n);
        ++loops_;
        ++breakable_;
        const Block inner = body(depth - 1);
        --loops_;
        --breakable_;
        counters_.pop_back();
        const std::string c = n.before;
        put({[=](Writer& w) {
                 w.line(kind == 0 ? std::format("{{ int {0}; for ({0} = 0; {0} < {1}; {0}++) {{", c, times) : std::format("{{ int {} = (int){};", c, w.text(*until)));
                 if (kind != 0) w.line(kind == 1 ? std::format("while ({}-- > 0) {{", c) : kind == 2 ? "do {" : std::format("for (; {0} != 0; --{0}) {{", c));
                 write_block(inner, w);
                 w.line(kind == 2 ? std::format("}} while (--{} > 0); }}", c) : "} }");
             },
             [=](Run& r, Frame& f) {
                 std::int64_t& i = f.slots.at(static_cast<std::size_t>(n.slot)).i;
                 i = kind == 0 ? 0 : r.value(*until, f).i;
                 for (;;) {
                     r.step();
                     if (kind == 0 ? i >= times : kind == 1 ? i-- <= 0 : kind == 3 && i == 0) return Flow::Next;
                     if (const Flow flow = run_block(inner, r, f); flow == Flow::Return) return flow;
                     else if (flow == Flow::Break) return Flow::Next;
                     if (kind == 0) ++i;
                     if (kind == 3) --i;
                     if (kind == 2 && --i <= 0) return Flow::Next;
                 }
             }});
    }
    // A way out: of a loop, a switch or the function.
    Statement leave() {
        const int n = pick(6);
        if (n < 3 && breakable_ > 0) return {[](Writer& w) { w.line("break;"); }, [](Run&, Frame&) { return Flow::Break; }};
        if (n < 5 && loops_ > 0) return {[](Writer& w) { w.line("continue;"); }, [](Run&, Frame&) { return Flow::Continue; }};
        return give();
    }
    Statement give() {
        if (record_ >= 0) {
            const Whole from = whole_of(record_);
            const int slots = records_[static_cast<std::size_t>(record_)].slots;
            return {[=](Writer& w) { w.line(std::format("return {};", w.text(from.at))); },
                    [=](Run& r, Frame& f) {
                        f.given = r.whole(from, slots, f);
                        return Flow::Return;
                    }};
        }
        const NodeP v = cast(value(2, result_.is_float), result_, true);
        const Type t = result_;
        return {[=](Writer& w) { w.line(std::format("return {};", w.text(*v))); },
                [=](Run& r, Frame& f) {
                    Value given = r.value(*v, f);
                    given.i = held(given.i, t);
                    f.given = {given};
                    return Flow::Return;
                }};
    }

    // Cases side by side, with gaps of all sizes, at the ends of the type, by hundreds; what is asked for is of any whole type.
    void switches(int depth) {
        static constexpr int kSteps[] = {1, 1, 2, 3, 4, 7, 16, 100, 300};
        NodeP of = pick(3) ? simple() : value(1);
        if (pick(2)) of = cast(of, whole_type(), false);
        if (of->type.bytes > 4 && word_ == 4) of = cast(of, {4, of->type.is_signed}, false);
        const Type t = widest(of->type);
        const int kind = pick(6), step = kSteps[pick(9)], most = 1 + pick(12);
        const std::int64_t from = kind == 4 ? held(std::int64_t{1} << (8 * t.bytes - 1), t) : kind == 5 ? held((std::int64_t{1} << (8 * t.bytes - 1)) - 1 - most * step, t) : t.is_signed ? pick(20) - 8 : pick(12);
        std::set<std::int64_t> values;
        for (int i = 0; i < most; ++i) {
            const std::int64_t v = kind < 2 ? from + std::int64_t{i} * step : kind == 2 ? from + i + (i > most / 2 ? 50 * step : 0) : kind == 3 ? pick(400) - (t.is_signed ? 200 : 0) : from + std::int64_t{i} * step;
            values.insert(held(v, t));
        }
        if (kind == 1 && values.size() > 3) values.erase(std::next(values.begin(), 1 + pick(static_cast<int>(values.size()) - 2)));
        // (else hardly a number would be one of the cases)
        if (pick(3)) {
            const std::vector<std::int64_t> all(values.begin(), values.end());
            const std::int64_t span = all.back() - all.front();
            const int mask = span <= 3 ? 3 : span <= 15 ? 15 : span <= 63 ? 63 : 511;
            of = binary(pick(2) ? Op::Add : Op::Xor, binary(Op::And, std::move(of), number(mask, t)), number(all.front(), t));
        }
        struct Case {
            std::vector<std::int64_t> values;
            bool is_default = false;
            Block block;
        };
        const auto cases = std::make_shared<std::vector<Case>>();
        const int where = pick(static_cast<int>(values.size()) + 3);
        ++breakable_;
        for (auto v = values.begin(); v != values.end();) {
            Case c;
            c.is_default = static_cast<int>(cases->size()) == where;
            for (int same = pick(3) ? 1 : 1 + pick(4); same > 0 && v != values.end(); --same) c.values.push_back(*v++);
            c.block = inside([&] {
                for (int n = pick(3); n > 0; --n) statement(depth - 1);
                if (pick(5)) put(pick(4) ? Statement{[](Writer& w) { w.line("break;"); }, [](Run&, Frame&) { return Flow::Break; }} : leave());
            });
            cases->push_back(std::move(c));
        }
        --breakable_;
        put({[=](Writer& w) {
                 w.line(std::format("switch ({}) {{", w.text(*of)));
                 for (const Case& c : *cases) {
                     for (const std::int64_t v : c.values) w.line(std::format("case {}:", w.number(v, t)));
                     if (c.is_default) w.line("default:");
                     write_block(c.block, w);
                 }
                 w.line("    ;");
                 w.line("}");
             },
             [=](Run& r, Frame& f) {
                 const std::int64_t v = held(r.value(*of, f).i, t);
                 auto c = std::ranges::find_if(*cases, [&](const Case& x) { return std::ranges::find(x.values, v) != x.values.end(); });
                 if (c == cases->end()) c = std::ranges::find(*cases, true, &Case::is_default);
                 for (; c != cases->end(); ++c)
                     if (const Flow flow = run_block(c->block, r, f); flow == Flow::Break) return Flow::Next;
                     else if (flow != Flow::Next) return flow;
                 return Flow::Next;
             }});
    }

    // What no way leads to, in all the places it can stand.
    void unreachable(int depth) {
        const int kind = pick(8), loops = kind == 5 ? 0 : 1;   // (one is a switch: no `continue` for it)
        const Block some = body(depth - 1);
        loops_ += loops;
        ++breakable_;
        const Block dead = body(depth - 1);
        loops_ -= loops;
        --breakable_;
        const Statement out = leave();
        const NodeP t = test(1);
        const std::string label = fresh("away");
        put({[=](Writer& w) {
                 const auto line = [&](const char* s) { w.line(s); };
                 const auto at_end = [&](const char* s) {
                     ++w.indent;
                     w.line(s);
                     --w.indent;
                 };
                 switch (kind) {
                 case 0: line("while (0) {"); write_block(dead, w); line("}"); break;
                 case 1: line("for (;;) {"); write_block(some, w); at_end("break;"); write_block(dead, w); line("}"); break;
                 case 2: line("do {"); write_block(some, w); at_end("continue;"); write_block(dead, w); line("} while (0);"); break;
                 case 3: line("for (;;) {"); at_end(std::format("goto {};", label).c_str()); write_block(dead, w); line("}"); line((label + ":;").c_str()); break;
                 case 4: w.line(std::format("while ({}) {{", w.text(*t))); ++w.indent; out.write(w); --w.indent; write_block(dead, w); at_end("break;"); line("}"); break;
                 case 5: w.line(std::format("switch ((int){}) {{", w.text(*t))); write_block(dead, w); line("case 1:"); write_block(some, w); line("}"); break;
                 case 6: line("while (1) {"); write_block(some, w); at_end("if (1) break; else continue;"); write_block(dead, w); line("}"); break;
                 default: w.line(std::format("if ({}) {{", w.text(*t))); ++w.indent; out.write(w); --w.indent; line("    while (0) {"); write_block(dead, w); line("    }"); line("}"); break;
                 }
             },
             [=](Run& r, Frame& f) {
                 if (kind == 0 || kind == 3) return Flow::Next;
                 if (kind == 4 || kind == 5 || kind == 7) {
                     if (r.value(*t, f).i == 0) return Flow::Next;
                     if (kind == 7) return out.run(r, f);
                     if (kind == 5) return run_block(some, r, f);
                     const Flow flow = out.run(r, f);
                     if (flow == Flow::Continue) throw TooLong{};   // (its own loop then: it would not end)
                     return flow == Flow::Return ? flow : Flow::Next;
                 }
                 return run_block(some, r, f);
             }});
    }

    // Room from the stack for as many elements as a number says.
    void room() {
        const Type t = pick(3) ? whole_type() : int_type();
        const Place n = inner_variable("n", int_type()), i = inner_variable("i", int_type());
        const std::string q = fresh("q");
        const int most = pick(4) == 0 ? 63 : 7;
        const NodeP count = binary(Op::And, simple(), number(most, int_type()));
        counters_.push_back(i);
        const NodeP element = value(1);
        counters_.pop_back();
        const Block between = pick(2) ? inside([&] { call_statement(); }) : nullptr;
        const Place to = variables_.front();
        put({[=](Writer& w) {
                 const std::string of = w.name(t);
                 w.line(std::format("{{ int {0} = (int){1} + 1, {2}; {3} *{4} = ({3} *)_alloca({0} * sizeof({3}));", n.before, w.text(*count), i.before, of, q));
                 w.line(std::format("for ({0} = 0; {0} < {1}; {0}++) {2}[{0}] = ({3}){4};", i.before, n.before, q, of, w.text(*element)));
                 if (between) write_block(between, w);
                 w.line(std::format("while (--{0} >= 0) {1} = ({2})({1} ^ {3}[{0}]) ; }}", n.before, to.before, w.name(to.type), q));
             },
             [=](Run& r, Frame& f) {
                 const std::int64_t many = r.value(*count, f).i + 1;
                 std::vector<std::int64_t> all;
                 for (std::int64_t k = 0; k < many; ++k) {
                     f.slots.at(static_cast<std::size_t>(i.slot)).i = k;
                     all.push_back(held(r.value(*element, f).i, t));
                 }
                 if (between) run_block(between, r, f);
                 Value& v = f.slots.at(static_cast<std::size_t>(to.slot));
                 for (auto k = all.rbegin(); k != all.rend(); ++k) v.i = held(v.i ^ *k, to.type);
                 return Flow::Next;
             }});
    }

    // A huge pointer that goes up and down in an array of more than 64 KB, by numbers and by what is worked out, and reads and writes on its way.
    void huge() {
        const int which = pick(2);
        const Type t = which == 0 ? Type{1, true} : Type{4, true};
        const long elements = which == 0 ? 70000L : 18000L, around = 65536L / t.bytes;
        static constexpr long kSteps[] = {1, 1, 2, 3, 16, 255, 4096, 8191, 8192, 16383, 16384, 32767, 32768, 32769, 60000};
        struct Step {
            int kind;
            long by;
            NodeP of;
        };
        const auto steps = std::make_shared<std::vector<Step>>();
        const long start = pick(2) ? around - 3 + pick(6) : pick(static_cast<int>(elements));
        long low = start, high = start;
        const auto goes = [&](int kind, long least, long most, NodeP of) {
            if (low + least < 0 || high + most >= elements) return false;
            low += least;
            high += most;
            steps->push_back({kind, kind < 2 ? most : 0, std::move(of)});
            return true;
        };
        for (int n = 2 + pick(5); n > 0; --n) {
            const long by = kSteps[pick(15)];
            const int size = 1 << (1 + pick(which == 0 ? 15 : 13));
            const int kind = pick(10);
            if (kind < 3) goes(0, by, by, nullptr);
            else if (kind < 6) goes(1, -by, -by, nullptr);
            else if (kind < 8) goes(kind == 6 ? 2 : 3, 0, size - 1, cast(binary(Op::And, cast(simple(), {4, true}, false), number(size - 1, {4, true})), {4, true}, true));
            else if (kind == 8) goes(4, 1, 1, nullptr);       // to = *p++
            else goes(5, -1, -1, simple());                   // *--p = value
        }
        const Place to = variables_.front();
        const NodeP last = simple();
        const std::string p = fresh("h"), array = which == 0 ? "hb" : "hl";
        const auto position = std::make_shared<long>();
        put({[=](Writer& w) {
                 const std::string of = w.name(t);
                 w.line(std::format("{{ {} _huge *{} = {} + {}L;", of, p, array, start));
                 for (const Step& s : *steps) {
                     const std::string by = s.of ? w.text(*s.of) : "";
                     const long n = std::abs(s.by);
                     if (s.kind == 0) w.line(n == 1 ? p + "++;" : n < 32768 ? std::format("{} += {};", p, n) : std::format("{0} = {0} + {1}L;", p, n));
                     else if (s.kind == 1) w.line(n == 1 ? "--" + p + ";" : n < 32768 ? std::format("{0} = {0} - {1};", p, n) : std::format("{} -= {}L;", p, n));
                     else if (s.kind == 2) w.line(std::format("{} += {};", p, by));
                     else if (s.kind == 3) w.line(std::format("{0} = &{0}[{1}];", p, by));
                     else if (s.kind == 4) w.line(std::format("{0} = ({1})({0} ^ *{2}++);", to.before, w.name(to.type), p));
                     else w.line(std::format("*--{} = ({}){};", p, of, by));
                 }
                 w.line(std::format("*{} = ({}){};", p, of, w.text(*last)));
                 w.line(std::format("{0} = ({1})({0} ^ (int)({2} - {3}) ^ ({2} > {3} + {4}L)); }}", to.before, w.name(to.type), p, array, start));
             },
             [=, this](Run& r, Frame& f) {
                 long at = start;
                 Value& v = f.slots.at(static_cast<std::size_t>(to.slot));
                 for (const Step& s : *steps) {
                     if (s.kind < 2) at += s.by;
                     else if (s.kind < 4) at += static_cast<long>(r.value(*s.of, f).i);
                     else if (s.kind == 4) v.i = held(v.i ^ r.huge[{which, at++}].i, to.type);
                     else r.huge[{which, --at}].i = held(r.value(*s.of, f).i, t);
                 }
                 r.huge[{which, at}].i = held(r.value(*last, f).i, t);
                 v.i = held(v.i ^ held(at, int_type()) ^ (at > start ? 1 : 0), to.type);
                 return Flow::Next;
             }});
    }

    // Through a pointer based on a segment, on nothing, or (32 bits) on another pointer.
    void based() {
        const int kind = word_ == 4 ? 3 : pick(3), step = pick(3);
        const Place to = variables_.front();
        const NodeP i = binary(Op::And, simple(), number(3, int_type())), v = value(1);
        const std::string q = fresh("b");
        const int first = far_array_;
        put({[=](Writer& w) {
                 const std::string at = std::format("fb[{}]", w.text(*i));
                 if (kind == 3) w.line(std::format("{{ int __based(fp) *{} = (int __based(fp) *)&{};", q, at));
                 else w.line(std::format("{{ int _based({0}) *{1} = (int _based({0}) *)(unsigned)(int _far *)&{2};", kind == 2 ? "void" : kind == 1 ? "(_segment)fp" : "sg", q, at));
                 const std::string p = kind == 2 ? std::format("(sg:>{})", q) : q;
                 w.line(std::format("{0} = ({1})({0} ^ {2}[{3}]); {4}++; *{2} = (int){5}; {0} = ({1})({0} ^ {2}[1]); }}", to.before, w.name(to.type), p, step, q, w.text(*v)));
             },
             [=, this](Run& r, Frame& f) {
                 const auto at = static_cast<int>(r.value(*i, f).i);
                 const auto cell = [&](int n) -> Value& {
                     Place p;
                     p.slot = first + n;
                     p.is_global = true;
                     return r.at(p, f);
                 };
                 Value& x = f.slots.at(static_cast<std::size_t>(to.slot));
                 x.i = held(x.i ^ cell(at + step).i, to.type);
                 const std::int64_t put_there = held(r.value(*v, f).i, int_type());
                 cell(at + 1).i = put_there;
                 x.i = held(x.i ^ cell(at + 2).i, to.type);
                 return Flow::Next;
             }});
    }

    // --- branches that end nearly the same: what a generator joins that does not look at all of an instruction ---
    struct Ending {
        enum class What : std::uint8_t { Record, Copy, Fill, Text, Loop, Call, Store, Real, CountOf } what = What::Record;
        int size = 1, to = 0, from = 0, number = 0;
    };
    Place byte_at(int array, int i) const {
        Place p;
        p.slot = bytes_ + 256 * array + i;
        p.is_global = true;
        return p;
    }
    Ending ending() {
        static constexpr int kSizes[] = {1, 2, 3, 4, 5, 6, 7, 8, 12, 15, 16, 17, 20, 31, 32, 33, 64, 100, 128, 129, 130, 131};
        Ending e;
        e.what = static_cast<Ending::What>(pick(static_cast<int>(Ending::What::CountOf)));
        e.size = e.what == Ending::What::Store ? 1 << pick(word_ == 4 ? 3 : 2) : e.what == Ending::What::Real ? (pick(2) ? 4 : 8) : e.what == Ending::What::Call ? pick(4) : kSizes[pick(22)];
        e.to = pick(8) * 4;
        e.from = pick(8) * 4;
        e.number = pick(100);
        return e;
    }
    // Another one that differs in one thing, or in none.
    Ending nearly(Ending e) {
        const int n = pick(6);
        if (n == 0) return e;
        if (n < 4) {
            if (e.what == Ending::What::Store) e.size = 1 << pick(word_ == 4 ? 3 : 2);
            else if (e.what == Ending::What::Real) e.size = 12 - e.size;
            else if (e.what == Ending::What::Call) e.size = pick(4);
            else e.size = std::clamp(e.size + pick(4) * (pick(2) ? 1 : -1), 1, 134);
        } else if (n == 4) e.to = pick(2) ? e.to + 1 + pick(4) : pick(8) * 4;
        else if (pick(2)) e.from = pick(8) * 4;
        else e.number = pick(2) ? e.number + 1 : e.number + 256;
        return e;
    }
    Statement written(const Ending& e) {
        using What = Ending::What;
        if (e.what == What::Record) sizes_.insert(e.size);
        const std::string i = e.what == What::Loop ? fresh("i") : "";
        return {[=](Writer& w) {
                    const std::string to = std::format("&yb[{}]", e.to), from = std::format("&xb[{}]", e.from);
                    switch (e.what) {
                    case What::Record: w.line(std::format("*(struct B{0} *){1} = *(struct B{0} *){2};", e.size, to, from)); break;
                    case What::Copy: w.line(std::format("memcpy({}, {}, {});", to, from, e.size)); break;
                    case What::Fill: w.line(std::format("memset({}, {}, {});", to, e.number & 255, e.size)); break;
                    case What::Text: w.line(std::format("strcpy((char *){}, \"{}\");", to, std::string(static_cast<std::size_t>(e.size), static_cast<char>('a' + e.number % 26)))); break;
                    case What::Loop: w.line(std::format("{{ int {0}; for ({0} = 0; {0} < {1}; {0}++) yb[{0} + {2}] = {3}; }}", i, e.size, e.to, e.number & 255)); break;
                    case What::Call: w.line(std::format("e{}({}, {}U);", e.size, e.from, e.number)); break;
                    case What::Store: w.line(std::format("*({} *){} = ({})({});", w.name({e.size, true}), to, w.name({e.size, true}), e.number * (e.size == 1 ? 1 : 257))); break;
                    default: w.line(std::format("*({} *){} = {}.5{};", e.size == 4 ? "float" : "double", to, e.number, e.size == 4 ? "F" : "")); break;
                    }
                },
                [=, this](Run& r, Frame& f) {
                    const auto put_byte = [&](int n, std::int64_t v) { r.at(byte_at(1, e.to + n), f).i = v & 255; };
                    if (e.what == What::Call) {
                        std::int64_t& sum = r.at(calls_place(), f).i;
                        sum = held(sum * 3 + e.from * (e.size + 1) + e.number, {word_, false});
                        return Flow::Next;
                    }
                    const std::uint64_t bits = e.what == What::Store ? static_cast<std::uint64_t>(e.number * (e.size == 1 ? 1 : 257)) : e.size == 4 ? std::bit_cast<std::uint32_t>(static_cast<float>(e.number) + 0.5F) : std::bit_cast<std::uint64_t>(e.number + 0.5);
                    std::vector<std::int64_t> all;
                    for (int n = 0; n < e.size; ++n)
                        all.push_back(e.what == What::Record || e.what == What::Copy ? r.at(byte_at(0, e.from + n), f).i : e.what == What::Text ? 'a' + e.number % 26 : e.what == What::Fill || e.what == What::Loop ? e.number : static_cast<std::int64_t>(bits >> (8 * n)));
                    if (e.what == What::Text) all.push_back(0);
                    for (int n = 0; n < static_cast<int>(all.size()); ++n) put_byte(n, all[static_cast<std::size_t>(n)]);
                    return Flow::Next;
                }};
    }
    Place calls_place() const { return byte_at(2, 0); }
    void endings() {
        // (a word of each branch: up to three ends one behind the other, of which one or none is another than in the first branch)
        std::vector<Ending> first;
        for (int n = 1 + pick(3); n > 0; --n) first.push_back(ending());
        std::vector<Block> branches;
        const int many = 2 + pick(4);
        for (int b = 0; b < many; ++b) {
            std::vector<Ending> mine = first;
            if (b != 0 && pick(5)) {
                Ending& e = mine[static_cast<std::size_t>(pick(static_cast<int>(mine.size())))];
                e = nearly(e);
            }
            branches.push_back(inside([&] {
                if (pick(3) == 0) assignment();
                for (const Ending& e : mine) put(written(e));
            }));
        }
        const bool is_switch = pick(3) == 0, all_covered = pick(2);
        const NodeP of = binary(Op::And, simple(), number(many <= 3 && !is_switch ? 3 : 7, int_type()));
        const Place k = inner_variable("k", int_type());
        put({[=](Writer& w) {
                 w.line(std::format("{{ int {} = (int){};", k.before, w.text(*of)));
                 if (is_switch) w.line(std::format("switch ({}) {{", k.before));
                 for (int b = 0; b < many; ++b) {
                     const bool is_last = b + 1 == many && all_covered;
                     if (is_switch) w.line(is_last ? "default:" : std::format("case {}:", b));
                     else w.line(is_last ? "else {" : std::format("{}if ({} == {}) {{", b == 0 ? "" : "else ", k.before, b));
                     write_block(branches[static_cast<std::size_t>(b)], w);
                     w.line(is_switch ? "    break;" : "}");
                 }
                 w.line(is_switch ? "} }" : "}");
             },
             [=](Run& r, Frame& f) {
                 const std::int64_t v = r.value(*of, f).i;
                 if (v < many) return run_block(branches[static_cast<std::size_t>(v)], r, f);
                 return all_covered ? run_block(branches.back(), r, f) : Flow::Next;
             }});
    }

    // --- gotos into the middle of loops and switches, loops with two ways in, cases inside loops ---
    // A tree of statements, from which the C is written, and laid out as steps with places for the labels, by which it is worked out: no block of it
    // has one way in only.
    struct Jumping;
    using JumpList = std::vector<Jumping>;
    struct Jumping {
        enum class What : std::uint8_t { Plain, Label, Goto, If, Loop, Switch, Case, Break, Continue, Leave, Guard, Set } what = What::Plain;
        enum class Form : std::uint8_t { While, Do, For } form = Form::While;
        enum class Test : std::uint8_t { True, False, Counter, Unknown, Upwards } test = Test::True;
        Block block;                    // Plain
        std::optional<Statement> leaves;
        NodeP of;                       // If, Goto (none: always), Loop, Switch
        int label = -1;                 // Label, Goto, Case
        std::optional<Place> counter;   // Loop, Guard, Set; Goto: it goes there only so many times
        int number = 0, again = 0;      // Set: the value; Upwards: how far; Case: its number, below 0 the default; again: what a `for` adds to `sum`
        JumpList then, otherwise;
    };
    using Jumpings = Jumping::What;
    struct Steps {
        std::vector<std::function<int(Run&, Frame&)>> all;      // each gives the next one's number, or -1: the function is left
        std::shared_ptr<std::vector<int>> places = std::make_shared<std::vector<int>>();
        int next() const { return static_cast<int>(all.size()) + 1; }
        int new_label() {
            places->push_back(-1);
            return static_cast<int>(places->size()) - 1;
        }
        void here(int label) { places->at(static_cast<std::size_t>(label)) = static_cast<int>(all.size()); }
        void go(int label) {
            all.push_back([to = places, label](Run&, Frame&) { return to->at(static_cast<std::size_t>(label)); });
        }
        void go_if(std::function<bool(Run&, Frame&)> test, bool when, int label) {
            all.push_back([to = places, label, test = std::move(test), when, after = next()](Run& r, Frame& f) { return test(r, f) == when ? to->at(static_cast<std::size_t>(label)) : after; });
        }
        void plain(std::function<void(Run&, Frame&)> what) {
            all.push_back([what = std::move(what), after = next()](Run& r, Frame& f) {
                what(r, f);
                return after;
            });
        }
    };
    static std::int64_t& in_frame(const Place& p, Frame& f) { return f.slots.at(static_cast<std::size_t>(p.slot)).i; }
    static std::function<bool(Run&, Frame&)> loop_test(const Jumping& j) {
        using Test = Jumping::Test;
        return [test = j.test, c = *j.counter, of = j.of, most = j.number](Run& r, Frame& f) {
            if (test == Test::True || test == Test::False) return test == Test::True;
            if (test == Test::Upwards) return in_frame(c, f) < most;
            return in_frame(c, f)-- > 0 && (test == Test::Counter || r.value(*of, f).i != 0);
        };
    }
    void lay_out(const JumpList& list, Steps& to, const Place& sum, int breaks, int continues) {
        for (const Jumping& j : list) {
            const auto is_set = [of = j.of](Run& r, Frame& f) { return r.value(*of, f).i != 0; };
            switch (j.what) {
            case Jumpings::Plain: to.plain([block = j.block](Run& r, Frame& f) { run_block(block, r, f); }); break;
            case Jumpings::Label: case Jumpings::Case: to.here(j.label); break;
            case Jumpings::Goto:
                if (j.counter) to.go_if([c = *j.counter](Run&, Frame& f) { return in_frame(c, f)-- > 0; }, true, j.label);
                else if (j.of) to.go_if(is_set, true, j.label);
                else to.go(j.label);
                break;
            case Jumpings::If: {
                const int otherwise = to.new_label(), end = to.new_label();
                to.go_if(is_set, false, otherwise);
                lay_out(j.then, to, sum, breaks, continues);
                to.go(end);
                to.here(otherwise);
                lay_out(j.otherwise, to, sum, breaks, continues);
                to.here(end);
                break;
            }
            case Jumpings::Loop: {
                const int top = to.new_label(), again = to.new_label(), end = to.new_label();
                const bool is_for = j.form == Jumping::Form::For, is_do = j.form == Jumping::Form::Do;
                if (is_for && j.test == Jumping::Test::Upwards) to.plain([c = *j.counter](Run&, Frame& f) { in_frame(c, f) = 0; });
                to.here(top);
                if (!is_do) {
                    if (!is_for) to.here(again);
                    to.go_if(loop_test(j), false, end);
                }
                lay_out(j.then, to, sum, end, again);
                if (is_for || is_do) to.here(again);
                if (is_do) to.go_if(loop_test(j), true, top);
                else {
                    if (is_for && j.again != 0) to.plain([sum, by = j.again, t = sum.type](Run&, Frame& f) { in_frame(sum, f) = held(in_frame(sum, f) + by, t); });
                    if (is_for && j.test == Jumping::Test::Upwards) to.plain([c = *j.counter](Run&, Frame& f) { ++in_frame(c, f); });
                    to.go(top);
                }
                to.here(end);
                break;
            }
            case Jumpings::Switch: {
                const int end = to.new_label();
                std::map<std::int64_t, int> cases;
                find_cases(j.then, cases);
                const auto rest = cases.find(-1);
                to.all.push_back([places = to.places, of = j.of, cases, otherwise = rest == cases.end() ? end : rest->second](Run& r, Frame& f) {
                    const auto c = cases.find(r.value(*of, f).i);
                    return places->at(static_cast<std::size_t>(c == cases.end() ? otherwise : c->second));
                });
                lay_out(j.then, to, sum, end, continues);
                to.here(end);
                break;
            }
            case Jumpings::Break: to.go(breaks); break;
            case Jumpings::Continue: to.go(continues); break;
            case Jumpings::Leave:
                to.all.push_back([leaves = *j.leaves](Run& r, Frame& f) {
                    leaves.run(r, f);
                    return -1;
                });
                break;
            case Jumpings::Guard: to.go_if([c = *j.counter](Run&, Frame& f) { return in_frame(c, f)-- <= 0; }, true, breaks); break;
            case Jumpings::Set: to.plain([c = *j.counter, v = j.number](Run&, Frame& f) { in_frame(c, f) = v; }); break;
            }
        }
    }
    static void find_cases(const JumpList& list, std::map<std::int64_t, int>& cases) {
        for (const Jumping& j : list) {
            if (j.what == Jumpings::Case) cases.emplace(j.number, j.label);
            if (j.what == Jumpings::Switch) continue;
            find_cases(j.then, cases);
            find_cases(j.otherwise, cases);
        }
    }
    static void write_jumps(const JumpList& list, Writer& w, const std::string& labels, const std::string& sum) {
        ++w.indent;
        for (std::size_t i = 0; i < list.size(); ++i) {
            const Jumping& j = list[i];
            const std::string c = j.counter ? j.counter->before : "", of = j.of ? w.text(*j.of) : "", none = i + 1 == list.size() ? ";" : "";     // (a label stands before a statement)
            switch (j.what) {
            case Jumpings::Plain:
                for (const Statement& s : *j.block) s.write(w);
                break;
            case Jumpings::Label: w.line(std::format("{}{}:{}", labels, j.label, none)); break;
            case Jumpings::Case: w.line(j.number < 0 ? "default:" + none : std::format("case {}:{}", j.number, none)); break;
            case Jumpings::Goto: w.line(std::format("{}goto {}{};", j.counter ? std::format("if ({}-- > 0) ", c) : j.of ? std::format("if ({}) ", of) : "", labels, j.label)); break;
            case Jumpings::If:
                w.line(std::format("if ({}) {{", of));
                write_jumps(j.then, w, labels, sum);
                if (!j.otherwise.empty()) {
                    w.line("} else {");
                    write_jumps(j.otherwise, w, labels, sum);
                }
                w.line("}");
                break;
            case Jumpings::Loop: {
                using Test = Jumping::Test;
                const bool is_for = j.form == Jumping::Form::For, upwards = j.test == Test::Upwards;
                const std::string test = j.test == Test::True ? (is_for && j.number % 2 != 0 ? "" : "1") : j.test == Test::False ? "0" : upwards ? std::format("{} < {}", c, j.number)
                                       : j.test == Test::Counter ? c + "-- > 0" : std::format("{}-- > 0 && {}", c, of);
                const std::string add = j.again != 0 ? std::format("{} += {}", sum, j.again) : "";
                w.line(j.form == Jumping::Form::Do ? "do {" : !is_for ? std::format("while ({}) {{", test)
                       : std::format("for ({}; {}; {}{}{}) {{", upwards ? c + " = 0" : "", test, add, upwards && !add.empty() ? ", " : "", upwards ? c + "++" : ""));
                write_jumps(j.then, w, labels, sum);
                w.line(j.form == Jumping::Form::Do ? std::format("}} while ({});", test) : "}");
                break;
            }
            case Jumpings::Switch:
                w.line(std::format("switch ({}) {{", of));
                write_jumps(j.then, w, labels, sum);
                w.line("}");
                break;
            case Jumpings::Break: w.line("break;"); break;
            case Jumpings::Continue: w.line("continue;"); break;
            case Jumpings::Leave: j.leaves->write(w); break;
            case Jumpings::Guard: w.line(std::format("if ({}-- <= 0) break;", c)); break;
            case Jumpings::Set: w.line(std::format("{} = {};", c, j.number)); break;
            }
        }
        --w.indent;
    }

    struct Making {
        Steps steps;
        std::vector<std::pair<Place, int>> counters;    // and what they begin with
    };
    // A counter, which everything in the piece may read.
    Place counter(Making& m, int first) {
        const Place c = inner_variable("c", int_type());
        m.counters.emplace_back(c, first);
        counters_.push_back(c);
        return c;
    }
    // What a loop that goes upwards does with the elements it comes past.
    void past_elements(const Place& c) {
        const Place& all = any(arrays_);
        Place p = all;
        p.mask = -(all.mask + 1);
        p.index = load(c, word_);
        if (!is_pure_ && pick(3) == 0) return assign({p}, value(1, p.type.is_float));
        for (const Place& v : variables_)
            if (v.type.is_float == p.type.is_float) return assign({v}, binary(pick(3) ? Op::Add : Op::Sub, load(v, word_), load(p, word_)));
        assignment();
    }
    // `cases`: the numbers the switch around has no case for yet.
    JumpList jump_list(Making& m, int depth, bool in_loop, bool breakable, std::vector<int>* cases, const Place* upwards) {
        JumpList out;
        const auto add = [&](Jumpings what) -> Jumping& {
            out.emplace_back();
            out.back().what = what;
            return out.back();
        };
        for (int n = 1 + pick(3); n > 0; --n) {
            if (cases != nullptr && !cases->empty() && pick(2)) {
                Jumping& c = add(Jumpings::Case);
                const auto which = cases->begin() + pick(static_cast<int>(cases->size()));
                c.number = *which;
                c.label = m.steps.new_label();
                cases->erase(which);
            }
            const int kind = pick(depth > 0 ? 12 : 7);
            if (kind < 4) {
                add(Jumpings::Plain).block = inside([&] {
                    for (int k = 1 + pick(2); k > 0; --k) {
                        if (upwards != nullptr && pick(2)) past_elements(*upwards);
                        else assignment();
                    }
                });
            } else if (kind == 4 || kind == 7) {
                Jumping j;
                j.what = Jumpings::If;
                j.of = test(1);
                j.then = jump_list(m, depth - 1, in_loop, breakable, cases, upwards);
                if (pick(2)) j.otherwise = jump_list(m, depth - 1, in_loop, breakable, cases, upwards);
                out.push_back(std::move(j));
            } else if (kind < 7) {      // a way out, seldom without a test
                Jumping way;
                way.what = in_loop && pick(2) ? Jumpings::Continue : breakable && pick(4) ? Jumpings::Break : Jumpings::Leave;
                if (way.what == Jumpings::Leave) way.leaves = give();
                if (pick(5) == 0) out.push_back(std::move(way));
                else {
                    Jumping& j = add(Jumpings::If);
                    j.of = test(1);
                    j.then.push_back(std::move(way));
                }
            } else if (kind < 11) out.push_back(jump_loop(m, depth, cases, out));
            else {
                std::vector<int> mine = {-1, 0, 1, 2, 3, 4, 5, 6, 7};
                mine.resize(static_cast<std::size_t>(4 + pick(6)));
                Jumping j;
                j.what = Jumpings::Switch;
                j.of = binary(Op::And, simple(), number(7, int_type()));
                j.then = jump_list(m, depth - 1, in_loop, true, &mine, upwards);
                for (JumpList more = jump_list(m, depth - 1, in_loop, true, &mine, upwards); Jumping& k : more) j.then.push_back(std::move(k));
                out.push_back(std::move(j));
            }
        }
        return out;
    }
    Jumping jump_loop(Making& m, int depth, std::vector<int>* cases, JumpList& before) {
        using Test = Jumping::Test;
        Jumping j;
        j.what = Jumpings::Loop;
        j.form = static_cast<Jumping::Form>(pick(3));
        const int test_kind = pick(10);
        j.test = test_kind < 4 ? Test::True : test_kind == 4 ? Test::False : test_kind < 7 ? Test::Counter : Test::Unknown;
        if (j.form == Jumping::Form::For && pick(2)) j.test = Test::Upwards;
        const bool upwards = j.test == Test::Upwards;
        j.number = upwards ? 2 + pick(6) : pick(2);
        j.again = pick(2) * (1 + pick(5));
        if (j.test == Test::Unknown) j.of = test(1);
        const Place c = counter(m, upwards ? pick(j.number) : 1 + pick(5));
        j.counter = c;
        if (!upwards && pick(2)) {
            Jumping& set = before.emplace_back();
            set.what = Jumpings::Set;
            set.counter = c;
            set.number = 1 + pick(5);
        }
        j.then = jump_list(m, depth - 1, true, true, cases, upwards ? &c : nullptr);
        if (j.test == Test::True) {     // (one that is passed by, so that the loop never ends, makes the whole program anew)
            Jumping guard;
            guard.what = Jumpings::Guard;
            guard.counter = c;
            j.then.insert(j.then.begin() + (pick(3) ? 0 : pick(static_cast<int>(j.then.size()) + 1)), std::move(guard));
        }
        return j;
    }
    static void all_lists(JumpList& list, bool in_loop, std::vector<std::pair<JumpList*, bool>>& out) {
        out.emplace_back(&list, in_loop);
        for (Jumping& j : list) {
            const bool inside = in_loop || j.what == Jumpings::Loop || j.what == Jumpings::Switch;
            if (j.what == Jumpings::If || j.what == Jumpings::Loop || j.what == Jumpings::Switch) all_lists(j.then, inside, out);
            if (!j.otherwise.empty()) all_lists(j.otherwise, inside, out);
        }
    }
    void put_somewhere(JumpList& list, bool in_loop, Jumping what) {
        std::vector<std::pair<JumpList*, bool>> lists;
        all_lists(list, false, lists);
        if (in_loop && std::ranges::any_of(lists, &std::pair<JumpList*, bool>::second)) std::erase_if(lists, [](const auto& l) { return !l.second; });
        JumpList& to = *any(lists).first;
        to.insert(to.begin() + pick(static_cast<int>(to.size()) + 1), std::move(what));
    }
    // A goto to a place before it counts how often it goes there.
    void count_backwards(JumpList& list, Making& m, std::set<int>& seen) {
        for (Jumping& j : list) {
            if (j.what == Jumpings::Label) seen.insert(j.label);
            if (j.what == Jumpings::Goto && seen.contains(j.label)) {
                j.of = nullptr;
                j.counter = counter(m, 1 + pick(4));
            }
            count_backwards(j.then, m, seen);
            count_backwards(j.otherwise, m, seen);
        }
    }
    void jumps() {
        const auto outer = counters_.size();
        Making m;
        const Place sum = inner_variable("u", {word_, false});
        counters_.push_back(sum);
        const auto list = std::make_shared<JumpList>();
        list->push_back(jump_loop(m, 2, nullptr, *list));
        for (Jumping& j : jump_list(m, 2, false, false, nullptr, nullptr)) list->push_back(std::move(j));
        for (int n = 1 + pick(3); n > 0; --n) {
            const int label = m.steps.new_label();
            Jumping to;
            to.what = Jumpings::Label;
            to.label = label;
            put_somewhere(*list, pick(5) != 0, std::move(to));
            for (int ways = 1 + pick(2); ways > 0; --ways) {
                Jumping from;
                from.what = Jumpings::Goto;
                from.label = label;
                if (pick(3)) from.of = test(1);
                if (pick(2)) list->insert(list->begin(), std::move(from));      // (into the loop from before it)
                else put_somewhere(*list, false, std::move(from));
            }
        }
        std::set<int> seen;
        count_backwards(*list, m, seen);
        lay_out(*list, m.steps, sum, -1, -1);
        const Place to = variables_.front();
        const std::string labels = fresh("in") + "_";
        counters_.resize(outer);
        put({[=, counters = m.counters](Writer& w) {
                 std::string all = std::format("{{ unsigned {} = 0;", sum.before);
                 for (const auto& [c, first] : counters) all += std::format(" int {} = {};", c.before, first);
                 w.line(all);
                 write_jumps(*list, w, labels, sum.before);
                 w.line(std::format("{0} = ({1})({0} + {2}); }}", to.before, w.name(to.type), sum.before));
             },
             [=, steps = m.steps, counters = m.counters](Run& r, Frame& f) {
                 in_frame(sum, f) = 0;
                 for (const auto& [c, first] : counters) in_frame(c, f) = first;
                 for (int at = 0; at < static_cast<int>(steps.all.size());) {
                     r.step();
                     at = steps.all[static_cast<std::size_t>(at)](r, f);
                     if (at < 0) return Flow::Return;
                 }
                 std::int64_t& v = in_frame(to, f);
                 v = held(v + in_frame(sum, f), to.type);
                 return Flow::Next;
             }});
    }

    void statement(int depth) {
        if (kind_ == Kind::All ? pick(3) == 0 : pick(2) == 0)
            switch (kind_ == Kind::All ? static_cast<Kind>(pick(static_cast<int>(Kind::All))) : kind_) {
            case Kind::Huge:
                if (word_ == 2 && !is_pure_) return huge();
                break;
            case Kind::Records: return record_statement();
            case Kind::Conventions:
                if (!is_pure_ && pick(2)) return based();
                return call_statement();
            case Kind::Switches: if (depth > 0) return switches(depth); break;
            case Kind::Alloca: if (!own_stack_) return room(); break;
            case Kind::Unreachable: if (depth > 0) return unreachable(depth); break;
            case Kind::Endings:
                if (!is_pure_) return endings();
                break;
            case Kind::Jumps: if (depth > 0) return jumps(); break;
            case Kind::Longs: return longs();
            case Kind::Inline: return call_statement();
            default: break;
            }
        switch (depth > 0 ? pick(12) : pick(6)) {
        case 0: case 1: case 2: case 3: case 4: return assignment();
        case 5: return call_statement();
        case 6: case 7: return condition(depth);
        case 8: case 9: return loop(depth);
        case 10: return switches(depth);
        default: {
            const NodeP t = test(1);
            const Statement out = leave();
            put({[=](Writer& w) {
                     w.line(std::format("if ({})", w.text(*t)));
                     ++w.indent;
                     out.write(w);
                     --w.indent;
                 },
                 [=](Run& r, Frame& f) { return r.value(*t, f).i != 0 ? out.run(r, f) : Flow::Next; }});
        }
        }
    }

    // --- declarations ---
    void records() {
        const int many = has(Kind::Records) ? 4 : has(Kind::BitFields) ? 3 : 1;
        for (int i = 0; i < many; ++i) {
            Record r;
            r.name = std::format("struct R{}", i);
            const bool with_bits = has(Kind::BitFields) && pick(3);
            for (int n = 1 + pick(with_bits ? 8 : 5); n > 0; --n) {
                Field f{std::format("m{}", r.fields.size()), type(), 0, 0};
                if (with_bits && pick(4)) {
                    f.type = {word_, pick(3) == 0};
                    f.width = 1 + pick(8 * word_);
                    if (pick(2)) f.width = std::min(f.width, 1 + pick(7));
                } else if (pick(4) == 0) f.count = 1 + pick(pick(4) ? 4 : 12);
                r.slots += std::max(f.count, 1);
                r.fields.push_back(std::move(f));
            }
            head_ += r.name + " {";
            const Writer w{word_, {}, 0};
            for (const Field& f : r.fields)
                head_ += std::format(" {}{} {}{};", f.width != 0 && f.type.is_signed ? "signed " : "", w.name(f.type), f.name, f.width != 0 ? std::format(" : {}", f.width) : f.count != 0 ? std::format("[{}]", f.count) : "");
            head_ += " };\n";
            records_.push_back(std::move(r));
        }
    }
    int more_globals(int n) {
        const auto at = static_cast<int>(memory_.size());
        memory_.resize(memory_.size() + static_cast<std::size_t>(n));
        return at;
    }
    void globals() {
        const Writer w{word_, {}, 0};
        const auto first_value = [&](Type t, Value& v) {
            const NodeP n = t.is_float ? nullptr : number();
            if (n) v.i = held(n->value.i, t);
            else v.f = (pick(400) - 100) / 8.0;
            return n ? w.number(v.i, widest(t)) : std::format("{:.3f}{}", v.f, t.bytes == 4 ? "F" : "");
        };
        for (int i = 0; i < 7; ++i) {
            Place p;
            p.before = std::format("g{}", i);
            p.type = i == 0 ? int_type() : type();
            p.slot = more_globals(1);
            p.is_global = true;
            head_ += std::format("{} {} = ({}){};\n", w.name(p.type), p.before, w.name(p.type), first_value(p.type, memory_[static_cast<std::size_t>(p.slot)]));
            globals_.push_back(std::move(p));
        }
        if (has(Kind::Longs)) {        // (each long by way of a pointer too)
            const std::size_t many = globals_.size();
            for (std::size_t i = 0; i < many; ++i) {
                Place p = globals_[i];
                if (p.type.bytes != 4 || p.type.is_float) continue;
                head_ += std::format("{0} *lp{1} = &{2};\n", w.name(p.type), i, p.before);
                p.before = std::format("*lp{}", i);
                globals_.push_back(std::move(p));
            }
        }
        for (int i = 0; i < 3; ++i) {
            Place p;
            p.before = std::format("a{}[", i);
            p.after = "]";
            p.type = i == 0 ? int_type() : type();
            p.mask = 7;
            p.stride = 1;
            p.slot = more_globals(8);
            p.is_global = true;
            std::string all;
            for (int k = 0; k < 8; ++k) all += std::format("{}({}){}", k == 0 ? "" : ", ", w.name(p.type), first_value(p.type, memory_[static_cast<std::size_t>(p.slot + k)]));
            head_ += std::format("{} a{}[8] = {{ {} }};\n", w.name(p.type), i, all);
            arrays_.push_back(std::move(p));
        }
        for (std::size_t i = 0; i < records_.size(); ++i) {
            Whole x;
            x.record = static_cast<int>(i);
            x.at.before = std::format("r{}[", i);
            x.at.after = "]";
            x.at.mask = 3;
            x.at.stride = records_[i].slots;
            x.at.slot = more_globals(4 * records_[i].slots);
            x.at.is_global = true;
            head_ += std::format("{} r{}[4] = {{ {{ {}0{} }} }};\n", records_[i].name, i, records_[i].fields.front().count != 0 ? "{ " : "", records_[i].fields.front().count != 0 ? " }" : "");
            global_wholes_.push_back(std::move(x));
        }
        far_array_ = more_globals(8);
        for (int i = 0; i < 8; ++i) memory_[static_cast<std::size_t>(far_array_ + i)].i = i * 11 - 20;
        const std::string all = "{ -20, -9, 2, 13, 24, 35, 46, 57 }";
        if (has(Kind::Conventions)) head_ += word_ == 2 ? std::format("int _far fb[8] = {};\nint _far *fp = fb;\n_segment sg;\n", all) : std::format("int fb[8] = {};\nint *fp = fb;\n", all);
        if (has(Kind::Endings)) {   // (the first array holds something, the second is written, and behind them is what the functions called add up)
            bytes_ = more_globals(2 * 256 + 1);
            for (int i = 0; i < 256; ++i) memory_[static_cast<std::size_t>(bytes_ + i)].i = (i * 7 + 1) & 255;
        }
        if (has(Kind::Huge) && word_ == 2) head_ += "extern char _huge hb[70000L];\nextern long _huge hl[18000];\n";
        if (has(Kind::Alloca) && !own_stack_) head_ += word_ == 2 ? "void * _cdecl _alloca(unsigned);\n" : "void * __cdecl _alloca(unsigned);\n";
    }

    void begin_function() {
        variables_.clear();
        wholes_.clear();
        counters_.clear();
        slots_ = loops_ = breakable_ = 0;
        recent_ = nullptr;
        block_ = std::make_shared<std::vector<Statement>>();
    }
    std::string conventions(bool is_inline) {
        static const std::vector<std::string> k16 = {"", "_pascal ", "_near ", "_far _pascal ", "_fastcall ", "_near _fastcall ", "_cdecl ", "_near _pascal "}, k32 = {"", "__stdcall ", "__fastcall ", "__cdecl "};
        const std::string storage = is_inline ? (pick(2) ? "static __inline " : "__inline ") : pick(4) == 0 ? "static " : "";
        kept_convention_ = has(Kind::Conventions) || pick(4) == 0 ? any(word_ == 2 ? k16 : k32) : "";
        return storage;
    }
    void function(int which) {
        begin_function();
        Function f;
        f.name = std::format("f{}", which);
        const bool is_inline = has(Kind::Inline) && pick(3) != 0;
        f.is_pure = is_pure_ = pick(2) == 0;
        result_ = f.result = type();
        record_ = f.record = has(Kind::Records) && pick(3) == 0 ? pick(static_cast<int>(records_.size())) : has(Kind::BitFields) && pick(5) == 0 ? pick(static_cast<int>(records_.size())) : -1;
        const Writer w{word_, {}, 0};
        std::string parameters;
        for (int i = pick(is_inline ? 4 : 6); i > 0; --i) {
            const std::string name = std::format("p{}", f.parameters.size());
            const int record = (has(Kind::Records) || has(Kind::BitFields)) && pick(3) == 0 ? pick(static_cast<int>(records_.size())) : -1;
            Place p;
            p.before = name;
            p.type = type();
            p.slot = slots_;
            f.parameters.push_back(p.type);
            f.records.push_back(record);
            parameters += std::format("{}{} {}", parameters.empty() ? "" : ", ", record >= 0 ? records_[static_cast<std::size_t>(record)].name : w.name(p.type), name);
            slots_ += record >= 0 ? records_[static_cast<std::size_t>(record)].slots : 1;
            if (record >= 0) wholes_.push_back({p, record});
            else variables_.push_back(p);
        }
        const std::string storage = conventions(is_inline);
        f.head = std::format("{}{} {}{}({})", storage, f.record >= 0 ? records_[static_cast<std::size_t>(f.record)].name : w.name(f.result), kept_convention_, f.name, parameters.empty() ? "void" : parameters);
        // (the first variable is a whole one: the pieces that go through pointers give what they read to it)
        for (int i = is_inline ? 1 : 1 + pick(4); i > 0; --i) {
            Place p;
            p.before = std::format("v{}", i);
            p.type = i == 1 ? whole_type() : type();
            const NodeP first = cast(leaf(p.type.is_float), p.type, true);
            p.slot = slots_++;
            put({[=](Writer& out) { out.line(std::format("{} {} = {};", out.name(p.type), p.before, out.text(*first))); },
                 [=](Run& r, Frame& frame) {
                     Value v = r.value(*first, frame);
                     v.i = held(v.i, p.type);
                     r.at(p, frame) = v;
                     return Flow::Next;
                 }});
            variables_.insert(variables_.begin(), p);
        }
        if (has(Kind::Records) || has(Kind::BitFields))
            for (std::size_t i = 0; i < records_.size(); ++i) {
                if (pick(2)) continue;
                Whole x;
                x.record = static_cast<int>(i);
                x.at.before = std::format("s{}", i);
                x.at.slot = slots_;
                const Whole from = whole_of(x.record);
                const int slots = records_[i].slots;
                const std::string name = records_[i].name;
                slots_ += slots;
                // (a declaration behind the others: the first value is put there by an initializer)
                put({[=](Writer& out) { out.line(std::format("{} {} = {};", name, x.at.before, out.text(from.at))); },
                     [=](Run& r, Frame& frame) {
                         r.copy(x, r.whole(from, slots, frame), frame);
                         return Flow::Next;
                     }});
                wholes_.push_back(std::move(x));
            }
        for (int n = is_inline ? pick(3) : 1 + pick(5); n > 0; --n) statement(is_inline ? 1 : 2);
        put(give());
        if (has(Kind::Unreachable) && pick(3) == 0) {   // behind the last return
            const Block dead = body(1);
            const Statement again = give();
            put({[=](Writer& out) { write_block(dead, out); again.write(out); }, [](Run&, Frame&) { return Flow::Next; }});
        }
        f.slots = slots_;
        f.body = block_;
        functions_.push_back(std::move(f));
    }

    // `v` kept in the results: in as many words as it has.
    void keep(std::string what, NodeP v) {
        const int word = word_, first = results_;
        const Type t = v->type;
        const int words = std::max(1, (t.is_float ? 4 : t.bytes) / word);
        results_ += words;
        for (int i = 0; i < words; ++i) calls_.push_back(what + (words > 1 ? std::format(", word {}", i) : ""));
        put({[=](Writer& w) {
                 const std::string wide = t.is_float ? "unsigned long" : w.name({t.bytes, false}), from = t.is_float ? std::format("(long)({} * 8.0)", w.text(*v)) : w.text(*v);
                 if (words == 1) w.line(std::format("results[{}] = (unsigned){};", first, from));
                 else {
                     w.line(std::format("{{ {0} t = ({0}){1};", wide, from));
                     for (int i = 0; i < words; ++i) w.line(std::format("results[{}] = (unsigned)(t >> {});", first + i, 8 * word * i));
                     w.line("}");
                 }
             },
             [=](Run& r, Frame& f) {
                 const Value x = r.value(*v, f);
                 const auto all = static_cast<std::uint64_t>(t.is_float ? static_cast<std::int64_t>(x.f * 8) : x.i);
                 for (int i = 0; i < words; ++i) r.results.push_back(static_cast<std::uint32_t>(all >> (8 * word * i)) & (word == 2 ? 0xFFFFu : 0xFFFFFFFFu));
                 return Flow::Next;
             }});
    }
    void start() {
        begin_function();
        is_pure_ = false;
        const Writer w{word_, {}, 0};
        if (has(Kind::Endings)) put({[](Writer& out) { out.line("{ int i; for (i = 0; i < 256; i++) xb[i] = (unsigned char)(i * 7 + 1); }"); }, [](Run&, Frame&) { return Flow::Next; }});
        for (int t = 0; t < 3; ++t)
            for (const Function& f : functions_) {
                if (f.record >= 0) {
                    Whole to = one_of(global_wholes_[static_cast<std::size_t>(f.record)], false);
                    const auto arguments = std::make_shared<std::vector<Argument>>(arguments_for(f, 0));
                    const Function* const called = &f;
                    put({[=](Writer& out) { out.line(std::format("{} = {}({});", out.text(to.at), called->name, out.text(*arguments))); },
                         [=](Run& r, Frame& frame) {
                             r.copy(to, r.called(*called, *arguments, frame), frame);
                             return Flow::Next;
                         }});
                } else {
                    const NodeP n = call_of(f, 0);
                    keep(std::format("call {} of {}", t + 1, f.name), n);
                }
            }
        for (const Place& p : globals_) keep(p.before, load(p, word_));
        for (const Place& a : arrays_)
            for (int i = 0; i < 8; ++i) {
                Place p = a;
                p.before += std::to_string(i);
                p.slot += i;
                keep(w.text(p), load(p, word_));
            }
        for (const Whole& all : global_wholes_)
            for (int i = 0; i < 4; ++i) {
                Whole one = all;
                one.at.before += std::to_string(i);
                one.at.slot += i * one.at.stride;
                const Record& r = records_[static_cast<std::size_t>(one.record)];
                for (std::size_t m = 0; m < r.fields.size(); ++m)
                    for (int e = 0; e < std::max(r.fields[m].count, 1); ++e) {
                        const Place p = member(one, static_cast<int>(m), e);
                        keep(w.text(p), load(p, word_));
                    }
            }
        if (has(Kind::Endings)) {
            Place sum = calls_place();
            sum.before = "ew";
            sum.type = {word_, false};
            keep(sum.before, load(sum, word_));
            for (int i = 0; i < 176; ++i) {
                Place p = byte_at(1, i);
                p.before = std::format("yb[{}]", i);
                p.type = {1, false};
                keep(p.before, load(p, word_));
            }
        }
        if (has(Kind::Conventions))
            for (int i = 0; i < 8; ++i) {
                Place p;
                p.before = std::format("fb[{}]", i);
                p.type = int_type();
                p.slot = far_array_ + i;
                p.is_global = true;
                keep(p.before, load(p, word_));
            }
    }

    std::mt19937 random_;
    Kind kind_;
    int word_;
    bool own_stack_, has_eight_, has_floats_, has_wide_;
    std::string head_, kept_convention_;
    std::vector<Record> records_;
    std::vector<Value> memory_;             // the globals' first values
    std::vector<Place> globals_, arrays_;
    std::vector<Whole> global_wholes_;      // an array of each record
    int far_array_ = 0, bytes_ = 0;
    std::set<int> sizes_;                   // of the records that are copied as a whole
    std::deque<Function> functions_;        // (a call holds the address of what it calls)
    std::vector<std::string> calls_;
    int results_ = 0;
    // of the function made
    std::vector<Place> variables_, counters_;
    std::vector<Whole> wholes_;
    Block block_;
    NodeP recent_;                          // longs: the long that was stored last
    Type result_;
    int record_ = -1, slots_ = 0, loops_ = 0, breakable_ = 0, named_ = 0;
    bool is_pure_ = false;
};

std::optional<KindProgram> Maker::run() {
    records();
    globals();
    for (int n = 3 + pick(4), i = 0; i < n; ++i) function(i);
    start();
    const Block all = block_;
    std::optional<Run> done;
    try {
        do {
            done.emplace(word_, memory_);
            Frame frame;
            frame.slots.resize(static_cast<std::size_t>(slots_));
            run_block(all, *done, frame);
        } while (done->rewrote);
    } catch (const TooLong&) {
        return std::nullopt;
    }
    KindProgram out;
    out.calls = calls_;
    out.expected = done->results;
    Writer w{word_, {}, 0};
    for (const Function& f : functions_) {
        w.line(f.head + " {");
        write_block(f.body, w);
        w.line("}");
    }
    std::string last;
    int results = results_;
    if (word_ == 2)
        for (const auto& [at, v] : done->huge) {   // (what was put into the huge arrays)
            const std::string what = std::format("{}[{}L]", at.first == 0 ? "hb" : "hl", at.second);
            last += std::format("    results[{}] = (unsigned){};\n", results++, what);
            out.calls.push_back(what);
            out.expected.push_back(static_cast<std::uint32_t>(v.i) & 0xFFFFu);
        }
    Writer s{word_, {}, 0};
    write_block(all, s);
    if (has(Kind::Endings)) {
        const std::string of = word_ == 2 ? "_cdecl" : "__cdecl";
        head_ += std::format("unsigned char xb[256] = {{ 0 }}, yb[256] = {{ 0 }};\nunsigned ew = 0;\nvoid * {0} memcpy(void *, const void *, unsigned);\nvoid * {0} memset(void *, int, unsigned);\nchar * {0} strcpy(char *, const char *);\n", of);
        if (pick(3)) head_ += "#pragma intrinsic(memcpy, memset, strcpy)\n";
        for (const int size : sizes_) head_ += std::format("struct B{0} {{ char c[{0}]; }};\n", size);
        for (int i = 0; i < 4; ++i) head_ += std::format("void e{}(unsigned a, unsigned b) {{ ew = ew * 3 + a * {}U + b; }}\n", i, i + 1);
    }
    out.source = head_ + w.out + std::format("unsigned results[{}] = {{ 1 }};\nvoid {}start(void) {{\n", results, word_ == 2 ? "_far " : "") + (word_ == 2 && has(Kind::Conventions) ? "    sg = (_segment)fb;\n" : "") + s.out + last + "}\n";
    return out;
}

}  // namespace

std::optional<Kind> kind_named(std::string_view name) {
    const auto it = std::ranges::find(kKindNames, name);
    return it == kKindNames.end() ? std::nullopt : std::optional(static_cast<Kind>(it - kKindNames.begin()));
}

std::string wrong_in(const KindProgram& program, int word, std::string_view switches, MadeBy maker, const std::filesystem::path& folder, const std::filesystem::path& microsoft, bool whole) {
    std::vector<std::uint32_t> got;
    std::string failed;
    if (word == 2) {
        RandomProgram p;
        p.source = program.source;
        p.calls = program.calls;
        p.ours_alone = true;
        const RunResult r = run_program(p, switches, maker, folder, microsoft);
        got.assign(r.results.begin(), r.results.end());
        failed = r.failed;
    } else {
        RunResult32 r = run_program_32(program.source, program.calls.size(), switches, maker, folder, microsoft, whole);
        got = std::move(r.results);
        failed = std::move(r.failed);
    }
    if (!failed.empty()) return failed + "\n";
    std::string out;
    for (std::size_t i = 0; i < program.calls.size(); ++i)
        if (got.at(i) != program.expected.at(i)) out += std::format("{}: {} is {:x}, not {:x}\n", i, program.calls[i], got[i], program.expected[i]);
    return out;
}

KindProgram random_kind(std::uint32_t seed, Kind kind, int word, bool own_stack, bool long_long) {
    // (one that takes too long to work out is made anew)
    for (std::uint32_t again = 0;; ++again)
        if (auto made = Maker(seed + again * 1'000'003u, kind, word, own_stack, long_long).run()) return std::move(*made);
}

}  // namespace cb::build::compare
