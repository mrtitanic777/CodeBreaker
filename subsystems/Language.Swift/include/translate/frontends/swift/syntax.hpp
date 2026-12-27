// translate/frontends/swift/syntax.hpp -- the syntax tree of a Swift file: what is written, before any name or type is resolved.
//
// One struct per form, held in a variant (as the L2 is); the nodes live in the arena they were made in and point at each other with
// plain pointers. An expression in brackets keeps them (a Tuple of one element with no label), so that `to_text` shows what was written.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cb::translate::frontends::swift {

struct Position {
    std::uint32_t line = 1, column = 1;
};

struct Type;
struct Expr;
struct Pattern;
struct Stmt;
struct Decl;

// ---- types

struct NamedType {   // `Int`, `Array<Int>`, `Outer.Inner`
    const Type* outer = nullptr;
    std::string name;
    std::vector<const Type*> args;
};
struct OptionalType {   // `T?`, and `T!`, which unwraps itself where it is used
    const Type* of = nullptr;
    bool implicit = false;
};
struct ArrayTypeForm { const Type* element = nullptr; };                          // `[T]`
struct DictionaryType { const Type *key = nullptr, *value = nullptr; };           // `[K: V]`
struct TupleTypeElement {
    std::optional<std::string> label;
    const Type* type = nullptr;
};
struct TupleTypeForm { std::vector<TupleTypeElement> elements; };                 // `(A, b: B)`; empty: `()`, which is Void
struct FunctionType {   // `(A, B) throws -> C`
    std::vector<TupleTypeElement> params;
    const Type* result = nullptr;
    bool throws = false, async = false;
};
struct CompositionType { std::vector<const Type*> parts; };                       // `A & B`
struct QualifiedType {   // `inout T`, `some T`, `any T`, `@escaping T`
    std::string word;
    const Type* of = nullptr;
};
struct Type {
    Position at;
    std::variant<NamedType, OptionalType, ArrayTypeForm, DictionaryType, TupleTypeForm, FunctionType, CompositionType, QualifiedType> form;
};

// ---- expressions

struct IntegerLiteral { std::uint64_t value = 0; };
struct FloatLiteral { double value = 0; };
struct BooleanLiteral { bool value = false; };
struct NilLiteral {};
struct StringLiteral { std::vector<std::variant<std::string, const Expr*>> parts; };   // text (UTF-8) and the `\(...)` between it
struct NameExpr {   // a variable, function or type; `self`, `super`, `$0`
    std::string name;
    std::vector<const Type*> args;
};
struct ImplicitMember { std::string name; };                                      // `.minus`
struct MemberExpr {   // `x.name`, `x.0`
    const Expr* object = nullptr;
    std::string name;
    std::vector<const Type*> args;
};
struct Argument {
    std::optional<std::string> label;
    const Expr* value = nullptr;
};
struct CallExpr {   // a closure written after the brackets is one of the arguments, the last `trailing` of them
    const Expr* callee = nullptr;
    std::vector<Argument> args;
    std::uint32_t trailing = 0;
};
struct SubscriptExpr {
    const Expr* object = nullptr;
    std::vector<Argument> args;
};
struct ForceUnwrap { const Expr* of = nullptr; };                                 // `x!`
struct OptionalChain { const Expr* of = nullptr; };                               // `x?`
struct PrefixExpr {
    std::string op;
    const Expr* of = nullptr;
};
struct PostfixExpr {
    std::string op;
    const Expr* of = nullptr;
};
struct InOutExpr { const Expr* of = nullptr; };                                   // `&x`
struct BinaryExpr {
    std::string op;
    const Expr *left = nullptr, *right = nullptr;
};
struct AssignExpr {   // `x = y`, and `x += y` with its operator
    std::string op;
    const Expr *target = nullptr, *value = nullptr;
};
struct TernaryExpr { const Expr *condition = nullptr, *then = nullptr, *otherwise = nullptr; };
enum class CastKind : std::uint8_t { Is, As, Try, Force };                        // `is`, `as`, `as?`, `as!`
struct CastExpr {
    CastKind kind = CastKind::As;
    const Expr* of = nullptr;
    const Type* to = nullptr;
};
enum class TryKind : std::uint8_t { Plain, Optional, Force };                     // `try`, `try?`, `try!`
struct TryExpr {
    TryKind kind = TryKind::Plain;
    const Expr* of = nullptr;
};
struct AwaitExpr { const Expr* of = nullptr; };
struct ClosureParam {
    std::string name;
    const Type* type = nullptr;
};
struct Capture {
    std::string ownership, name;   // "weak", "unowned" or ""
    const Expr* value = nullptr;
};
struct ClosureExpr {
    std::vector<Capture> captures;
    std::vector<ClosureParam> params;
    const Type* result = nullptr;
    bool has_signature = false;    // written with `in`; without it the parameters are `$0`, `$1` ...
    std::vector<const Stmt*> body;
};
struct ArrayLiteral { std::vector<const Expr*> elements; };
struct DictionaryLiteral { std::vector<std::pair<const Expr*, const Expr*>> entries; };
struct TupleExpr { std::vector<Argument> elements; };
struct BranchExpr { const Stmt* of = nullptr; };                                  // an `if` or a `switch` that gives a value
struct Expr {
    Position at;
    std::variant<IntegerLiteral, FloatLiteral, BooleanLiteral, NilLiteral, StringLiteral, NameExpr, ImplicitMember, MemberExpr, CallExpr, SubscriptExpr, ForceUnwrap,
                 OptionalChain, PrefixExpr, PostfixExpr, InOutExpr, BinaryExpr, AssignExpr, TernaryExpr, CastExpr, TryExpr, AwaitExpr, ClosureExpr, ArrayLiteral,
                 DictionaryLiteral, TupleExpr, BranchExpr>
        form;
};

// ---- patterns

struct AnyPattern {};                                                             // `_`
struct BindPattern {   // a name given to what is there: `x` after `let` or `var`
    std::string name;
    bool variable = false;
};
struct TuplePattern { std::vector<std::pair<std::optional<std::string>, const Pattern*>> elements; };
struct CasePattern {   // `.some(p)`, `Shape.circle(p)`
    const Type* of = nullptr;
    std::string name;
    std::optional<TuplePattern> values;
};
struct OptionalPattern { const Pattern* of = nullptr; };                          // `p?`
struct IsPattern { const Type* type = nullptr; };                                 // `is T`
struct AsPattern {                                                                // `p as T`
    const Pattern* of = nullptr;
    const Type* type = nullptr;
};
struct ValuePattern { const Expr* value = nullptr; };                             // equal to, or in the range of, an expression
struct Pattern {
    Position at;
    std::variant<AnyPattern, BindPattern, TuplePattern, CasePattern, OptionalPattern, IsPattern, AsPattern, ValuePattern> form;
};

// ---- statements

using Body = std::vector<const Stmt*>;

struct Condition {   // an expression; or `let p = value` and `case p = value` (a `let x` alone takes the variable x)
    const Expr* value = nullptr;
    const Pattern* pattern = nullptr;
    const Type* type = nullptr;
    bool unwraps = false;          // `let`, `var`: the value must not be nil
};
struct ExprStmt { const Expr* value = nullptr; };
struct DeclStmt { const Decl* decl = nullptr; };
struct IfStmt {
    std::vector<Condition> conditions;
    Body then;
    std::optional<Body> otherwise;   // `else if`: one If
};
struct GuardStmt {
    std::vector<Condition> conditions;
    Body otherwise;
};
struct WhileStmt {
    std::vector<Condition> conditions;
    Body body;
};
struct RepeatStmt {
    Body body;
    const Expr* condition = nullptr;
};
struct ForStmt {
    const Pattern* pattern = nullptr;
    const Type* type = nullptr;
    const Expr* sequence = nullptr;
    const Expr* where = nullptr;
    Body body;
};
struct CaseItem {
    const Pattern* pattern = nullptr;
    const Expr* where = nullptr;
};
struct SwitchCase {
    std::vector<CaseItem> items;     // empty: `default`
    bool is_default = false;
    Body body;
};
struct SwitchStmt {
    const Expr* subject = nullptr;
    std::vector<SwitchCase> cases;
};
struct CatchClause {
    std::vector<CaseItem> items;     // empty: every error
    Body body;
};
struct DoStmt {
    Body body;
    std::vector<CatchClause> catches;
};
struct DeferStmt { Body body; };
struct ReturnStmt { const Expr* value = nullptr; };
struct ThrowStmt { const Expr* value = nullptr; };
struct BreakStmt { std::optional<std::string> label; };
struct ContinueStmt { std::optional<std::string> label; };
struct FallthroughStmt {};
struct Stmt {
    Position at;
    std::optional<std::string> label;
    std::variant<ExprStmt, DeclStmt, IfStmt, GuardStmt, WhileStmt, RepeatStmt, ForStmt, SwitchStmt, DoStmt, DeferStmt, ReturnStmt, ThrowStmt, BreakStmt, ContinueStmt,
                 FallthroughStmt>
        form;
};

// ---- declarations

struct GenericParam {
    std::string name;
    const Type* bound = nullptr;
};
struct Requirement {   // `where T: P`, `where T == U`
    const Type *left = nullptr, *right = nullptr;
    bool same = false;
};
struct Generics {
    std::vector<GenericParam> params;
    std::vector<Requirement> where;
};
struct Param {
    std::string label, name;         // the label "_": none is written at the call
    const Type* type = nullptr;
    const Expr* initial = nullptr;
    bool variadic = false;
};
struct Accessor {
    std::string kind;                // "get", "set", "willSet", "didSet"
    std::optional<std::string> param;
    std::optional<Body> body;        // none: a protocol's `{ get set }`
};
struct ImportDecl { std::string module; };
struct OperatorDecl { std::string text; };   // `infix operator **`, `precedencegroup Power`: read by the parser, nothing to anyone else
struct VariableBinding {
    const Pattern* pattern = nullptr;
    const Type* type = nullptr;
    const Expr* initial = nullptr;
    std::vector<Accessor> accessors;
};
struct VariableDecl {
    bool constant = false;
    std::vector<VariableBinding> bindings;
};
enum class FunctionKind : std::uint8_t { Function, Initializer, FailableInitializer, Deinitializer, Subscript };
struct FunctionDecl {
    FunctionKind kind = FunctionKind::Function;
    std::string name;
    Generics generics;
    std::vector<Param> params;
    const Type* result = nullptr;
    bool throws = false, async = false;
    bool rethrows = false;             // it throws only what a function given to it does
    std::optional<Body> body;
    std::vector<Accessor> accessors;   // a subscript's
};
enum class TypeKind : std::uint8_t { Class, Struct, Enum, Protocol, Extension, Actor };
struct TypeDecl {
    TypeKind kind = TypeKind::Class;
    const Type* name = nullptr;        // an extension's may be qualified
    Generics generics;
    std::vector<const Type*> inherits;
    std::vector<const Decl*> members;
};
struct EnumElement {
    std::string name;
    std::vector<Param> values;
    const Expr* raw = nullptr;
};
struct EnumCaseDecl { std::vector<EnumElement> elements; };
struct AliasDecl {   // `typealias A = B`, `associatedtype A: P`
    std::string name;
    Generics generics;
    bool associated = false;
    const Type *bound = nullptr, *type = nullptr;
};
struct Decl {
    Position at;
    std::vector<std::string> modifiers;   // "static", "override", "private(set)", "@discardableResult" ...
    std::variant<ImportDecl, OperatorDecl, VariableDecl, FunctionDecl, TypeDecl, EnumCaseDecl, AliasDecl> form;
};

// The tree as text, one form in brackets after its name: `(+ a (* b c))`. For tests and messages.
std::string to_text(const Type& type);
std::string to_text(const Expr& expr);
std::string to_text(const Pattern& pattern);
std::string to_text(const Stmt& stmt);
std::string to_text(const Decl& decl);

}  // namespace cb::translate::frontends::swift
