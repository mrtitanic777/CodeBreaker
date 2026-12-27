// translate/frontends/swift/typed.hpp -- a Swift program with every name resolved and every expression typed: what sema.hpp makes of
// the syntax tree and lower.hpp turns into L2.
//
// Generic code is held once for each set of types it is used with (a `Function` is an instance), so no type here has a variable in it,
// except while a call's types are being worked out. A type is one object however often it is written: types are compared by address.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "translate/frontends/swift/syntax.hpp"

namespace cb::translate::frontends::swift::typed {

struct Nominal;
struct Function;
struct Expr;
struct Stmt;

// ---- types

enum class TypeForm : std::uint8_t {
    Nominal,       // a struct, class or enum with its type arguments
    Tuple,         // `()` is Void
    Function,
    Existential,   // `any P & Q`; of no protocol: `Any`
    Metatype,      // `T.Type`
    Variable,      // a generic parameter of the call being worked out
    Dependent,     // `T.Element` of such a parameter
};
struct Ty {
    TypeForm form = TypeForm::Tuple;
    const Nominal* nominal = nullptr;          // Nominal
    std::vector<const Ty*> args;               // Nominal: its arguments; Tuple: elements; Function: parameters; Metatype, Dependent: [0]
    std::vector<std::string> labels;           // Tuple
    std::vector<bool> inout;                   // Function: a parameter for each
    const Ty* result = nullptr;                // Function
    bool throws = false;
    std::vector<const Nominal*> protocols;     // Existential, in name order
    std::string name;                          // Variable, Dependent
    std::uint32_t id = 0;                      // its place in the order of making: a stable order for what is written
};
using Type = const Ty*;

// What a type of the prelude is made of, where that is not Swift: `@_prim("i64") struct Int`.
enum class Prim : std::uint8_t { None, Bool, I8, I16, I32, I64, U8, U16, U32, U64, F32, F64, String, Character, Buffer, Pointer, Never };
bool is_integer(Prim p);
bool is_signed(Prim p);
bool is_float(Prim p);
unsigned bits_of(Prim p);

enum class MemberKind : std::uint8_t { Variable, Function, Initializer, Subscript, Case, Type, Alias, Deinitializer };
struct Member {
    MemberKind kind = MemberKind::Variable;
    std::string name;
    const Decl* decl = nullptr;
    const VariableBinding* binding = nullptr;  // Variable
    const EnumElement* element = nullptr;      // Case
    std::uint32_t index = 0;                   // Case: its place among the cases
    bool is_static = false, constant = false, stored = false, mutating = false;
    Nominal* owner = nullptr;                  // the type or the protocol it is declared in or in an extension of
    const TypeDecl* extension = nullptr;       // the extension it is written in, if any
    Nominal* type = nullptr;                   // Type
};
struct Nominal {
    std::string name;                          // as written; `path` with the types around it
    std::string path;
    TypeKind kind = TypeKind::Struct;
    const TypeDecl* decl = nullptr;
    const Nominal* outer = nullptr;
    Prim prim = Prim::None;
    std::vector<GenericParam> params;          // its own; those of `outer` come first in a type's arguments
    std::vector<std::string> param_names;      // all of them, those of `outer` first
    struct Inherit {
        const swift::Type* type = nullptr;
        const TypeDecl* extension = nullptr;
    };
    std::vector<Inherit> inherits;
    std::vector<Member> members;               // in order, the extensions' after its own
    std::multimap<std::string, std::size_t, std::less<>> by_name;
    std::uint32_t cases = 0;
    bool of_prelude = false;
    std::uint32_t id = 0;
};

// ---- what a name stands for

struct Scope;
struct Variable {
    std::string name;
    Type type = nullptr;
    bool constant = false;
    bool parameter = false;
    bool by_address = false;                   // an `inout` parameter, `self` of a struct's method, or a name for a place: held as its address
    bool weak = false, unowned = false;
    bool implicit = false;                     // declared `T!`: it unwraps itself
    bool global = false;                       // of the program's top level
    bool in_closure = false;                   // a closure uses it: a `var` is then held in a box
    bool in_function = false;                  // a function inside this one uses it: handed on by address
    bool assigned = false;                     // written after it is made
    bool declared_empty = false;               // `let x: T` given its value later
    const void* owner = nullptr;               // the function or closure it belongs to
    std::uint32_t id = 0;
};
struct Global {   // a static variable: made when first used
    std::string name;
    Type type = nullptr;
    bool constant = false, implicit = false;
    std::uint32_t id = 0;
};

// A stored property of a type with its arguments known.
struct Field {
    std::string name;
    Type type = nullptr;
    const swift::Expr* initial = nullptr;
    bool constant = false, weak = false, unowned = false, implicit = false;
    const Member* member = nullptr;
};
struct Case {
    std::string name;
    std::vector<Type> values;
    std::vector<std::string> labels;
    bool indirect = false;
    std::optional<std::variant<std::int64_t, double, std::string>> raw;
};
struct Layout {
    std::vector<Field> fields;                 // a class's: those of its base first
    std::vector<Case> cases;
    Type base = nullptr;                       // the class it extends
    Type raw = nullptr;                        // `enum E: Int`
    const Function* deinit = nullptr;
};

// The variables and inner functions a body uses from around it.
struct Uses {
    std::vector<Variable*> variables;
    std::vector<Function*> functions;
};

using Body = std::vector<const Stmt*>;

enum class Role : std::uint8_t { Function, Method, Initializer, Getter, Setter, Address, Observer, Deinitializer, Main, External };
// A function with its types known.
struct Function {
    std::string name;                          // for messages and for the name written
    Role role = Role::Function;
    Type self = nullptr;                       // a method's: the type it is of
    bool self_by_address = false;              // (a class's object is a reference already)
    bool is_static = false, throws = false, failable = false, mutating = false, convenience = false;
    std::vector<Variable*> params;
    Variable* self_variable = nullptr;
    Type result = nullptr;
    bool implicit = false;                     // the result is `T!`
    Body body;
    bool has_body = false;
    std::string external;                      // the runtime's name of it
    bool local = false;                        // inside another function
    bool used_as_value = false;
    Uses uses;
    const void* owner = nullptr;               // the function or closure a local one is declared in
    const Decl* decl = nullptr;
    std::uint32_t id = 0;
};
struct Closure {
    std::vector<Variable*> params;
    Type type = nullptr;
    Body body;
    Uses uses;
    struct Taken {                             // `[weak self]`, `[x = f()]`
        Variable* variable = nullptr;
        const Expr* value = nullptr;
    };
    std::vector<Taken> taken;
    const void* outer = nullptr;               // the function or closure it is written in
    std::uint32_t id = 0;
};
// A requirement of a protocol as a value of the protocol calls it.
struct Requirement {
    const Nominal* protocol = nullptr;
    const Member* member = nullptr;
    Role role = Role::Method;                  // Method, Getter or Setter
    std::uint32_t slot = 0;
    Type type = nullptr;                       // its parameters and result
};

// ---- expressions

struct IntegerE { std::uint64_t value = 0; };
struct FloatE { double value = 0; };
struct BoolE { bool value = false; };
struct StringE { std::string text; };
struct JoinE { std::vector<const Expr*> parts; };                                  // `"a\(b)"`: each a String
struct VariableE { Variable* variable = nullptr; };
struct GlobalE { const Global* global = nullptr; };
struct FieldE {
    const Expr* object = nullptr;
    std::uint32_t index = 0;
    bool of_class = false, weak = false;
};
struct ElementE {   // of a tuple
    const Expr* object = nullptr;
    std::uint32_t index = 0;
};
struct AccessE {   // a computed property or a subscript
    const Expr* object = nullptr;              // absent: static or global
    const Function *get = nullptr, *set = nullptr, *address = nullptr;
    std::optional<Requirement> get_requirement, set_requirement;
    bool dynamic = false;                      // a class overrides it
    std::vector<const Expr*> args;
};
struct ObservedE {   // a stored property with willSet or didSet
    const Expr* place = nullptr;
    const Expr* object = nullptr;
    const Function *will = nullptr, *did = nullptr;
};
struct CallE {
    const Function* function = nullptr;
    const Expr* value = nullptr;               // a closure's
    std::optional<Requirement> requirement;
    const Expr* self = nullptr;
    std::vector<const Expr*> args;
    bool dynamic = false, throws = false;
};
struct ClosureE { const Closure* closure = nullptr; };
struct FunctionE {   // a function as a value; `self`: a method of that object
    Function* function = nullptr;
    const Expr* self = nullptr;
};
struct CaseE {
    std::uint32_t index = 0;
    std::vector<const Expr*> args;
};
struct MakeE { std::vector<const Expr*> fields; };                                 // a struct from its fields, or a tuple
struct ArrayE { std::vector<const Expr*> elements; };
enum class Conversion : std::uint8_t { Wrap /*T to T?*/, WrapInside /*T? to U?*/, Erase /*to a protocol*/, Upcast, Function, Tuple };
struct ConvertE {
    Conversion kind = Conversion::Wrap;
    const Expr* of = nullptr;
    Variable* inside = nullptr;                // WrapInside: the value within, and what it becomes
    const Expr* becomes = nullptr;
};
struct UnwrapE { const Expr* of = nullptr; };
struct ChainE {   // `a?.b`: nothing if `base` is nil, else `rest`, in which `inside` is what it holds
    const Expr* base = nullptr;
    Variable* inside = nullptr;
    const Expr* rest = nullptr;
    bool flat = false;                         // `rest` is an optional already
};
struct AssignE { const Expr *target = nullptr, *value = nullptr; };
struct UpdateE {   // `x += y`: `value`, in which `place` is the target
    const Expr* target = nullptr;
    Variable* place = nullptr;
    const Expr* value = nullptr;
};
struct AddressE { const Expr* of = nullptr; };                                     // `&x`
enum class Op : std::uint8_t { Add, Sub, Mul, Div, Rem, AddWrap, SubWrap, MulWrap, And, Or, Xor, Shl, Shr, ShlWrap, ShrWrap, Eq, Ne, Lt, Le, Gt, Ge, Both, Either, Not, Neg, Complement, Same, NotSame };
struct PrimitiveE {
    Op op = Op::Add;
    const Expr *left = nullptr, *right = nullptr;
};
struct TernaryE { const Expr *condition = nullptr, *then = nullptr, *otherwise = nullptr; };
struct CoalesceE { const Expr *of = nullptr, *otherwise = nullptr; };              // the result an optional: `otherwise` is one
struct NumberE {   // `Int(x)`, `UInt8(truncatingIfNeeded: x)`
    const Expr* of = nullptr;
    bool truncates = false;
};
struct CastE {
    CastKind kind = CastKind::As;
    const Expr* of = nullptr;
    Type to = nullptr;
};
struct TryE {
    TryKind kind = TryKind::Plain;
    const Expr* of = nullptr;
};
struct IntrinsicE {
    std::string name;
    std::vector<const Expr*> args;
    Type type = nullptr;
};
struct TypeE {};                                                                   // a type as a value: the node's type is its Metatype
struct SequenceE {   // statements, then a value
    Body body;
    const Expr* value = nullptr;
};
struct Expr {
    Position at;
    Type type = nullptr;
    std::variant<IntegerE, FloatE, BoolE, StringE, JoinE, VariableE, GlobalE, FieldE, ElementE, AccessE, ObservedE, CallE, ClosureE, FunctionE, CaseE, MakeE, ArrayE,
                 ConvertE, UnwrapE, ChainE, AssignE, UpdateE, AddressE, PrimitiveE, TernaryE, CoalesceE, NumberE, CastE, TryE, IntrinsicE, TypeE, SequenceE>
        form;
};

// ---- patterns and statements

struct Pattern;
struct AnyP {};
struct BindP { Variable* variable = nullptr; };
struct TupleP { std::vector<const Pattern*> elements; };
struct CaseP {
    std::uint32_t index = 0;
    std::vector<const Pattern*> values;        // empty: they are not looked at
};
struct CastP {
    Type to = nullptr;
    const Pattern* of = nullptr;               // absent: `is T`
};
struct TestP {   // true when `test` is, in which `subject` is the value
    Variable* subject = nullptr;
    const Expr* test = nullptr;
};
struct Pattern {
    Position at;
    Type type = nullptr;
    std::variant<AnyP, BindP, TupleP, CaseP, CastP, TestP> form;
};

struct Condition {
    const Expr* value = nullptr;
    const Pattern* pattern = nullptr;          // absent: `value` is a Bool
};
struct ExprS { const Expr* value = nullptr; };
struct VariableS {   // `value` absent: given later
    const Pattern* pattern = nullptr;
    const Expr* value = nullptr;
};
struct IfS {
    std::vector<Condition> conditions;
    Body then, otherwise;
};
struct GuardS {
    std::vector<Condition> conditions;
    Body otherwise;
};
struct WhileS {
    std::vector<Condition> conditions;
    Body body;
};
struct RepeatS {
    Body body;
    const Expr* condition = nullptr;
};
struct RangeS {   // `for i in a..<b`
    Variable* variable = nullptr;              // absent: `_`
    const Expr *low = nullptr, *high = nullptr;
    bool closed = false;
    const Expr* where = nullptr;
    Body body;
};
struct ForS {   // `iterator` is made, then `next` asked for a value until there is none
    Variable* iterator = nullptr;
    const Expr *made = nullptr, *next = nullptr;
    const Pattern* pattern = nullptr;
    const Expr* where = nullptr;
    Body body;
};
struct SwitchS {
    struct Item {
        const Pattern* pattern = nullptr;
        const Expr* where = nullptr;
    };
    struct Arm {
        std::vector<Item> items;
        bool is_default = false;
        Body body;
    };
    const Expr* subject = nullptr;
    std::vector<Arm> arms;
};
struct DoS {
    struct Clause {
        const Pattern* pattern = nullptr;      // absent: every error
        const Expr* where = nullptr;
        Body body;
    };
    Body body;
    std::vector<Clause> clauses;
    Type error = nullptr;
};
struct DeferS { Body body; };
struct ReturnS { const Expr* value = nullptr; };
struct ThrowS { const Expr* value = nullptr; };
struct LeaveS {   // `break`, `continue`, `fallthrough`
    enum class Kind : std::uint8_t { Break, Continue, Fallthrough } kind = Kind::Break;
    std::optional<std::string> label;
};
struct Stmt {
    Position at;
    std::optional<std::string> label;
    std::variant<ExprS, VariableS, IfS, GuardS, WhileS, RepeatS, RangeS, ForS, SwitchS, DoS, DeferS, ReturnS, ThrowS, LeaveS> form;
};

// A type as Swift writes it: `[Int]`, `Optional<String>` as `Int?`, `(Int) -> Bool`.
std::string to_text(Type type);

}  // namespace cb::translate::frontends::swift::typed
