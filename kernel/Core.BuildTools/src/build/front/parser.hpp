// Reads the tokens of a translation unit into declarations and trees. C is read here; what only C++ has is asked of CppParts.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "build/front/expressions.hpp"
#include "build/front/token.hpp"
#include "build/front/tree.hpp"
#include "build/front/unit.hpp"
#include "build/front/warnings.hpp"
#include "build/front/words.hpp"

namespace cb::build::front {

class CppParts;

// What stands beside a declarator or before the type: _far, _pascal, _export, const ...
struct Modifiers {
    Qualifiers qualifiers;                      // of what follows
    Convention convention = Convention::Default;
    Attributes attributes;
    Name segment = nullptr;                     // __declspec(allocate("x"))
    bool any() const { return qualifiers.any() || convention != Convention::Default || has_attributes; }
    bool has_attributes = false;
};

// `static const int`: all that is before the first declarator.
struct Specifiers {
    Position at;
    QualifiedType type;
    Modifiers modifiers;                        // _far and _pascal written before the type hold for every declarator
    Storage storage = Storage::None;
    bool has_type = false;                      // false: `f() { }`, an int
    bool is_typedef = false;
    bool is_inline = false;
    Declaration* defined = nullptr;             // the struct, union, class or enum that is defined or named in it
    // C++
    bool is_friend = false;
    bool is_virtual = false;
    bool is_explicit = false;
    bool is_mutable = false;
};

// `*a[3]`, with the type it makes of the specifiers'.
struct Declarator {
    Position at;
    Name name = nullptr;
    QualifiedType type;
    Modifiers modifiers;                        // of the name itself: `_export f`
    // Of the outermost function type: its parameters, with their names.
    bool is_function = false;                   // the name itself is a function, with its list written here
    std::vector<ParameterDeclaration*> parameters;
    Scope* parameter_scope = nullptr;
    bool old_style = false;                     // f(a, b)
    Convention of_name = Convention::Default;   // said right before the name: a variable has it in its name
    // C++
    Scope* of = nullptr;                        // A::f: A's members
    SpecialMember special = SpecialMember::None;
    Operator op = Operator::None;
    QualifiedType converts_to;                  // operator int
    bool converts_to_written = false;           // operator char *, the * or & written here and not in a typedef
    std::vector<TemplateArgument*> template_arguments;
};

enum class DeclaratorUse : std::uint8_t {
    Named,          // a declaration: a name must be there
    Abstract,       // sizeof(int *): none may be
    Either,         // a parameter's
};

class Parser {
public:
    // `cpp` is null for C.
    Parser(Unit& unit, TokenList tokens, CppParts* cpp = nullptr);
    Parser(const Parser&) = delete;
    Parser& operator=(const Parser&) = delete;

    void parse_unit();

    // The tokens. Pragmas are seen to when the reader first comes past them; none is ever returned.
    const Token& peek(std::size_t ahead = 0) const;
    Token take();
    bool at(Mark m) const { return peek().is(m); }
    bool at(Word w) const { return word() == w; }
    Word word(std::size_t ahead = 0) const { return words_.of(peek(ahead)); }
    bool at_name(std::size_t ahead = 0) const { return peek(ahead).kind == TokenKind::Name && word(ahead) == Word::None; }
    bool accept(Mark m);
    bool accept(Word w);
    bool expect(Mark m);                                // says it and goes on where it is when it is not there
    void syntax_error();                                // C2059, C2061 ... at the token that is next
    void skip_to_end_of_declaration();                  // behind the next ; or before a }

    // Trying: mark, read, rewind.
    std::uint32_t place() const { return at_; }
    void rewind(std::uint32_t place) { at_ = place; }
    // Past a ( ... ), [ ... ] or { ... } that begins here; the tokens with both its marks.
    TokenRange skip_brackets();
    // Reads some tokens again: while it lives they are all there is (End behind them); then the reader is back where it was.
    class Replay {
    public:
        Replay(Parser& parser, TokenRange tokens);
        ~Replay();
        Replay(const Replay&) = delete;
        Replay& operator=(const Replay&) = delete;

    private:
        Parser& parser_;
        std::uint32_t at_, end_;
    };

    // Names.
    Scope* scope() const { return scope_; }
    class InScope {
    public:
        InScope(Parser& parser, Scope* scope) : parser_(parser), before_(parser.scope_) { parser.scope_ = scope; }
        ~InScope() { parser_.scope_ = before_; }
        InScope(const InScope&) = delete;
        InScope& operator=(const InScope&) = delete;

    private:
        Parser& parser_;
        Scope* before_;
    };
    Scope* new_scope(ScopeKind kind, Declaration* owner = nullptr) { return unit_.arena.make<Scope>(kind, scope_, owner); }
    Declaration* find(Name name) const;                 // from the scope outwards (in C++: CppParts::find)
    Declaration* find_tag(Name name) const;

    // Declarations.
    void parse_external_declaration();
    // A declaration inside a function, behind it the `;`.
    Statement* parse_declaration_statement();
    bool starts_type(std::size_t ahead = 0) const;      // (a type's word or a typedef's name)
    Specifiers parse_specifiers();
    Declarator parse_declarator(const Specifiers& specifiers, DeclaratorUse use);
    Modifiers parse_modifiers();
    QualifiedType parse_type_name();                    // sizeof(int *), a cast
    std::vector<ParameterDeclaration*> parse_parameters(FunctionType& type, bool& old_style);   // behind the (, with the )
    // One declarator, declared in the scope: a variable, function or typedef.
    Declaration* declare(const Specifiers& specifiers, const Declarator& declarator);
    FunctionDeclaration* declare_function(const Specifiers& specifiers, const Declarator& declarator);
    FunctionDeclaration* declare_plain_function(const Specifiers& specifiers, const Declarator& declarator);    // (as C has it)
    void parse_function_body(FunctionDeclaration* function);        // at its {
    Initializer* parse_initializer(QualifiedType& type);            // behind the =; an array without a count gets one

    // Expressions. Each says what is wrong and returns an Error node, never null.
    Expression* parse_expression();                     // with commas
    Expression* parse_assignment();                     // without
    Expression* parse_conditional();
    Expression* parse_cast();                           // (T)x and what binds stronger
    std::vector<Expression*> parse_arguments();         // behind the (, with the )
    std::int64_t parse_constant();                      // an integer known here

    // Statements.
    Statement* parse_statement();
    Statement* parse_statement_alone();                 // ... that does not know yet where it ends
    Statement* parse_body();                            // of an if, a loop or a switch
    Position last_token() const;                        // where the one taken last is
    CompoundStatement* parse_compound(Scope* scope = nullptr);      // at its {; in a scope of its own, or in this

    Unit& unit() { return unit_; }
    Expressions& expressions() { return expressions_; }
    FunctionDeclaration* function() const { return function_; }     // the one whose body is read
    int packing() const { return packing_; }                        // #pragma pack
    const FunctionDeclaration::Options& options() const { return options_; }
    int numbered(int names = 1);                                    // the next number (ValueDeclaration::order), and this many are taken
    template <class T, class... Args>
    T* make(Position position, Args&&... args) {
        T* const made = unit_.arena.make<T>(std::forward<Args>(args)...);
        made->at = position;
        return made;
    }

    // Whether a variable or function of the name that is there already goes with the new type; it says when not.
    bool goes_with(const ValueDeclaration* before, QualifiedType type, Name name, Position at);
    void other_modifiers(Name name, Position at);       // C2373
    bool is_pascal(const Declarator& declarator) const;          // ... of a variable outside functions, in 16 bits

private:
    friend class Replay;
    friend class InScope;

    void next();                                        // to the next token, pragmas seen to
    void of_obsolete_word(const Token& t);
    void pragma(const Pragma& p);
    void parse_call_rules(const Pragma& p);             // #pragma aux
    AssemblyLine line_of_assembly(const std::string& text, Position at);        // ... with its names of C found
    void end_of_unit();
    void leave_out_unused_functions(std::span<ValueDeclaration* const> written);
    Expression* converted(Expression* e, QualifiedType to, Expressions::For why);       // C++'s own conversions first
    Expression* whole(Expression* e);                   // the end of a full expression
    Expression* tested(Expression* e) ;
    bool is_type_name(const Token& t) const;

    QualifiedType parse_record(ClassKey key, Position at, Specifiers& specifiers);
    void parse_members(ClassDeclaration* record);
    QualifiedType parse_enum(Position at, Specifiers& specifiers);
    void parse_declspec(Modifiers& m);
    const Based* parse_based();
    QualifiedType with(QualifiedType type, const Modifiers& m);     // the type of what they stand before
    QualifiedType with_suffixes(QualifiedType type, Declarator& d, const Modifiers& m);
    Declarator parse_direct_declarator(QualifiedType type, Modifiers m, DeclaratorUse use);
    QualifiedType parse_suffixes(QualifiedType type, Declarator& d, bool is_of_name);
    void parse_old_style_parameters(Declarator& d);
    void parse_function_definition(const Specifiers& specifiers, Declarator& declarator);
    void parse_initializer_of(VariableDeclaration* variable);
    VariableDeclaration* declare_variable(const Specifiers& specifiers, const Declarator& declarator);
    void place_in_segment(ValueDeclaration* d, Name wanted);
    QualifiedType as_parameter(QualifiedType type);     // an array or a function: a pointer
    void look_at_element(const Initializer* one) const;
    void parse_aggregate(QualifiedType& type, Initializer& into, bool has_braces);
    Initializer* parse_element(QualifiedType& type);
    bool is_text_for(QualifiedType type) const;

    Expression* parse_binary(int above);
    Expression* parse_unary();
    Expression* parse_postfix(Expression* e);
    Expression* parse_primary();
    bool at_type_in_parentheses() const;
    bool is_type_behind(std::size_t ahead) const;       // ... and it makes no object: int(5)

    Statement* parse_label_or_case();
    Statement* labelled();
    Statement* parse_assembly();
    LabelDeclaration* label_of_assembly(const Token& name);
    FieldDeclaration* member_of_assembly(const QualifiedType& record, const Token& name);
    Statement* parse_structured_exception();
    Expression* parse_test(bool jumps_when = false);    // ( expression ); it jumps when it is so, or when not

    struct Placed {                                     // #pragma alloc_text
        Name function, segment;
    };

    Unit& unit_;
    TokenList tokens_;
    CppParts* cpp_;
    Words words_;
    Expressions expressions_;
    Scope* scope_;
    std::uint32_t at_ = 0;
    std::uint32_t end_ = 0;                             // End is returned from here on
    std::uint32_t furthest_ = 0;                        // the pragmas before it have been seen to
    Token end_token_;

    FunctionDeclaration* function_ = nullptr;
    std::vector<SwitchStatement*> switches_;
    int loops_ = 0;                                     // how many `continue` may mean
    int breaks_ = 0;                                    // ... and `break`
    int tries_ = 0;                                     // __leave
    int blocks_ = 0;                                    // begun in this function (VariableDeclaration::block)
    std::unordered_map<Name, LabelDeclaration*> labels_;
    std::vector<const VariableDeclaration*> variables_; // the function's own, in the order of the source
    Warnings::Returns returns_;
    const VariableDeclaration* given_ = nullptr;        // the variable whose first value is read
    std::vector<const ClassDeclaration*> records_;      // all that were read
    // Microsoft's compiler numbers names, tags, texts and its own labels as it meets them, and its code goes by these numbers.
    int next_number_ = 105;                             // (what cl defines came before)
    bool had_function_ = false;
    std::uint32_t behind_case_ = 0;                     // where the reader was behind the last `case x:`
    std::set<std::string, std::less<>> texts_;          // the ones that have a number

    int packing_;
    std::vector<std::pair<Name, int>> packings_;        // #pragma pack(push)
    FunctionDeclaration::Options options_;              // as they hold now
    void name_segment(Position at, Name name, NamedSegment::Kind kind, Name class_name);
    Name code_segment_ = nullptr, data_segment_ = nullptr, constant_segment_ = nullptr, zero_segment_ = nullptr;
    std::vector<Placed> placed_;
    std::unordered_map<Name, bool> intrinsics_;         // #pragma intrinsic, function
};

// What only C++ has. The parser asks at these places; an answer of null, false or an empty type means: this is C's, go on.
class CppParts {
public:
    virtual ~CppParts() = default;

    // template, namespace, using, extern "C": all of it.
    virtual bool external_declaration(Parser& p) = 0;
    // `static union { ... };` at its ;: the variable whose members are names here; null: it is none.
    virtual VariableDeclaration* nameless_union(Parser& p, const Specifiers& specifiers) = 0;
    // Behind struct, union or class: the name and what follows it, up to the last }.
    virtual QualifiedType record(Parser& p, ClassKey key, Position at, Specifiers& specifiers) = 0;
    // A type that begins with a name: A::B, List<int>, T, typename T::x. It takes nothing when it is none.
    virtual QualifiedType named_type(Parser& p) = 0;
    // Whether one begins there, at a word that is no key word.
    virtual bool starts_type(const Parser& p, std::size_t ahead) const = 0;
    // Whether the ( there, behind a type's key word, holds what an object is made of: int(5), and not int(*)(void).
    virtual bool makes_object(const Parser& /*p*/, std::size_t /*ahead*/) const { return false; }
    // A::* in a declarator, taken: A; null: there is none.
    virtual const Type* member_pointer_of(Parser& p) = 0;
    // The name in a declarator, when it is more than one: A::f, operator +, ~A, f<int>. It fills `of`, `special` and so on.
    virtual bool declarator_name(Parser& p, Declarator& d) = 0;
    // Behind a parameter list: const, throw(...).
    virtual void function_suffix(Parser& p, FunctionType& type) = 0;
    virtual Declaration* find(const Parser& p, Name name) = 0;
    virtual Declaration* find_tag(const Parser& p, Name name) = 0;      // for struct X and enum X
    virtual Scope* scope_of_tag(Parser& p) = 0;                         // reads the A:: of enum A::X; null: there is none
    // A name that is there already (overloads); null: it may not be.
    virtual FunctionDeclaration* declare_function(Parser& p, const Specifiers& specifiers, const Declarator& declarator) = 0;
    // int A::x; null: C's
    virtual VariableDeclaration* declare_variable(Parser& p, const Specifiers& specifiers, const Declarator& declarator) = 0;
    // : a(1), b(2) before a constructor's body, and what goes before and behind any body.
    virtual void before_body(Parser& p, FunctionDeclaration* function) = 0;
    // T x(1, 2); and T x; and T x = y; with a class or a reference. At the ( or = or behind the declarator.
    virtual bool initialize(Parser& p, VariableDeclaration* variable) = 0;
    // The first value of an element or a member that is a class: A a[2] = { A(1), 2 };
    virtual Initializer* element(Parser& p, QualifiedType type) = 0;
    // What makes each element a list leaves out; null: they are 0.
    virtual Initializer* left_out(Parser& p, QualifiedType type) = 0;

    // Whether a statement is a declaration, where both could be.
    virtual bool is_declaration(Parser& p) = 0;
    virtual Statement* statement(Parser& p) = 0;                        // try

    virtual Expression* primary(Parser& p) = 0;                         // this, new, ::x, throw, static_cast ..., a name that is overloaded or qualified
    virtual Expression* member(Parser& p, Expression* object, bool through_pointer) = 0;        // behind . or ->
    virtual Expression* member_of_pointer(Parser& p, Expression* object, Expression* pointer, bool through_pointer, Position at) = 0;     // a.*p, a->*p
    virtual Expression* call(Parser& p, Expression* function, std::vector<Expression*>& arguments, Position at) = 0;
    virtual Expression* index(Parser& p, Expression* object, Expression* index, Position at) = 0;
    virtual Expression* unary(Parser& p, UnaryOperator op, Expression* operand, Position at) = 0;
    virtual Expression* binary(Parser& p, BinaryOperator op, Expression* left, Expression* right, Position at) = 0;
    virtual Expression* assign(Parser& p, std::optional<BinaryOperator> op, Expression* to, Expression* value, Position at) = 0;
    virtual Expression* conditional(Parser& p, Expression* test, Expression* then, Expression* otherwise, Position at) = 0;
    virtual Expression* cast(Parser& p, QualifiedType to, Expression* e, Position at) = 0;
    virtual Expression* convert(Parser& p, Expression* e, QualifiedType to, Expressions::For why) = 0;
    // What if, while, for and switch look at: an object makes itself a number.
    virtual Expression* test(Parser& p, Expression* e) = 0;
    virtual Expression* switched(Parser& p, Expression* e) = 0;     // what a switch chooses by
    // An expression is whole: its temporaries end here.
    virtual Expression* full(Parser& p, Expression* e) = 0;

    virtual void end_of_unit(Parser& p) = 0;
    // The functions of classes that are inline and that nobody names.
    virtual std::vector<const FunctionDeclaration*> unused_members() const = 0;
};

}  // namespace cb::build::front
