// The syntax tree of expressions and statements, with their types worked out. What the language does without saying so is a node of its own (Cast,
// Construct, Temporary), so that whoever walks the tree need not know the rules.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "build/front/declarations.hpp"
#include "build/front/real.hpp"
#include "build/front/types.hpp"

namespace cb::build::front {

enum class ExpressionKind : std::uint8_t {
    Error,
    Integer, Floating, Text,
    Reference,              // a variable, function, enumerator or static member by its name
    Overloaded,             // a name of several functions, until one is chosen
    Member,                 // a.b, a->b
    Unary, Binary, Assign, Conditional, Call, Cast, SizeOf,
    SegmentOffset,          // s:>o
    SegmentName,            // _segname("X")
    // C++
    This,
    PointerToMember,        // &C::m
    MemberOfPointer,        // a.*p, a->*p
    New, Delete, Throw, TypeId,
    Construct,              // an object made by a constructor, in the place it is for
    Temporary,              // an object of its own for a value, until the full expression ends
    WithTemporaries,        // a full expression; the temporaries made in it are destroyed at its end
    Dependent,              // it hangs on a template's parameter: its name, or its tokens
    // the tree of C++ made C's, for a function with a CppFrame
    State,                  // from here on the function is in this state
    RunCleanup,             // the body of one of its cleanups
    FramePlace,             // where something of a function is, in a first value
    ArgumentObject,         // an object made among the arguments of a call
};

enum class UnaryOperator : std::uint8_t { Plus, Minus, Not, Complement, AddressOf, Dereference, PreIncrement, PreDecrement, PostIncrement, PostDecrement };

enum class BinaryOperator : std::uint8_t {
    Multiply, Divide, Remainder, Add, Subtract, ShiftLeft, ShiftRight,
    Less, LessEqual, Greater, GreaterEqual, Equal, NotEqual,
    And, Xor, Or, LogicalAnd, LogicalOr, Comma,
};

struct Expression {
    ExpressionKind kind;
    QualifiedType type;             // never a reference: what one refers to is an lvalue
    bool is_lvalue = false;
    bool in_parentheses = false;
    Position at;

    explicit Expression(ExpressionKind k) : kind(k) {}
};

struct IntegerExpression : Expression {
    std::uint64_t value = 0;        // extended to 64 bits as its type is: -1 of an int is all ones
    IntegerExpression() : Expression(ExpressionKind::Integer) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Integer; }
};
struct FloatingExpression : Expression {
    Real value;                     // a literal is rounded to its type, what is worked out of it is not
    FloatingExpression() : Expression(ExpressionKind::Floating) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Floating; }
};
struct TextExpression : Expression {
    std::string bytes;              // with the 0 at its end; of wide characters, two bytes for each
    bool is_wide = false;
    TextExpression() : Expression(ExpressionKind::Text) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Text; }
};
struct ReferenceExpression : Expression {
    Declaration* declaration = nullptr;
    bool is_qualified = false;      // C::f: called directly, though it is virtual
    bool in_place = false;          // a function of the library that may be done where it is called (/Oi, #pragma intrinsic)
    ReferenceExpression() : Expression(ExpressionKind::Reference) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Reference; }
};
struct OverloadedExpression : Expression {
    OverloadsDeclaration* functions = nullptr;
    Expression* object = nullptr;                   // a.f
    std::vector<TemplateArgument*> arguments;       // f<int>
    bool has_arguments = false;
    OverloadedExpression() : Expression(ExpressionKind::Overloaded) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Overloaded; }
};
struct MemberExpression : Expression {
    Expression* object = nullptr;                   // with `through_pointer` a pointer to it
    bool through_pointer = false;
    Declaration* member = nullptr;                  // a field, or a function that is called
    bool is_qualified = false;
    MemberExpression() : Expression(ExpressionKind::Member) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Member; }
};
struct UnaryExpression : Expression {
    UnaryOperator op = UnaryOperator::Plus;
    Expression* operand = nullptr;
    UnaryExpression() : Expression(ExpressionKind::Unary) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Unary; }
};
// Both operands have the common type by now. A pointer and a number: the number counts elements. a[i] is *(a + i).
struct BinaryExpression : Expression {
    BinaryOperator op = BinaryOperator::Add;
    Expression* left = nullptr;
    Expression* right = nullptr;
    BinaryExpression() : Expression(ExpressionKind::Binary) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Binary; }
};
struct AssignExpression : Expression {
    Expression* to = nullptr;
    Expression* value = nullptr;            // as the type of `to`, or, with an operator, as `worked_out_as` (a shift's count as its own)
    bool has_operator = false;              // to `op`= value
    BinaryOperator op = BinaryOperator::Add;
    const Type* worked_out_as = nullptr;    // the common type `to` is made before `op`
    AssignExpression() : Expression(ExpressionKind::Assign) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Assign; }
};
struct ConditionalExpression : Expression {
    Expression* test = nullptr;
    Expression* then = nullptr;
    Expression* otherwise = nullptr;
    const Type *then_was = nullptr, *otherwise_was = nullptr;   // their types before they were made one
    ConditionalExpression() : Expression(ExpressionKind::Conditional) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Conditional; }
};
struct CallExpression : Expression {
    Expression* function = nullptr;         // a Reference or Member to a function, or a pointer to one
    std::vector<Expression*> arguments;     // each made its parameter's type; those that were left out are there too
    bool is_virtual = false;                // through the object's table
    CallExpression() : Expression(ExpressionKind::Call) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Call; }
};

enum class CastKind : std::uint8_t {
    LvalueToValue,          // what is there
    ArrayToPointer, FunctionToPointer,
    Integer,                // between integers, enums and _segment
    IntegerToFloating, FloatingToInteger, Floating,
    IntegerToPointer, PointerToInteger,
    Pointer,                // to another type at the same distance: nothing is done
    PointerDistance,        // near to far, far to near, far to huge
    PointerBased,           // a based pointer made one that is not, or the other way
    NullPointer,            // 0
    ToBoolean,              // != 0
    ToVoid,
    Qualifiers,             // const added or taken away
    // C++
    DerivedToBase, BaseToDerived,           // the address changes by where the base is; 0 stays 0 for a pointer
    MemberPointer,                          // to one of a derived or a base class
    UserDefined,                            // by a constructor or a conversion function; the operand is the call
    Reinterpret, Dynamic,
};
struct CastExpression : Expression {
    CastKind cast = CastKind::Integer;
    Expression* operand = nullptr;
    bool is_written = false;                        // (T)x or a named cast; false: the language does it
    std::vector<const ClassDeclaration*> path;      // DerivedToBase, BaseToDerived: the classes on the way, from the operand's on
    CastExpression() : Expression(ExpressionKind::Cast) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Cast; }
};
struct SizeOfExpression : Expression {      // (only where it hangs on a template's parameter; else it is an Integer)
    QualifiedType of;
    Expression* expression = nullptr;
    SizeOfExpression() : Expression(ExpressionKind::SizeOf) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::SizeOf; }
};
struct SegmentOffsetExpression : Expression {
    Expression* segment = nullptr;
    Expression* offset = nullptr;
    SegmentOffsetExpression() : Expression(ExpressionKind::SegmentOffset) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::SegmentOffset; }
};
struct SegmentNameExpression : Expression {
    Name segment = nullptr;
    SegmentNameExpression() : Expression(ExpressionKind::SegmentName) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::SegmentName; }
};

// C++
struct ThisExpression : Expression {
    ThisExpression() : Expression(ExpressionKind::This) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::This; }
};
struct PointerToMemberExpression : Expression {
    Declaration* member = nullptr;
    PointerToMemberExpression() : Expression(ExpressionKind::PointerToMember) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::PointerToMember; }
};
struct MemberOfPointerExpression : Expression {
    Expression* object = nullptr;
    bool through_pointer = false;
    Expression* pointer = nullptr;
    MemberOfPointerExpression() : Expression(ExpressionKind::MemberOfPointer) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::MemberOfPointer; }
};
struct NewExpression : Expression {
    QualifiedType made;                         // an array's element
    Expression* count = nullptr;                // new T[count]
    std::vector<Expression*> placement;
    FunctionDeclaration* allocate = nullptr;
    FunctionDeclaration* release = nullptr;     // when the constructor throws
    Expression* value = nullptr;                // a Construct, or a number's first value
    NewExpression() : Expression(ExpressionKind::New) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::New; }
};
struct DeleteExpression : Expression {
    Expression* pointer = nullptr;
    bool is_array = false;
    bool is_global = false;                     // ::delete
    FunctionDeclaration* destructor = nullptr;
    FunctionDeclaration* release = nullptr;
    DeleteExpression() : Expression(ExpressionKind::Delete) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Delete; }
};
struct ThrowExpression : Expression {
    Expression* value = nullptr;                // null: the one that is being handled again
    ThrowExpression() : Expression(ExpressionKind::Throw) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Throw; }
};
struct StateExpression : Expression {
    int state = -1;
    bool is_whole = true;                       // false: the one before and this one are known and 0 to 255, so that a byte of it is enough
    StateExpression() : Expression(ExpressionKind::State) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::State; }
};
struct RunCleanupExpression : Expression {
    int index = 0;                              // CppFrame::cleanups
    RunCleanupExpression() : Expression(ExpressionKind::RunCleanup) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::RunCleanup; }
};
struct FramePlaceExpression : Expression {
    enum class Of : std::uint8_t { Cleanup, Handler, Local };       // the address of a body; how far a variable is from EBP
    Of of = Of::Cleanup;
    const FunctionDeclaration* function = nullptr;
    int index = 0;
    const VariableDeclaration* local = nullptr;
    FramePlaceExpression() : Expression(ExpressionKind::FramePlace) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::FramePlace; }
};
// Only an argument of a call. `where`, a pointer variable of its own, is given the address of the room for the object; then `make` makes it there.
struct ArgumentObjectExpression : Expression {
    Expression* where = nullptr;
    Expression* make = nullptr;
    ArgumentObjectExpression() : Expression(ExpressionKind::ArgumentObject) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::ArgumentObject; }
};
struct TypeIdExpression : Expression {
    QualifiedType of;
    Expression* expression = nullptr;
    TypeIdExpression() : Expression(ExpressionKind::TypeId) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::TypeId; }
};
struct ConstructExpression : Expression {
    FunctionDeclaration* constructor = nullptr;     // null: nothing is done, or all is set to 0
    std::vector<Expression*> arguments;
    bool zeroes = false;                            // T()
    ConstructExpression() : Expression(ExpressionKind::Construct) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Construct; }
};
struct TemporaryExpression : Expression {
    Expression* value = nullptr;
    FunctionDeclaration* destructor = nullptr;
    VariableDeclaration* kept_by = nullptr;         // the reference that keeps it as long as itself
    TemporaryExpression() : Expression(ExpressionKind::Temporary) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Temporary; }
};
struct WithTemporariesExpression : Expression {
    Expression* value = nullptr;
    std::vector<TemporaryExpression*> temporaries;  // in the order they are made
    WithTemporariesExpression() : Expression(ExpressionKind::WithTemporaries) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::WithTemporaries; }
};
struct DependentExpression : Expression {
    const Type* scope = nullptr;            // T::name
    Expression* object = nullptr;           // x.name
    Name name = nullptr;
    std::vector<Expression*> parts;         // of an expression whose operands hang on a parameter
    TokenRange tokens;
    DependentExpression() : Expression(ExpressionKind::Dependent) {}
    static bool is(ExpressionKind k) { return k == ExpressionKind::Dependent; }
};

// The first value of something.
struct Initializer {
    enum class Kind : std::uint8_t {
        Value,      // = x; an object by its Construct
        List,       // { ... }
    };
    Kind kind = Kind::Value;
    Position at;
    Expression* value = nullptr;
    // List: one for each member or element that has one, by its place; what has none is 0. A text for an array of characters is a Value.
    struct Element {
        std::uint32_t index = 0;            // an array's
        FieldDeclaration* member = nullptr; // or a record's (a union's first)
        Initializer* value = nullptr;
        std::uint32_t count = 1;            // C++: this many elements from here on, each made by the constructor in `value`
    };
    std::vector<Element> elements;
};

enum class StatementKind : std::uint8_t {
    Error, Empty, Expression, Declaration, Compound, If, While, DoWhile, For, Switch, Case, Default, Break, Continue, Goto, Label, Return, Assembly,
    TryExcept, TryFinally, Leave,   // __try, __except, __finally, __leave
    TryCatch,                       // C++
    EndCatch,                       // ... made C's: a handler of a CppFrame is left
};

struct Statement {
    StatementKind kind;
    Position at;
    Position end;               // its last token: the ; or the }
    explicit Statement(StatementKind k) : kind(k) {}
};

struct ExpressionStatement : Statement {
    Expression* expression = nullptr;
    ExpressionStatement() : Statement(StatementKind::Expression) {}
    static bool is(StatementKind k) { return k == StatementKind::Expression; }
};
struct DeclarationStatement : Statement {
    std::vector<Declaration*> declarations;
    DeclarationStatement() : Statement(StatementKind::Declaration) {}
    static bool is(StatementKind k) { return k == StatementKind::Declaration; }
};
struct CompoundStatement : Statement {
    Scope* scope = nullptr;
    std::vector<Statement*> statements;
    CompoundStatement() : Statement(StatementKind::Compound) {}
    static bool is(StatementKind k) { return k == StatementKind::Compound; }
};
struct IfStatement : Statement {
    Expression* test = nullptr;
    Statement* then = nullptr;
    Statement* otherwise = nullptr;
    Position head_end;                  // the ) behind the condition
    Position at_else;
    IfStatement() : Statement(StatementKind::If) {}
    static bool is(StatementKind k) { return k == StatementKind::If; }
};
struct WhileStatement : Statement {     // and DoWhile
    Expression* test = nullptr;
    Statement* body = nullptr;
    Position head_end;                  // the ) behind the condition
    explicit WhileStatement(StatementKind k = StatementKind::While) : Statement(k) {}
    static bool is(StatementKind k) { return k == StatementKind::While || k == StatementKind::DoWhile; }
};
struct ForStatement : Statement {
    Statement* first = nullptr;         // an expression, a declaration or null
    Expression* test = nullptr;
    Expression* step = nullptr;
    Statement* body = nullptr;
    Position head_end;                  // the ) before the body
    ForStatement() : Statement(StatementKind::For) {}
    static bool is(StatementKind k) { return k == StatementKind::For; }
};
struct CaseStatement : Statement {      // and Default
    Expression* value = nullptr;        // as the switch's type; null for Default
    Statement* body = nullptr;
    explicit CaseStatement(StatementKind k = StatementKind::Case) : Statement(k) {}
    static bool is(StatementKind k) { return k == StatementKind::Case || k == StatementKind::Default; }
};
struct SwitchStatement : Statement {
    Expression* value = nullptr;
    Statement* body = nullptr;
    Position head_end;                  // the ) behind the value
    std::vector<CaseStatement*> cases;  // in the order of the source, Default too
    SwitchStatement() : Statement(StatementKind::Switch) {}
    static bool is(StatementKind k) { return k == StatementKind::Switch; }
};
struct GotoStatement : Statement {
    LabelDeclaration* label = nullptr;
    GotoStatement() : Statement(StatementKind::Goto) {}
    static bool is(StatementKind k) { return k == StatementKind::Goto; }
};
struct LabelStatement : Statement {
    LabelDeclaration* label = nullptr;
    Statement* body = nullptr;
    LabelStatement() : Statement(StatementKind::Label) {}
    static bool is(StatementKind k) { return k == StatementKind::Label; }
};
struct ReturnStatement : Statement {
    Expression* value = nullptr;        // as the function's result; an object's is a Construct
    ReturnStatement() : Statement(StatementKind::Return) {}
    static bool is(StatementKind k) { return k == StatementKind::Return; }
};

// One instruction of _asm, as it is written; the names of C in it are found.
struct AssemblyLine {
    Position at;
    LabelDeclaration* label = nullptr;          // it stands before the instruction; `text` may be empty then
    std::string text;
    struct Use {
        std::uint32_t first = 0, last = 0;      // [first, last) of the text
        Declaration* declaration = nullptr;     // (behind a point: the member of a record)
    };
    std::vector<Use> uses;
};
struct AssemblyStatement : Statement {
    std::vector<AssemblyLine> lines;
    AssemblyStatement() : Statement(StatementKind::Assembly) {}
    static bool is(StatementKind k) { return k == StatementKind::Assembly; }
};

struct TryExceptStatement : Statement {
    CompoundStatement* body = nullptr;
    Expression* filter = nullptr;
    CompoundStatement* handler = nullptr;
    TryExceptStatement() : Statement(StatementKind::TryExcept) {}
    static bool is(StatementKind k) { return k == StatementKind::TryExcept; }
};
struct TryFinallyStatement : Statement {
    CompoundStatement* body = nullptr;
    CompoundStatement* handler = nullptr;
    TryFinallyStatement() : Statement(StatementKind::TryFinally) {}
    static bool is(StatementKind k) { return k == StatementKind::TryFinally; }
};
struct CatchClause {
    Position at;
    VariableDeclaration* variable = nullptr;    // (with the type, also without a name)
    bool catches_all = false;                   // catch (...)
    CompoundStatement* handler = nullptr;
};
struct EndCatchStatement : Statement {
    LabelDeclaration* target = nullptr;         // where the function goes on
    EndCatchStatement() : Statement(StatementKind::EndCatch) {}
    static bool is(StatementKind k) { return k == StatementKind::EndCatch; }
};
struct TryCatchStatement : Statement {
    CompoundStatement* body = nullptr;
    std::vector<CatchClause> clauses;
    TryCatchStatement() : Statement(StatementKind::TryCatch) {}
    static bool is(StatementKind k) { return k == StatementKind::TryCatch; }
};

}  // namespace cb::build::front
