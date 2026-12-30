// What names stand for, and where they are looked for.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "build/front/arena.hpp"
#include "build/front/diagnostics.hpp"
#include "build/front/types.hpp"

namespace cb::build::front {

struct Expression;
struct Statement;
struct CompoundStatement;
struct Initializer;
struct TextExpression;
class Scope;

enum class DeclarationKind : std::uint8_t {
    Variable, Parameter, Field, Function, Typedef, Enum, Enumerator, Class, Label,
    Overloads,          // several functions of one name
    Namespace, NamespaceAlias, UsingDeclaration, UsingDirective,
    Template, TemplateParameter,
};

enum class Access : std::uint8_t { None, Public, Protected, Private };

enum class Storage : std::uint8_t { None, Extern, Static, Auto, Register };

// extern "C" and extern "C++".
enum class Linkage : std::uint8_t { C, Cpp };

struct Declaration {
    DeclarationKind kind;
    Name name = nullptr;                // null: it has none
    Position at;
    Scope* scope = nullptr;             // where it is declared
    Access access = Access::None;       // a member's
    bool is_used = false;
    bool is_implicit = false;           // the compiler made it: `f()` undeclared in C, a copy constructor

    explicit Declaration(DeclarationKind k) : kind(k) {}
};

// What stands beside a function or a variable: __declspec(...), _export, _loadds and so on.
struct Attributes {
    bool is_export = false;             // _export, __declspec(dllexport)
    bool is_import = false;             // __declspec(dllimport)
    bool is_thread = false;             // __declspec(thread)
    bool is_naked = false;              // __declspec(naked)
    bool is_common = false;             // __declspec(selectany)
    bool no_return = false;
    bool loads_ds = false;              // _loadds
    bool saves_registers = false;       // _saveregs
    bool is_interrupt = false;          // _interrupt
};

struct ValueDeclaration : Declaration {
    QualifiedType type;
    QualifiedType in_cpp;               // what it was before C++ was made C (cplusplus/lowering.cpp); no type: the same
    Storage storage = Storage::None;
    Linkage linkage = Linkage::C;
    Attributes attributes;
    Name link_name = nullptr;           // the name in the object file, when it is another than its convention gives
    int order = 0;                      // where it stands among all declarations
    Name segment = nullptr;             // #pragma data_seg, alloc_text, code_seg, _based(_segname(...)); null: where such things go

    using Declaration::Declaration;
    static bool is(DeclarationKind k) { return k == DeclarationKind::Variable || k == DeclarationKind::Parameter || k == DeclarationKind::Field || k == DeclarationKind::Function; }
};

struct VariableDeclaration : ValueDeclaration {
    Initializer* initializer = nullptr;
    Position end;                       // the , or ; behind its first value
    bool is_defined = false;            // not only `extern int x;`
    bool is_pascal = false;             // _pascal, by its own word or by /Gc (16 bits): a C name in capital letters
    bool leaves_const_out = false;          // defined without the const that an earlier declaration said
    bool is_local = false;              // in a function (a static one has storage Static)
    int block = 1;                      // ... of the blocks begun in it so far, the last one: 1 is the body (part of a static one's name in C++)
    bool has_address_taken = false;
    Initializer* before = nullptr;      // one more address right before the variable, that nobody sees but the library (a table of virtual functions has its class there)
    Name code_segment = nullptr;        // one based on _CODE: the segment #pragma code_seg gave where it was declared; null: its function's or the module's
    VariableDeclaration* first = nullptr;               // the declaration before it of the same variable; null: this is the first

    explicit VariableDeclaration(DeclarationKind k = DeclarationKind::Variable) : ValueDeclaration(k) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Variable || k == DeclarationKind::Parameter; }
};

struct ParameterDeclaration : VariableDeclaration {
    int index = 0;
    QualifiedType written;              // the type as it stands in the source: an array, a function, a float of an old-style definition
    Expression* default_value = nullptr;
    ParameterDeclaration() : VariableDeclaration(DeclarationKind::Parameter) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Parameter; }
};

struct FieldDeclaration : ValueDeclaration {
    ClassDeclaration* of = nullptr;
    std::uint32_t offset = 0;           // the bytes before it
    bool is_bit_field = false;
    std::uint8_t bit_offset = 0;        // ... in the number at `offset` that has its type
    std::uint8_t bit_width = 0;
    bool is_unnamed_record = false;     // struct { ... }; whose members are the outer one's
    FieldDeclaration() : ValueDeclaration(DeclarationKind::Field) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Field; }
};

enum class SpecialMember : std::uint8_t { None, Constructor, Destructor, Conversion, Operator };

enum class Operator : std::uint8_t {
    None,
    New, Delete,
    Call, Index, Arrow, ArrowStar, Comma,
    Plus, Minus, Star, Slash, Percent, Caret, Ampersand, Pipe, Tilde, Not, ShiftLeft, ShiftRight,
    Assign, PlusAssign, MinusAssign, StarAssign, SlashAssign, PercentAssign, CaretAssign, AmpersandAssign, PipeAssign, ShiftLeftAssign, ShiftRightAssign,
    Equal, NotEqual, Less, Greater, LessEqual, GreaterEqual, AndAnd, OrOr, Increment, Decrement,
};

// `: base(1), member(2)` of a constructor.
struct MemberInitializer {
    Position at;
    const Type* base = nullptr;             // a base class
    FieldDeclaration* member = nullptr;     // or a member
    Initializer* value = nullptr;
};

// What the unwinding for exceptions finds in a function (32 bits). Its bodies stand apart from the function's own: control does not run into them.
struct CppFrame {
    struct Handler {
        CompoundStatement* body = nullptr;      // left by EndCatchStatement
        bool has_try = false;                   // it holds a try of its own
    };
    VariableDeclaration* table = nullptr;       // what the library is given: defined behind the function, its first value of FramePlaceExpression
    std::vector<CompoundStatement*> cleanups;   // RunCleanupExpression, FramePlaceExpression: by their number here
    std::vector<Handler> handlers;
    std::vector<const VariableDeclaration*> parts;      // the table and all that only it names: the linker keeps them with the function
};

struct FunctionDeclaration : ValueDeclaration {
    std::vector<ParameterDeclaration*> parameters;
    CompoundStatement* body = nullptr;
    bool is_defined = false;
    bool is_inline = false;                 // inline, _inline, or defined in its class
    bool old_style = false;                 // int f(a, b) int a, b; { ... }
    FunctionDeclaration* first = nullptr;   // the declaration before it of the same function
    // the options that held where it is defined (#pragma optimize, check_stack, auto_inline)
    struct Options {
        bool favour_size = false;
        bool optimizes = true;
        bool checks_stack = true;
        bool keeps_frame = false;
        bool moves_stack = false;           // it calls _alloca, in 32 bits
        bool returns_twice = false;         // it calls setjmp: its variables stay in memory (returns_twice.hpp)
        bool expands_by_itself = true;      // /Ob2 may put it in the place of its calls
        bool expands_recursion = false;     // #pragma inline_recursion, inline_depth: for the calls written in it
        int inline_depth = 8;
        std::size_t treatments = 0;         // the #pragma warning that hold for what is said of it when all is read
    } options;
    Position end;                           // its last }
    bool drops_float = false;               // a statement of it calls for a floating number and does nothing with it

    // C++
    ClassDeclaration* of = nullptr;         // the class it is a member of
    SpecialMember special = SpecialMember::None;
    Operator op = Operator::None;
    bool is_static_member = false;
    bool is_virtual = false;
    bool is_pure = false;                   // = 0
    bool is_for_far = false;                // 16 bits: its `this` is far or huge; it stands beside the one for near ones
    bool is_explicit = false;
    int vtable_slot = -1;                   // its place in the table of the class that declared it first
    FunctionDeclaration* overrides = nullptr;
    VariableDeclaration* this_parameter = nullptr;
    std::vector<MemberInitializer> initializers;
    TemplateDeclaration* made_from = nullptr;       // the template it was made from
    std::vector<TemplateArgument*> template_arguments;
    std::vector<const TextExpression*> texts;       // in the order of the source, when statements with some were left out and the texts stay
    CppFrame* frame = nullptr;              // of one with something to unwind, once the tree is C's
    bool stays = false;                     // is in the object file even when every call of it was expanded
    const FunctionDeclaration* stand_in = nullptr;  // called in its place when no module defines it

    FunctionDeclaration() : ValueDeclaration(DeclarationKind::Function) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Function; }
    const FunctionType* function_type() const { return static_cast<const FunctionType*>(type.type); }
    const FunctionType* type_in_source() const { return static_cast<const FunctionType*>(in_cpp.type != nullptr ? in_cpp.type : type.type); }
};

struct OverloadsDeclaration : Declaration {
    std::vector<Declaration*> functions;    // functions, and templates of functions
    OverloadsDeclaration() : Declaration(DeclarationKind::Overloads) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Overloads; }
};

struct TypedefDeclaration : Declaration {
    QualifiedType type;
    TypedefDeclaration() : Declaration(DeclarationKind::Typedef) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Typedef; }
};

struct EnumeratorDeclaration : Declaration {
    EnumDeclaration* of = nullptr;
    std::int64_t value = 0;
    Expression* expression = nullptr;       // as it is written, for a template
    EnumeratorDeclaration() : Declaration(DeclarationKind::Enumerator) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Enumerator; }
};

struct EnumDeclaration : Declaration {
    const EnumType* type = nullptr;
    const Type* number = nullptr;           // the integer it is kept as
    std::vector<EnumeratorDeclaration*> enumerators;
    bool is_defined = false;
    EnumDeclaration() : Declaration(DeclarationKind::Enum) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Enum; }
};

struct BaseClass {
    Position at;
    const Type* type = nullptr;             // a ClassType, once no template's parameter is in it
    Access access = Access::Public;
    bool is_virtual = false;
    std::uint32_t offset = 0;               // a virtual one's: in an object that is of this very class
};

enum class ClassKey : std::uint8_t { Struct, Union, Class };

// __single_inheritance and so on, or #pragma pointers_to_members: how a pointer to a member is made.
enum class Inheritance : std::uint8_t { Unspecified, Single, Multiple, Virtual };

struct VirtualBasePlace {
    const ClassDeclaration* type = nullptr;
    std::uint32_t offset = 0;               // in an object that is of this very class
    bool has_displacement = false;          // the word before it says how far it is from there while constructors and destructors run
};

struct ClassDeclaration : Declaration {
    ClassKey key = ClassKey::Struct;
    const ClassType* type = nullptr;
    Scope* members = nullptr;               // by their names
    std::vector<Declaration*> in_order;     // the members as they are written
    std::vector<BaseClass> bases;
    std::vector<Declaration*> friends;      // functions and classes
    bool is_defined = false;
    bool is_being_defined = false;
    int packing = 0;                        // #pragma pack, where it is defined

    // The layout, once it is defined.
    Layout layout;                          // of the whole
    Layout without_virtual_bases;           // as a base class
    int vtable_pointer = -1;                // the offset of its own pointer to its virtual functions; -1: none, or a base's is used
    int vbase_pointer = -1;                 // the offset of its own pointer to where its virtual bases are
    std::vector<VirtualBasePlace> virtual_bases;    // all of them, in the order of the table at vbase_pointer (from its second entry on)
    std::vector<FunctionDeclaration*> vtable;   // of its first base's and its own virtual functions
    Inheritance inheritance = Inheritance::Unspecified;     // in the body: as its bases are listed
    bool inheritance_is_fixed = false;      // it was said, or a pointer to a member of it was made in its body
    bool inheritance_is_said = false;       // by __single_inheritance and so on, /vmg or #pragma pointers_to_members
    bool has_displacements = true;          // #pragma vtordisp, where it is defined
    Distance distance = Distance::Default;  // class _far C: what leads to one without a word of its own is far

    // What it has, for the members that are made when nobody writes them.
    bool has_constructor = false;
    bool has_destructor = false;
    bool has_virtual_functions = false;     // (a base's too)
    bool is_abstract = false;
    bool is_made_in_arrays = false;         // `new C[n]` is written somewhere in the file
    Attributes attributes;                  // class __declspec(dllexport) C

    TemplateDeclaration* made_from = nullptr;
    std::vector<TemplateArgument*> template_arguments;

    ClassDeclaration() : Declaration(DeclarationKind::Class) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Class; }
};

struct LabelDeclaration : Declaration {
    bool is_defined = false;
    LabelDeclaration() : Declaration(DeclarationKind::Label) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Label; }
};

struct NamespaceDeclaration : Declaration {
    Scope* members = nullptr;               // (one scope for all places it is written)
    NamespaceDeclaration() : Declaration(DeclarationKind::Namespace) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Namespace; }
};
struct NamespaceAliasDeclaration : Declaration {
    NamespaceDeclaration* of = nullptr;
    NamespaceAliasDeclaration() : Declaration(DeclarationKind::NamespaceAlias) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::NamespaceAlias; }
};
struct UsingDeclaration : Declaration {
    Declaration* target = nullptr;
    UsingDeclaration() : Declaration(DeclarationKind::UsingDeclaration) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::UsingDeclaration; }
};
struct UsingDirective : Declaration {
    NamespaceDeclaration* of = nullptr;
    UsingDirective() : Declaration(DeclarationKind::UsingDirective) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::UsingDirective; }
};

struct TemplateArgument {
    QualifiedType type;                     // a type's
    Expression* value = nullptr;            // or a value's, folded when it is known
    TemplateDeclaration* of = nullptr;      // or a template's own name
};

struct TemplateParameterDeclaration : Declaration {
    int index = 0;
    int depth = 0;                          // a member template's inside a template: 1
    bool is_type = true;
    QualifiedType type;                     // a value's
    TemplateArgument* default_value = nullptr;
    TemplateParameterDeclaration() : Declaration(DeclarationKind::TemplateParameter) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::TemplateParameter; }
};

// Some tokens of the source, read again for each set of arguments (scanner.hpp has them by these numbers).
struct TokenRange {
    std::uint32_t first = 0, last = 0;      // [first, last)
    bool empty() const { return first == last; }
};

struct TemplateDeclaration : Declaration {
    std::vector<TemplateParameterDeclaration*> parameters;
    Declaration* pattern = nullptr;         // the class or the function, with the parameters in it
    TokenRange body;                        // the class's { ... } or the function's
    struct Made {
        std::vector<TemplateArgument*> arguments;
        Declaration* declaration = nullptr;
        bool is_written = false;            // a specialization of the source's own
    };
    std::vector<Made> made;
    TemplateDeclaration() : Declaration(DeclarationKind::Template) {}
    static bool is(DeclarationKind k) { return k == DeclarationKind::Template; }
};

enum class ScopeKind : std::uint8_t { File, Namespace, Class, Prototype, Function, Block, TemplateParameters };

// The names declared in one place. A struct's, a union's and an enum's tag may stand beside another thing of the same name.
class Scope {
public:
    Scope(ScopeKind kind, Scope* outer, Declaration* owner = nullptr) : kind_(kind), outer_(outer), owner_(owner) {}

    ScopeKind kind() const { return kind_; }
    Scope* outer() const { return outer_; }
    Declaration* owner() const { return owner_; }       // the class, namespace or function

    // Only here, not further out.
    Declaration* find(Name name) const;                 // (in C++ a class and an enum are put there with `add` as well)
    Declaration* find_tag(Name name) const;

    void add(Declaration* declaration);                 // under its name; one that is there already gives way
    void add_tag(Declaration* declaration);
    const std::vector<Declaration*>& all() const { return all_; }       // in the order of the source
    std::vector<NamespaceDeclaration*>& used() { return used_; }        // `using namespace`

private:
    ScopeKind kind_;
    Scope* outer_;
    Declaration* owner_;
    std::unordered_map<Name, Declaration*> names_, tags_;
    std::vector<Declaration*> all_;
    std::vector<NamespaceDeclaration*> used_;
};

}  // namespace cb::build::front
