// cb-unity: alone
// translate/frontends/swift/parser_stmt.cpp -- the parser's patterns, statements and declarations (parser.hpp).
#include <algorithm>
#include <array>

#include "parser_internal.hpp"

namespace cb::translate::frontends::swift {

// ---- patterns

const Pattern* Parser::pattern(Binding binding) {
    const Deeper deeper(*this);
    const Pattern* p = pattern_core(binding);
    for (int links = 0;; ++links) {
        if (links > 100) fail("the pattern goes on too long");
        const Position at = now().at;
        if (now().kind == TokenKind::Operator && now().text == "?" && now().touches_left) {
            take();
            p = pattern_at(at, OptionalPattern{p});
        } else if (word("as")) {
            take();
            p = pattern_at(at, AsPattern{p, type()});
        } else return p;
    }
}
TuplePattern Parser::tuple_pattern(Binding binding) {
    TuplePattern t;
    want_mark("(");
    while (!mark(")")) {
        std::optional<std::string> label;
        if (now().kind == TokenKind::Word && is_mark(ahead(), ":")) {
            label = any_name("a label");
            take();
        }
        t.elements.emplace_back(std::move(label), pattern(binding));
        if (!take_mark(",")) break;
    }
    want_mark(")");
    return t;
}
const Pattern* Parser::pattern_core(Binding binding) {
    const Position at = now().at;
    if (word("let") || word("var")) {
        const Binding inner = word("let") ? Binding::Let : Binding::Var;
        take();
        return pattern(inner);
    }
    if (word("_")) {
        take();
        return pattern_at(at, AnyPattern{});
    }
    if (word("is")) {
        take();
        return pattern_at(at, IsPattern{type()});
    }
    if (mark("(")) return pattern_at(at, tuple_pattern(binding));
    // `.name`, `Type.name`, with the values it holds
    std::size_t n = 0;
    while (ahead(n).kind == TokenKind::Word && !keyword(ahead(n)) && is_mark(ahead(n + 1), ".") && ahead(n + 2).kind == TokenKind::Word) n += 2;
    const bool dotted = n > 0 || (mark(".") && ahead().kind == TokenKind::Word);
    const std::size_t after = n > 0 ? n + 1 : 2;   // (the token after the last name)
    const bool simple = is_mark(ahead(after), "(") || is_mark(ahead(after), ":") || is_mark(ahead(after), ",") || is_mark(ahead(after), ")") || is_mark(ahead(after), "=") ||
                        is_word(ahead(after), "where") || (is_operator(ahead(after), "?") && ahead(after).touches_left);
    if (dotted && simple) {
        CasePattern c;
        for (std::size_t k = 0; k < n; k += 2) {
            c.of = type_at(now().at, NamedType{c.of, now().text, {}});
            take();
            if (k + 2 < n) take();
        }
        want_mark(".");
        c.name = any_name("a case's name");
        if (mark("(") && !now().on_new_line) c.values = tuple_pattern(binding);
        return pattern_at(at, std::move(c));
    }
    if (binding != Binding::None && at_name()) return pattern_at(at, BindPattern{name("a name"), binding == Binding::Var});
    return pattern_at(at, ValuePattern{expression()});
}

// ---- statements

Body Parser::file() {
    Body out;
    while (now().kind != TokenKind::End) {
        out.push_back(statement());
        end_of_statement();
    }
    return out;
}
Body Parser::block() {
    const Deeper deeper(*this);
    const Inside code(code_, code_ + 1);
    const Closures inside(*this, true);
    Body out;
    want_mark("{");
    while (!mark("}")) {
        if (now().kind == TokenKind::End) fail("a '{' is not closed");
        out.push_back(statement());
        end_of_statement();
    }
    take();
    return out;
}
bool Parser::statement_ends() const { return now().on_new_line || mark(";") || mark("}") || now().kind == TokenKind::End; }
void Parser::end_of_statement() {
    if (!statement_ends()) fail("the end of the statement expected, not " + shown());
    while (take_mark(";")) {}
}
std::vector<Condition> Parser::conditions() {
    const Closures none(*this, false);
    std::vector<Condition> out;
    do {
        Condition c;
        if (word("case")) {
            take();
            c.pattern = pattern(Binding::None);
            if (take_mark(":")) c.type = type();
            want_mark("=");
            c.value = expression();
        } else if (word("let") || word("var")) {
            c.unwraps = true;
            c.pattern = pattern(Binding::None);
            if (take_mark(":")) c.type = type();
            if (take_mark("=")) c.value = expression();
            else if (!std::holds_alternative<BindPattern>(c.pattern->form)) fail("'=' expected, not " + shown());
        } else c.value = expression();
        out.push_back(c);
    } while (take_mark(","));
    return out;
}
std::vector<CaseItem> Parser::case_items() {
    std::vector<CaseItem> out;
    do {
        CaseItem i{pattern(Binding::None), nullptr};
        if (take_word("where")) i.where = expression();
        out.push_back(i);
    } while (take_mark(","));
    return out;
}
std::optional<std::string> Parser::jump_label() {
    if (statement_ends() || !at_name()) return std::nullopt;
    return name("a label");
}
const Stmt* Parser::if_statement() {
    const Position at = now().at;
    const Deeper deeper(*this);
    want_word("if");
    IfStmt s{conditions(), block(), std::nullopt};
    if (take_word("else")) {
        if (word("if")) s.otherwise = Body{if_statement()};
        else s.otherwise = block();
    }
    return stmt_at(at, std::move(s));
}
Body Parser::statements_to_case() {
    const Closures inside(*this, true);
    Body out;
    while (!mark("}") && !word("case") && !word("default") && !(mark("@") && is_word(ahead(), "unknown"))) {
        if (now().kind == TokenKind::End) fail("a switch is not closed");
        out.push_back(statement());
        end_of_statement();
    }
    return out;
}
const Stmt* Parser::switch_statement() {
    const Position at = now().at;
    take();
    SwitchStmt s;
    {
        const Closures none(*this, false);
        s.subject = expression();
    }
    want_mark("{");
    while (!take_mark("}")) {
        SwitchCase c;
        if (mark("@")) {   // `@unknown default`
            take();
            want_word("unknown");
        }
        if (take_word("default")) c.is_default = true;
        else {
            want_word("case");
            c.items = case_items();
        }
        want_mark(":");
        c.body = statements_to_case();
        s.cases.push_back(std::move(c));
    }
    return stmt_at(at, std::move(s));
}
const Stmt* Parser::do_statement() {
    const Position at = now().at;
    take();
    DoStmt s{block(), {}};
    while (take_word("catch")) {
        CatchClause c;
        if (!mark("{")) {
            const Closures none(*this, false);
            c.items = case_items();
        }
        c.body = block();
        s.catches.push_back(std::move(c));
    }
    return stmt_at(at, std::move(s));
}
const Stmt* Parser::for_statement() {
    const Position at = now().at;
    take();
    ForStmt s;
    if (take_word("case")) s.pattern = pattern(Binding::None);
    else s.pattern = pattern(Binding::Let);
    if (take_mark(":")) s.type = type();
    want_word("in");
    {
        const Closures none(*this, false);
        s.sequence = expression();
        if (take_word("where")) s.where = expression();
    }
    s.body = block();
    return stmt_at(at, std::move(s));
}
const Stmt* Parser::statement() {
    const Deeper deeper(*this);
    if (at_name() && is_mark(ahead(), ":") && ahead(2).kind == TokenKind::Word) {
        std::string label = name("a label");
        take();
        if (!word("for") && !word("while") && !word("repeat") && !word("if") && !word("switch") && !word("do")) fail("a label belongs to a loop, an if, a switch or a do");
        Stmt named = *statement();
        named.label = std::move(label);
        return arena_.make<Stmt>(std::move(named));
    }
    const Position at = now().at;
    if (declaration_starts()) return stmt_at(at, DeclStmt{declaration()});
    if (mark("#") && !is_word(ahead(), "line") && !is_word(ahead(), "file")) fail("#" + ahead().text + " is not read yet");
    if (now().kind != TokenKind::Word || now().quoted) return stmt_at(at, ExprStmt{expression()});
    if (word("if")) return if_statement();
    if (word("switch")) return switch_statement();
    if (word("for")) return for_statement();
    if (word("do") && is_mark(ahead(), "{")) return do_statement();
    if (take_word("guard")) {
        std::vector<Condition> list = conditions();
        want_word("else");
        return stmt_at(at, GuardStmt{std::move(list), block()});
    }
    if (take_word("while")) {
        std::vector<Condition> list = conditions();
        return stmt_at(at, WhileStmt{std::move(list), block()});
    }
    if (take_word("repeat")) {
        Body b = block();
        want_word("while");
        return stmt_at(at, RepeatStmt{std::move(b), expression()});
    }
    if (take_word("defer")) return stmt_at(at, DeferStmt{block()});
    if (take_word("return")) return stmt_at(at, ReturnStmt{statement_ends() ? nullptr : expression()});
    if (take_word("throw")) return stmt_at(at, ThrowStmt{expression()});
    if (take_word("break")) return stmt_at(at, BreakStmt{jump_label()});
    if (take_word("continue")) return stmt_at(at, ContinueStmt{jump_label()});
    if (take_word("fallthrough")) return stmt_at(at, FallthroughStmt{});
    return stmt_at(at, ExprStmt{expression()});
}

// ---- declarations

namespace {

constexpr std::array<std::string_view, 15> kDeclares = {"import", "let", "var", "func", "init", "deinit", "class", "struct", "enum", "protocol", "extension", "typealias", "associatedtype", "subscript", "case"};
// (`open`, `final` and the like are names too: they are modifiers where a declaration follows)
constexpr std::array<std::string_view, 24> kModifiers = {"static", "override", "mutating", "nonmutating", "private", "fileprivate", "internal", "public", "package", "open", "final", "convenience", "required",
                                                         "lazy", "weak", "unowned", "indirect", "dynamic", "optional", "prefix", "postfix", "infix", "nonisolated", "isolated"};

}  // namespace

bool Parser::declaration_starts() const {
    std::size_t n = 0;
    for (;; ++n) {
        const Token& t = ahead(n);
        if (is_mark(t, "@")) {
            if (is_word(ahead(n + 1), "unknown")) return false;
            return true;
        }
        if (t.kind != TokenKind::Word || t.quoted) return false;
        if (std::ranges::find(kDeclares, t.text) != kDeclares.end()) {
            if (t.text == "init") return is_mark(ahead(n + 1), "(") || is_operator(ahead(n + 1), "?") || is_operator(ahead(n + 1), "!") || is_operator(ahead(n + 1), "<");
            return true;
        }
        if (t.text == "actor" && ahead(n + 1).kind == TokenKind::Word && !ahead(n + 1).on_new_line) return true;
        if (t.text == "operator" || t.text == "precedencegroup") return true;
        if (std::ranges::find(kModifiers, t.text) == kModifiers.end()) return false;
        if (is_mark(ahead(n + 1), "(") && ahead(n + 2).kind == TokenKind::Word && is_mark(ahead(n + 3), ")")) n += 3;   // `private(set)`
    }
}
std::vector<std::string> Parser::modifiers() {
    std::vector<std::string> out;
    for (;;) {
        if (take_mark("@")) {
            std::string text = "@" + any_name("the attribute's name");
            if (text[1] >= 'A' && text[1] <= 'Z' && text != "@MainActor" && text != "@Sendable") {   // a property's wrapper
                wrapper_ = CallExpr{expr_at(now().at, NameExpr{text.substr(1), {}}), {}, 0};
                if (mark("(") && now().touches_left) wrapper_->args = arguments(")");
                continue;
            }
            if (mark("(") && now().touches_left) text += arguments_as_text();
            out.push_back(std::move(text));
            continue;
        }
        if (now().kind != TokenKind::Word || now().quoted || std::ranges::find(kModifiers, now().text) == kModifiers.end()) {
            // `class func`: a method a subclass may override
            if (word("class") && (is_word(ahead(), "func") || is_word(ahead(), "var") || is_word(ahead(), "let") || is_word(ahead(), "override") || is_word(ahead(), "subscript"))) {
                out.emplace_back("class");
                take();
                continue;
            }
            return out;
        }
        std::string text = now().text;
        take();
        if (mark("(")) {
            take();
            text += "(" + any_name("what the modifier is for") + ")";
            want_mark(")");
        }
        out.push_back(std::move(text));
    }
}
const Decl* Parser::declaration() {
    const Deeper deeper(*this);
    const Closures inside(*this, true);
    wrapper_.reset();
    Decl d{now().at, modifiers(), {}};
    if (wrapper_ && !word("var")) fail("the wrapper '" + std::get<NameExpr>(wrapper_->callee->form).name + "' is for a type's 'var'");
    const Token t = now();
    if (t.kind != TokenKind::Word) fail("a declaration expected, not " + shown());
    const std::string& w = t.text;
    if (w == "let" || w == "var") d.form = variables();
    else if (w == "func" || w == "init" || w == "deinit" || w == "subscript") {
        take();
        d.form = function(w);
    } else if (w == "import") {
        take();
        ImportDecl i;
        if (keyword(now())) take();   // (`import struct Foundation.Data`)
        i.module = any_name("a module's name");
        while (take_mark(".")) i.module += "." + any_name("a module's name");
        d.form = std::move(i);
    } else if (w == "case") d.form = enum_cases();
    else if (w == "typealias" || w == "associatedtype") {
        take();
        d.form = alias(w == "associatedtype");
    } else if (w == "class" || w == "struct" || w == "enum" || w == "protocol" || w == "extension" || w == "actor") {
        take();
        const Inside type(code_, 0);
        d.form = type_declaration(w == "class" ? TypeKind::Class : w == "struct" ? TypeKind::Struct : w == "enum" ? TypeKind::Enum : w == "protocol" ? TypeKind::Protocol
                                                                                                                 : w == "extension" ? TypeKind::Extension
                                                                                                                                    : TypeKind::Actor);
    } else if (w == "operator") {   // (what it says is known already: operators.hpp)
        take();
        if (now().kind != TokenKind::Operator) fail("an operator expected, not " + shown());
        d.form = OperatorDecl{now().text};
        take();
        if (take_mark(":")) (void)any_name("a precedence's name");
    } else if (w == "precedencegroup") {
        take();
        d.form = OperatorDecl{any_name("a precedence's name")};
        want_mark("{");
        while (!take_mark("}")) {
            if (now().kind == TokenKind::End) fail("a '{' is not closed");
            take();
        }
    }
    else fail("a declaration expected, not " + shown());
    const Decl* made = arena_.make<Decl>(std::move(d));
    if (code_ > 0 && std::holds_alternative<TypeDecl>(made->form)) local_types_.push_back(made);
    return made;
}

// whether the `{` here holds accessors by name; otherwise it is the body of a read-only property
bool Parser::accessors_start() const {
    std::size_t n = 1;
    while (is_mark(ahead(n), "@")) n += 2;
    if (is_word(ahead(n), "mutating") || is_word(ahead(n), "nonmutating") || is_word(ahead(n), "private")) ++n;
    const Token& t = ahead(n);
    if (!(is_word(t, "get") || is_word(t, "set") || is_word(t, "willSet") || is_word(t, "didSet") || is_word(t, "unsafeAddress"))) return false;
    const Token& u = ahead(n + 1);
    return is_mark(u, "{") || is_mark(u, "}") || is_mark(u, "(") || is_word(u, "set") || is_word(u, "get") || is_word(u, "throws") || is_word(u, "async");
}
std::vector<Accessor> Parser::accessors() {
    std::vector<Accessor> out;
    if (!accessors_start()) {
        out.push_back({"get", std::nullopt, block()});
        return out;
    }
    take();
    while (!take_mark("}")) {
        (void)modifiers();
        Accessor a{any_name("get or set"), std::nullopt, std::nullopt};
        if (a.kind != "get" && a.kind != "set" && a.kind != "willSet" && a.kind != "didSet" && a.kind != "unsafeAddress") fail("get, set, willSet or didSet expected, not '" + a.kind + "'");
        if (take_mark("(")) {
            a.param = name("a parameter");
            want_mark(")");
        }
        bool async = false, throws = false;
        effects(async, throws);
        if (mark("{")) a.body = block();
        out.push_back(std::move(a));
        while (take_mark(";")) {}
    }
    return out;
}
VariableDecl Parser::variables() {
    VariableDecl v;
    v.constant = word("let");
    const Binding binding = v.constant ? Binding::Let : Binding::Var;
    take();
    do {
        VariableBinding b;
        b.pattern = pattern_core(binding);
        if (std::holds_alternative<ValuePattern>(b.pattern->form)) fail("a variable's name expected");
        if (take_mark(":")) b.type = type();
        if (take_mark("=")) b.initial = expression();
        if (mark("{") && (b.type != nullptr || b.initial != nullptr) && !now().on_new_line) b.accessors = accessors();
        v.bindings.push_back(std::move(b));
    } while (take_mark(","));
    for (std::size_t i = v.bindings.size(); i-- > 1;)   // `var x, y: Double`: both
        if (VariableBinding& b = v.bindings[i - 1]; b.type == nullptr && b.initial == nullptr && v.bindings[i].initial == nullptr) b.type = v.bindings[i].type;
    return v;
}
void Parser::generic_params(Generics& g) {
    if (!take_less()) return;
    do {
        GenericParam p{name("a type parameter"), nullptr};
        if (take_mark(":")) p.bound = type();
        g.params.push_back(std::move(p));
    } while (take_mark(","));
    if (!take_greater()) fail("'>' expected, not " + shown());
}
void Parser::requirements(Generics& g) {
    if (!take_word("where")) return;
    do {
        Requirement r{type(), nullptr, false};
        if (oper("==")) {
            take();
            r.same = true;
        } else want_mark(":");
        r.right = type();
        g.where.push_back(r);
    } while (take_mark(","));
}
void Parser::effects(bool& async, bool& throws) {
    for (;;) {
        if (take_word("async")) async = true;
        else if (take_word("throws") || take_word("rethrows")) {
            throws = true;
            if (mark("(")) {   // `throws(E)`
                take();
                (void)type();
                want_mark(")");
            }
        } else return;
    }
}
// `(label name: T = v, ...)`; an enumeration's values need no names
std::vector<Param> Parser::params(bool labels_optional) {
    std::vector<Param> out;
    want_mark("(");
    while (!mark(")")) {
        Param p;
        while (mark("@")) (void)modifiers();
        const bool one = now().kind == TokenKind::Word && is_mark(ahead(), ":");
        const bool two = now().kind == TokenKind::Word && ahead().kind == TokenKind::Word && is_mark(ahead(2), ":");
        if (one || two) {
            p.label = any_name("a parameter");
            p.name = two ? any_name("a parameter") : p.label;
            take();
        } else if (!labels_optional) fail("a parameter's name and ':' expected, not " + shown());
        p.type = type();
        if (oper("...")) {
            take();
            p.variadic = true;
        }
        if (take_mark("=")) p.initial = expression();
        out.push_back(std::move(p));
        if (!take_mark(",")) break;
    }
    want_mark(")");
    return out;
}
FunctionDecl Parser::function(std::string_view word_) {
    FunctionDecl f;
    if (word_ == "deinit") {
        f.kind = FunctionKind::Deinitializer;
        f.body = block();
        return f;
    }
    if (word_ == "func") {
        if (now().kind == TokenKind::Operator) {   // `static func == (a: T, b: T)`
            f.name = now().text;
            if (f.name.size() > 1 && f.name.ends_with('<') && !now().touches_right) fail("an operator's name expected");
            take();
        } else f.name = name("a function's name");
    } else if (word_ == "init") {
        f.kind = FunctionKind::Initializer;
        if (oper("?") || oper("!")) {
            f.kind = FunctionKind::FailableInitializer;
            take();
        }
    } else f.kind = FunctionKind::Subscript;
    generic_params(f.generics);
    f.params = params(false);
    f.rethrows = word("rethrows");
    effects(f.async, f.throws);
    if (take_mark("->")) f.result = type();
    requirements(f.generics);
    if (mark("{")) {
        if (f.kind == FunctionKind::Subscript) f.accessors = accessors();
        else f.body = block();
    }
    return f;
}
TypeDecl Parser::type_declaration(TypeKind kind) {
    TypeDecl d;
    d.kind = kind;
    const Position at = now().at;
    if (kind == TypeKind::Extension) d.name = type();
    else d.name = type_at(at, NamedType{nullptr, name("a type's name"), {}});
    generic_params(d.generics);
    if (take_mark(":")) {
        do d.inherits.push_back(word("class") ? (take(), type_at(at, NamedType{nullptr, "AnyObject", {}})) : type());
        while (take_mark(","));
    }
    requirements(d.generics);
    want_mark("{");
    while (!mark("}")) {
        if (now().kind == TokenKind::End) fail("a type's '{' is not closed");
        if (!declaration_starts()) fail("a member expected, not " + shown());
        const Decl* m = declaration();
        if (wrapper_) wrapped(*m, d.members);
        else d.members.push_back(m);
        end_of_statement();
    }
    take();
    return d;
}
// `@Clamped(0, 10) var level = 5` is `var _level = Clamped(wrappedValue: 5, 0, 10)` and a `level` that reads and writes its `wrappedValue`.
void Parser::wrapped(const Decl& d, std::vector<const Decl*>& out) {
    CallExpr make = std::move(*wrapper_);
    wrapper_.reset();
    const auto& v = std::get<VariableDecl>(d.form);
    const auto* name = v.bindings.size() == 1 ? std::get_if<BindPattern>(&v.bindings[0].pattern->form) : nullptr;
    if (name == nullptr || !v.bindings[0].accessors.empty()) syntax_error(file_, d.at, "a wrapper is for one plain 'var'");
    const VariableBinding& b = v.bindings[0];
    if (b.initial != nullptr) make.args.insert(make.args.begin(), Argument{"wrappedValue", b.type != nullptr ? expr_at(d.at, CastExpr{CastKind::As, b.initial, b.type}) : b.initial});
    const std::string held = "_" + name->name;
    VariableDecl store;
    store.bindings.push_back({pattern_at(d.at, BindPattern{held, true}), nullptr, expr_at(d.at, std::move(make)), {}});
    std::vector<std::string> modifiers_{"private"};
    for (const std::string& m : d.modifiers)
        if (m == "static") modifiers_.push_back(m);
    out.push_back(arena_.make<Decl>(Decl{d.at, modifiers_, std::move(store)}));
    const Expr* value = expr_at(d.at, MemberExpr{expr_at(d.at, NameExpr{held, {}}), "wrappedValue", {}});
    VariableBinding seen{b.pattern, b.type, b.initial, {}};
    seen.accessors.push_back({"get", std::nullopt, Body{stmt_at(d.at, ReturnStmt{value})}});
    seen.accessors.push_back({"set", std::nullopt, Body{stmt_at(d.at, ExprStmt{expr_at(d.at, AssignExpr{"=", value, expr_at(d.at, NameExpr{"newValue", {}})})})}});
    VariableDecl shown_;
    shown_.bindings.push_back(std::move(seen));
    out.push_back(arena_.make<Decl>(Decl{d.at, d.modifiers, std::move(shown_)}));
}
EnumCaseDecl Parser::enum_cases() {
    EnumCaseDecl d;
    take();
    do {
        EnumElement e;
        e.name = name("a case's name");
        if (mark("(")) e.values = params(true);
        if (take_mark("=")) e.raw = expression();
        d.elements.push_back(std::move(e));
    } while (take_mark(","));
    return d;
}
AliasDecl Parser::alias(bool associated) {
    AliasDecl a;
    a.associated = associated;
    a.name = name("a type's name");
    generic_params(a.generics);
    if (associated && take_mark(":")) a.bound = type();
    if (take_mark("=")) a.type = type();
    else if (!associated) fail("'=' expected, not " + shown());
    requirements(a.generics);
    return a;
}

}  // namespace cb::translate::frontends::swift
