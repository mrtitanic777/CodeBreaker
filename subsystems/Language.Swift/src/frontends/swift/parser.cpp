// cb-unity: alone
// translate/frontends/swift/parser.cpp -- see parser.hpp; the tokens, the types and the expressions.
#include "translate/frontends/swift/parser.hpp"

#include <algorithm>
#include <array>

#include "core/error.hpp"
#include "parser_internal.hpp"

namespace cb::translate::frontends::swift {

namespace {

// How Swift groups its binary operators: a higher level holds tighter.
enum Level : int { kNoLevel = 0, kTernary = 2, kOr, kAnd, kCompare, kCoalesce, kCastLevel, kRange, kAdd, kMultiply, kShift };
enum class Side : std::uint8_t { Left, Right, Neither };
struct Operator {
    std::string_view text;
    int level;
    Side side;
};
constexpr std::array kOperators = std::to_array<Operator>({
    {"||", kOr, Side::Left}, {"&&", kAnd, Side::Left},
    {"==", kCompare, Side::Neither}, {"!=", kCompare, Side::Neither}, {"===", kCompare, Side::Neither}, {"!==", kCompare, Side::Neither}, {"<", kCompare, Side::Neither},
    {"<=", kCompare, Side::Neither}, {">", kCompare, Side::Neither}, {">=", kCompare, Side::Neither}, {"~=", kCompare, Side::Neither},
    {"??", kCoalesce, Side::Right}, {"...", kRange, Side::Neither}, {"..<", kRange, Side::Neither},
    {"+", kAdd, Side::Left}, {"-", kAdd, Side::Left}, {"&+", kAdd, Side::Left}, {"&-", kAdd, Side::Left}, {"|", kAdd, Side::Left}, {"^", kAdd, Side::Left},
    {"*", kMultiply, Side::Left}, {"/", kMultiply, Side::Left}, {"%", kMultiply, Side::Left}, {"&*", kMultiply, Side::Left}, {"&", kMultiply, Side::Left},
    {"<<", kShift, Side::Neither}, {">>", kShift, Side::Neither}, {"&<<", kShift, Side::Neither}, {"&>>", kShift, Side::Neither},
});
constexpr std::array<std::string_view, 15> kAssignments = {"+=", "-=", "*=", "/=", "%=", "&+=", "&-=", "&*=", "&=", "|=", "^=", "<<=", ">>=", "&<<=", "&>>="};

constexpr int kLongest = 1000;   // `a + b + c ...`, `a.b.c ...`: each makes the tree one deeper, and what walks it recurses

const Operator* find_operator(const std::string& text) {
    const auto it = std::ranges::find(kOperators, text, &Operator::text);
    return it == kOperators.end() ? nullptr : &*it;
}

}  // namespace

// ---- tokens

bool Parser::take_mark(std::string_view text) {
    if (!mark(text)) return false;
    take();
    return true;
}
bool Parser::take_word(std::string_view text) {
    if (!word(text)) return false;
    take();
    return true;
}
std::string Parser::shown() const {
    if (now().kind == TokenKind::End) return "the end";
    if (now().kind == TokenKind::String) return "a string";
    return "'" + now().text + "'";
}
void Parser::want_mark(std::string_view text) {
    if (!take_mark(text)) fail("'" + std::string(text) + "' expected, not " + shown());
}
void Parser::want_word(std::string_view text) {
    if (!take_word(text)) fail("'" + std::string(text) + "' expected, not " + shown());
}
bool Parser::keyword(const Token& t) {
    static constexpr std::array<std::string_view, 48> kWords = {
        "associatedtype", "class", "deinit", "enum", "extension", "fileprivate", "func", "import", "init", "inout", "internal", "let", "operator", "precedencegroup", "private", "protocol",
        "public", "rethrows", "static", "struct", "subscript", "typealias", "var", "break", "case", "catch", "continue", "default", "defer", "do", "else", "fallthrough", "for", "guard", "if",
        "in", "repeat", "return", "switch", "throw", "where", "while", "as", "false", "is", "nil", "true", "try"};
    return t.kind == TokenKind::Word && !t.quoted && std::ranges::find(kWords, t.text) != kWords.end();
}
std::string Parser::name(const char* what) {
    if (!at_name()) fail(std::string(what) + " expected, not " + shown());
    std::string out = now().text;
    take();
    return out;
}
std::string Parser::any_name(const char* what) {
    if (now().kind != TokenKind::Word) fail(std::string(what) + " expected, not " + shown());
    std::string out = now().text;
    take();
    return out;
}
template <class F> auto Parser::attempt(F&& read) -> decltype(read()) {
    const std::size_t from = i_;
    const int depth = depth_;
    std::vector<std::pair<std::size_t, Token>> cuts;
    std::swap(cuts, cuts_);
    decltype(read()) out{};
    try {
        out = read();
    } catch (const ParseError&) {
        out = {};
        depth_ = depth;
    }
    if (!out) {
        for (auto it = cuts_.rbegin(); it != cuts_.rend(); ++it) list_[it->first] = std::move(it->second);
        i_ = from;
        cuts_ = std::move(cuts);
    } else {
        std::ranges::move(cuts_, std::back_inserter(cuts));
        cuts_ = std::move(cuts);
    }
    return out;
}

// ---- types

bool Parser::take_less() {
    if (!oper("<")) return false;
    take();
    return true;
}
bool Parser::take_greater() {
    if (now().kind != TokenKind::Operator || !now().text.starts_with('>')) return false;
    if (now().text.size() == 1) {
        take();
        return true;
    }
    // `>>`, `>?`, `>=`: the rest is a token of its own, against what is before it
    cuts_.emplace_back(i_, now());
    Token& t = list_[i_];
    t.text.erase(0, 1);
    ++t.at.column;
    t.touches_left = true;
    t.on_new_line = false;
    if (t.text == "=") t.kind = TokenKind::Mark;
    return true;
}
std::vector<const Type*> Parser::generic_args() {
    std::vector<const Type*> out;
    do out.push_back(type());
    while (take_mark(","));
    if (!take_greater()) fail("'>' expected, not " + shown());
    return out;
}
const Type* Parser::type() {
    const Deeper deeper(*this);
    const Position at = now().at;
    if (mark("@")) {
        take();
        const std::string word = "@" + any_name("the attribute's name");
        return type_at(at, QualifiedType{word, type()});
    }
    if (word("inout") || ((word("some") || word("any") || word("borrowing") || word("consuming") || word("sending")) && ahead().kind == TokenKind::Word && !ahead().on_new_line)) {
        const std::string word = now().text;
        take();
        return type_at(at, QualifiedType{word, type()});
    }
    const Type* first = type_without_composition();
    if (oper("&")) {
        CompositionType c{{first}};
        while (oper("&")) {
            take();
            c.parts.push_back(type_without_composition());
        }
        first = type_at(at, std::move(c));
    }
    bool async = false, throws = false;
    const bool arrow = mark("->") || ((word("throws") || word("async") || word("rethrows")) && std::holds_alternative<TupleTypeForm>(first->form));
    if (!arrow) return first;
    const auto* params = std::get_if<TupleTypeForm>(&first->form);
    if (params == nullptr) fail("a function's parameters are written in brackets");
    effects(async, throws);
    want_mark("->");
    return type_at(at, FunctionType{params->elements, type(), throws, async});
}
const Type* Parser::type_without_composition() {
    const Type* t = type_primary();
    for (int links = 0;; ++links) {
        if (links > 100) fail("the type goes on too long");
        if (mark(".") && ahead().kind == TokenKind::Word && !now().on_new_line) {
            const Position at = now().at;
            take();
            NamedType inner{t, any_name("a type's name"), {}};
            if (oper("<") && take_less()) inner.args = generic_args();
            t = type_at(at, std::move(inner));
        } else if (now().kind == TokenKind::Operator && now().touches_left && (now().text == "?" || now().text == "!")) {
            t = type_at(now().at, OptionalType{t, now().text == "!"});
            take();
        } else return t;
    }
}
std::vector<TupleTypeElement> Parser::tuple_type_elements() {
    std::vector<TupleTypeElement> out;
    want_mark("(");
    while (!mark(")")) {
        TupleTypeElement e;
        if (now().kind == TokenKind::Word && is_mark(ahead(), ":")) {
            e.label = any_name("a label");
            take();
        } else if (now().kind == TokenKind::Word && ahead().kind == TokenKind::Word && is_mark(ahead(2), ":")) {   // (`_ name: T`)
            take();
            e.label = any_name("a label");
            take();
        }
        e.type = type();
        out.push_back(std::move(e));
        if (!take_mark(",")) break;
    }
    want_mark(")");
    return out;
}
const Type* Parser::type_primary() {
    const Position at = now().at;
    if (mark("[")) {
        take();
        const Type* first = type();
        if (take_mark(":")) {
            const Type* value = type();
            want_mark("]");
            return type_at(at, DictionaryType{first, value});
        }
        want_mark("]");
        return type_at(at, ArrayTypeForm{first});
    }
    if (mark("(")) {
        std::vector<TupleTypeElement> list = tuple_type_elements();
        // (a type in brackets is the type; the parameters of a function keep theirs)
        if (list.size() == 1 && !list[0].label && !mark("->") && !word("throws") && !word("async") && !word("rethrows")) return list[0].type;
        return type_at(at, TupleTypeForm{std::move(list)});
    }
    if (!at_name()) fail("a type expected, not " + shown());
    NamedType t{nullptr, now().text, {}};
    take();
    if (oper("<") && take_less()) t.args = generic_args();
    return type_at(at, std::move(t));
}

// ---- expressions

const Expr* Parser::whole_expression() {
    const Expr* e = expression();
    if (now().kind != TokenKind::End) fail("the end of the \\(...) expected, not " + shown());
    return e;
}

// an assignment is the loosest and groups to the right
const Expr* Parser::expression() {
    const Deeper deeper(*this);
    const Position at = now().at;
    const Expr* left = operand();
    if (mark("=") || (now().kind == TokenKind::Operator && std::ranges::find(kAssignments, now().text) != kAssignments.end())) {
        const std::string op = now().text;
        take();
        return expr_at(at, AssignExpr{op, left, expression()});
    }
    return left;
}
const Expr* Parser::operand() {
    const Position at = now().at;
    // `try` and `await` hold everything to their right, an assignment left out
    if (word("try")) {
        take();
        TryKind kind = TryKind::Plain;
        if (now().kind == TokenKind::Operator && now().touches_left && (now().text == "?" || now().text == "!")) {
            kind = now().text == "?" ? TryKind::Optional : TryKind::Force;
            take();
        }
        const Deeper deeper(*this);
        return expr_at(at, TryExpr{kind, operand()});
    }
    if (word("await") && !ahead().on_new_line && (ahead().kind == TokenKind::Word || ahead().kind == TokenKind::Mark) && !is_mark(ahead(), ".") && !is_mark(ahead(), "=") && !is_mark(ahead(), ")") &&
        !is_mark(ahead(), ",")) {
        take();
        const Deeper deeper(*this);
        return expr_at(at, AwaitExpr{operand()});
    }
    const Expr* e = climb(prefixed(), kOr);
    if (oper("?") && !now().touches_left) {
        take();
        const Expr* then = nullptr;
        {
            const Closures inside(*this, true);
            then = expression();
        }
        want_mark(":");
        const Deeper deeper(*this);
        return expr_at(at, TernaryExpr{e, then, operand()});
    }
    return e;
}
// the operators at `least` and above after `left`
const Expr* Parser::climb(const Expr* left, int least) {
    const auto to_the_right = [&](int level) {
        if (word("try") || word("await")) return operand();   // (`a ?? try f()`)
        return climb(prefixed(), level);
    };
    int not_again = kNoLevel;   // the level of an operator that does not group with itself
    for (int links = 0;; ++links) {
        if (links > kLongest) fail("the expression goes on too long");
        const Position at = now().at;
        if (word("is") || word("as")) {
            if (kCastLevel < least) return left;
            if (not_again == kCastLevel) fail("two casts beside each other need brackets");
            CastKind kind = word("is") ? CastKind::Is : CastKind::As;
            take();
            if (kind == CastKind::As && now().kind == TokenKind::Operator && now().touches_left && (now().text == "?" || now().text == "!")) {
                kind = now().text == "?" ? CastKind::Try : CastKind::Force;
                take();
            }
            left = expr_at(at, CastExpr{kind, left, type()});
            continue;
        }
        if (now().kind != TokenKind::Operator) return left;
        const Operator* op = find_operator(now().text);
        if (op == nullptr) {
            if (now().text == "?" || std::ranges::find(kAssignments, now().text) != kAssignments.end()) return left;
            fail("the operator " + now().text + " is not one of Swift's own: operators a program declares are not read yet");
        }
        if (now().touches_left != now().touches_right) {
            // (against what follows only: a new statement's prefix operator on a line of its own)
            if (now().on_new_line) return left;
            fail("the operator " + now().text + " has a space on one side only");
        }
        if (op->level < least) return left;
        if (op->level == not_again) fail("the operators here do not group by themselves: brackets are needed at " + now().text);
        take();
        const Expr* right = to_the_right(op->side == Side::Right ? op->level : op->level + 1);
        left = expr_at(at, BinaryExpr{std::string(op->text), left, right});
        not_again = op->side == Side::Neither ? op->level : kNoLevel;
    }
}
const Expr* Parser::prefixed() {
    const Position at = now().at;
    if (now().kind == TokenKind::Operator) {
        const std::string op = now().text;
        if (!now().touches_right) fail("a value expected, not " + shown());
        const Deeper deeper(*this);
        if (op == "&") {
            take();
            return expr_at(at, InOutExpr{prefixed()});
        }
        if (op == "..<" || op == "...") {   // (`..<n`: a range open to the left)
            take();
            return expr_at(at, PrefixExpr{op, climb(prefixed(), kAdd)});
        }
        // (`!!x` and `-~x` would be operators of their own names: Swift asks for brackets)
        if (op != "-" && op != "+" && op != "!" && op != "~") fail("a value expected, not " + shown());
        take();
        return expr_at(at, PrefixExpr{op, prefixed()});
    }
    return postfixed(primary());
}
bool Parser::closure_follows() const { return closures_ && mark("{"); }

const Expr* Parser::postfixed(const Expr* e) {
    for (int links = 0;; ++links) {
        if (links > kLongest) fail("the expression goes on too long");
        const Position at = now().at;
        if (mark(".")) {
            if (ahead().kind == TokenKind::Integer && ahead().text.find('_') == std::string::npos) {   // `pair.0`
                take();
                const std::string text = now().text;
                take();
                e = expr_at(at, MemberExpr{e, text, {}});
                continue;
            }
            if (ahead().kind == TokenKind::Float) {   // (`pair.0.1` reads as the number 0.1)
                take();
                const std::string text = now().text;
                take();
                const std::size_t dot = text.find('.');
                if (dot == std::string::npos) fail("a member expected");
                e = expr_at(at, MemberExpr{expr_at(at, MemberExpr{e, text.substr(0, dot), {}}), text.substr(dot + 1), {}});
                continue;
            }
            take();
            std::string member = any_name("a member's name");
            e = expr_at(at, MemberExpr{e, std::move(member), name_generic_args()});
            continue;
        }
        if (mark("(") && !now().on_new_line) {
            CallExpr c{e, arguments(")"), 0};
            if (closure_follows()) {
                c.args.push_back({std::nullopt, closure()});
                c.trailing = 1;
                while (now().kind == TokenKind::Word && !keyword(now()) && is_mark(ahead(), ":") && is_mark(ahead(2), "{")) {
                    std::string label = any_name("a label");
                    take();
                    c.args.push_back({std::move(label), closure()});
                    ++c.trailing;
                }
            }
            e = expr_at(at, std::move(c));
            continue;
        }
        if (mark("[") && !now().on_new_line) {
            e = expr_at(at, SubscriptExpr{e, arguments("]")});
            continue;
        }
        if (closure_follows() && !now().on_new_line && (std::holds_alternative<NameExpr>(e->form) || std::holds_alternative<MemberExpr>(e->form) || std::holds_alternative<ImplicitMember>(e->form))) {
            CallExpr c{e, {}, 1};
            c.args.push_back({std::nullopt, closure()});
            e = expr_at(at, std::move(c));
            continue;
        }
        if (now().kind == TokenKind::Operator && now().touches_left && !now().on_new_line) {
            const std::string& op = now().text;
            if (op == "!") {
                take();
                e = expr_at(at, ForceUnwrap{e});
                continue;
            }
            if (op == "?") {
                take();
                e = expr_at(at, OptionalChain{e});
                continue;
            }
            if (op == "..." && !now().touches_right) {   // (`x...`: a range open to the right)
                take();
                return expr_at(at, PostfixExpr{"...", e});
            }
        }
        return e;
    }
}
// `<...>` after a name is its type arguments where what follows cannot follow a comparison
std::vector<const Type*> Parser::name_generic_args() {
    if (!oper("<") || !now().touches_left) return {};
    const auto read = attempt([&]() -> std::optional<std::vector<const Type*>> {
        take();
        std::vector<const Type*> args = generic_args();
        const Token& t = now();
        const bool ends = t.kind == TokenKind::End || t.on_new_line || (t.kind == TokenKind::Mark && std::string_view("()]}.,;:{=").find(t.text) != std::string_view::npos) ||
                          (t.kind == TokenKind::Operator && t.touches_left && (t.text == "!" || t.text == "?"));
        if (!ends) return std::nullopt;
        return args;
    });
    return read.value_or(std::vector<const Type*>());
}
std::vector<Argument> Parser::arguments(std::string_view close) {
    const Closures inside(*this, true);
    take();
    std::vector<Argument> out;
    while (!mark(close)) {
        Argument a;
        if (now().kind == TokenKind::Word && is_mark(ahead(), ":")) {
            a.label = any_name("a label");
            take();
        }
        if (now().kind == TokenKind::Operator && !now().touches_right && (is_mark(ahead(), ",") || is_mark(ahead(), ")")) && find_operator(now().text) != nullptr) {
            a.value = expr_at(now().at, NameExpr{now().text, {}});   // (an operator given as a function: `reduce(0, +)`)
            take();
        } else a.value = expression();
        out.push_back(std::move(a));
        if (!take_mark(",")) break;
    }
    want_mark(close);
    return out;
}
const Expr* Parser::string(const Token& t) {
    StringLiteral s;
    for (const auto& part : t.parts) {
        if (const auto* text = std::get_if<std::string>(&part)) s.parts.emplace_back(*text);
        else {
            Parser inner(arena_, std::get<Interpolation>(part).tokens, file_);
            inner.depth_ = depth_ + 1;
            s.parts.emplace_back(inner.whole_expression());
        }
    }
    return expr_at(t.at, std::move(s));
}
const Expr* Parser::primary() {
    const Deeper deeper(*this);
    const Token t = now();
    switch (t.kind) {
        case TokenKind::Integer: take(); return expr_at(t.at, IntegerLiteral{t.integer});
        case TokenKind::Float: take(); return expr_at(t.at, FloatLiteral{t.floating});
        case TokenKind::String: take(); return string(t);
        case TokenKind::Word: {
            if (!t.quoted) {
                if (t.text == "true" || t.text == "false") {
                    take();
                    return expr_at(t.at, BooleanLiteral{t.text == "true"});
                }
                if (t.text == "nil") {
                    take();
                    return expr_at(t.at, NilLiteral{});
                }
                if (t.text == "if" || t.text == "switch") fail("'" + t.text + "' used as a value is not read yet");
            }
            NameExpr n{name("a value"), {}};
            n.args = name_generic_args();
            return expr_at(t.at, std::move(n));
        }
        case TokenKind::Mark:
            if (t.text == "(") {
                const Closures inside(*this, true);
                return expr_at(t.at, TupleExpr{arguments(")")});
            }
            if (t.text == "[") return bracketed();
            if (t.text == "{") return closure();
            if (t.text == "." && ahead().kind == TokenKind::Word) {
                take();
                return expr_at(t.at, ImplicitMember{any_name("a member's name")});
            }
            if (t.text == "#") fail("#" + ahead().text + " is not read yet");
            break;
        default: break;
    }
    fail("a value expected, not " + shown());
}
// `[a, b]`, `[k: v]`, `[]`, `[:]`; `[Int]` before `(` is a type, which reads as a list of one name (or, `[Int?]`, of one chain)
const Expr* Parser::bracketed() {
    const Closures inside(*this, true);
    const Position at = now().at;
    take();
    if (take_mark("]")) return expr_at(at, ArrayLiteral{});
    if (mark(":") && is_mark(ahead(), "]")) {
        take();
        take();
        return expr_at(at, DictionaryLiteral{});
    }
    const Expr* first = expression();
    if (take_mark(":")) {
        DictionaryLiteral d{{{first, expression()}}};
        while (take_mark(",") && !mark("]")) {
            const Expr* k = expression();
            want_mark(":");
            d.entries.emplace_back(k, expression());
        }
        want_mark("]");
        return expr_at(at, std::move(d));
    }
    ArrayLiteral a{{first}};
    while (take_mark(",") && !mark("]")) a.elements.push_back(expression());
    want_mark("]");
    return expr_at(at, std::move(a));
}
void Parser::closure_signature(ClosureExpr& c) {
    if (mark("[")) {
        take();
        while (!mark("]")) {
            Capture one;
            if ((word("weak") || word("unowned")) && ahead().kind == TokenKind::Word) {
                one.ownership = now().text;
                take();
            }
            one.name = name("a captured name");
            if (take_mark("=")) one.value = expression();
            c.captures.push_back(std::move(one));
            if (!take_mark(",")) break;
        }
        want_mark("]");
    }
    if (mark("(")) {
        take();
        while (!mark(")")) {
            ClosureParam p{any_name("a parameter"), nullptr};
            if (take_mark(":")) p.type = type();
            c.params.push_back(std::move(p));
            if (!take_mark(",")) break;
        }
        want_mark(")");
    } else if (at_name() && !word("throws") && !word("async")) {
        do c.params.push_back({name("a parameter"), nullptr});
        while (take_mark(","));
    }
    bool async = false, throws = false;
    effects(async, throws);
    if (take_mark("->")) c.result = type();
    want_word("in");
    c.has_signature = true;
}
const Expr* Parser::closure() {
    const Deeper deeper(*this);
    const Closures inside(*this, true);
    const Position at = now().at;
    want_mark("{");
    ClosureExpr c;
    if (const auto with = attempt([&]() -> std::optional<ClosureExpr> {
            ClosureExpr s;
            closure_signature(s);
            return s;
        }))
        c = *with;
    while (!mark("}")) {
        if (now().kind == TokenKind::End) fail("a closure is not closed");
        c.body.push_back(statement());
        end_of_statement();
    }
    take();
    return expr_at(at, std::move(c));
}

Body parse(Arena& arena, std::string_view source, std::string_view file) { return Parser(arena, tokens(source, file), file).file(); }

}  // namespace cb::translate::frontends::swift
