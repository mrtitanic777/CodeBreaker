// translate/frontends/swift/parser_internal.hpp -- the parser's class; its parts are parser.cpp (tokens, types, expressions) and parser_stmt.cpp (patterns, statements, declarations).
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/arena.hpp"
#include "operators.hpp"
#include "translate/frontends/swift/lexer.hpp"
#include "translate/frontends/swift/syntax.hpp"

namespace cb::translate::frontends::swift {

class Parser {
public:
    Parser(Arena& arena, std::vector<Token> list, std::string_view file, std::shared_ptr<const Operators> operators = nullptr)
        : arena_(arena), list_(std::move(list)), file_(file), operators_(operators != nullptr ? std::move(operators) : std::make_shared<const Operators>(list_)) {}

    Body file();
    const Expr* whole_expression();   // of an interpolation: all its tokens
    const std::vector<const Decl*>& local_types() const { return local_types_; }

private:
    Arena& arena_;
    std::vector<Token> list_;
    std::string_view file_;
    std::shared_ptr<const Operators> operators_;
    std::vector<const Decl*> local_types_;   // the types declared inside functions
    std::optional<CallExpr> wrapper_;        // `@Clamped(0, 10)` before the declaration just read
    int code_ = 0;                           // how many bodies of functions this is in, the type around it left out
    std::size_t i_ = 0;
    bool closures_ = true;     // whether a `{` after an expression is a closure (not in `if x {`)
    std::vector<std::pair<std::size_t, Token>> cuts_;   // the tokens `take_greater` cut, as they were
    int depth_ = 0;            // how deep the forms nest: a file made to use up the stack is refused

    // ---- tokens
    const Token& now() const { return list_[i_]; }
    const Token& ahead(std::size_t n = 1) const { return list_[std::min(i_ + n, list_.size() - 1)]; }
    void take() {
        if (i_ + 1 < list_.size()) ++i_;
    }
    [[noreturn]] void fail(const std::string& message) const { syntax_error(file_, now().at, message); }
    static bool is_mark(const Token& t, std::string_view text) { return t.kind == TokenKind::Mark && t.text == text; }
    static bool is_word(const Token& t, std::string_view text) { return t.kind == TokenKind::Word && !t.quoted && t.text == text; }
    static bool is_operator(const Token& t, std::string_view text) { return t.kind == TokenKind::Operator && t.text == text; }
    bool mark(std::string_view text) const { return is_mark(now(), text); }
    bool word(std::string_view text) const { return is_word(now(), text); }
    bool oper(std::string_view text) const { return is_operator(now(), text); }
    bool take_mark(std::string_view text);
    bool take_word(std::string_view text);
    void want_mark(std::string_view text);
    void want_word(std::string_view text);
    std::string name(const char* what);                 // a name that is not a keyword
    std::string any_name(const char* what);             // a label or member, which may be spelled as a keyword
    static bool keyword(const Token& t);
    bool at_name() const { return now().kind == TokenKind::Word && !keyword(now()); }
    std::string shown() const;                          // the token as a message names it

    class Deeper {
    public:
        explicit Deeper(Parser& p) : p_(p) {
            if (++p_.depth_ > 400) p_.fail("the program nests too deeply");
        }
        ~Deeper() { --p_.depth_; }
        Deeper(const Deeper&) = delete;
        Deeper& operator=(const Deeper&) = delete;

    private:
        Parser& p_;
    };
    class Closures {   // sets whether closures may follow, until it goes
    public:
        Closures(Parser& p, bool allowed) : p_(p), before_(std::exchange(p.closures_, allowed)) {}
        ~Closures() { p_.closures_ = before_; }
        Closures(const Closures&) = delete;
        Closures& operator=(const Closures&) = delete;

    private:
        Parser& p_;
        bool before_;
    };

    // Tries `read`; where it fails, or gives nothing, the parser stands where it stood.
    template <class F> auto attempt(F&& read) -> decltype(read());   // (parser.cpp, its only user)

    template <class Form> const Expr* expr_at(Position at, Form form) { return arena_.make<Expr>(Expr{at, std::move(form)}); }
    template <class Form> const Type* type_at(Position at, Form form) { return arena_.make<Type>(Type{at, std::move(form)}); }
    template <class Form> const Pattern* pattern_at(Position at, Form form) { return arena_.make<Pattern>(Pattern{at, std::move(form)}); }
    template <class Form> const Stmt* stmt_at(Position at, Form form) { return arena_.make<Stmt>(Stmt{at, std::nullopt, std::move(form)}); }

    // ---- types
    const Type* type();
    const Type* type_primary();
    const Type* type_without_composition();
    std::vector<TupleTypeElement> tuple_type_elements();
    std::vector<const Type*> generic_args();
    bool take_less();
    bool take_greater();                                // the first `>` of an operator that starts with it

    // ---- expressions
    const Expr* expression();
    const Expr* operand(int least = kAssign + 1);
    const Expr* conditional();
    const Expr* prefixed();
    const Expr* postfixed(const Expr* e);
    const Expr* primary();
    const Expr* climb(const Expr* left, int least);
    const Expr* string(const Token& t);
    const Expr* closure();
    void closure_signature(ClosureExpr& c);
    const Expr* bracketed();
    const Expr* key_path();
    std::string arguments_as_text();
    struct Inside {   // sets a count until it goes
        Inside(int& count, int value) : count_(count), before_(std::exchange(count, value)) {}
        ~Inside() { count_ = before_; }
        Inside(const Inside&) = delete;
        Inside& operator=(const Inside&) = delete;
        int& count_;
        int before_;
    };
    std::vector<Argument> arguments(std::string_view close);
    std::vector<const Type*> name_generic_args();
    bool closure_follows() const;

    // ---- patterns, statements
    enum class Binding : std::uint8_t { None, Let, Var };
    const Pattern* pattern(Binding binding);
    const Pattern* pattern_core(Binding binding);
    TuplePattern tuple_pattern(Binding binding);
    std::vector<Condition> conditions();
    std::vector<CaseItem> case_items();
    void wrapped(const Decl& d, std::vector<const Decl*>& out);
    Body block();
    Body statements_to_case();
    const Stmt* statement();
    const Stmt* if_statement();
    const Stmt* switch_statement();
    const Stmt* do_statement();
    const Stmt* for_statement();
    std::optional<std::string> jump_label();
    void end_of_statement();
    bool statement_ends() const;

    // ---- declarations
    bool declaration_starts() const;
    const Decl* declaration();
    std::vector<std::string> modifiers();
    VariableDecl variables();
    FunctionDecl function(std::string_view word);
    TypeDecl type_declaration(TypeKind kind);
    EnumCaseDecl enum_cases();
    AliasDecl alias(bool associated);
    std::vector<Param> params(bool labels_optional);
    void generic_params(Generics& g);
    void requirements(Generics& g);
    void effects(bool& async, bool& throws);
    std::vector<Accessor> accessors();
    bool accessors_start() const;
};

}  // namespace cb::translate::frontends::swift
