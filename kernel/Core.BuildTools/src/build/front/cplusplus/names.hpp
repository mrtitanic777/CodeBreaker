// The linker names of C++, as Visual C++ 1.52c, 2.0 and 4.0 make them: a name holds the whole declaration it stands
// for.
//
//     function_name({.name = {{"A"}, {"f"}}, .type = method, .member = Member{Access::Public}}, names) "?f@A@@QAEHH@Z"
//     data_name({.name = {{"count"}}, .type = make::basic(Basic::Int)}, names)                           "?count@@3HA"
//
// Every rule here was measured by giving the three compilers declarations of our own. The 16-bit compiler says of each
// address whether it is near, far or huge; its members are __pascal, and it has neither templates nor exceptions. Of
// two arguments of one type the second is written as a digit: what "one type" is differs between the compilers, and so
// do arrays and pointers to member functions.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cb::build::front::cplusplus::decorated {

enum class Compiler : std::uint8_t { Visual152, Visual20, Visual40 };

// Where something lies, or how a function is called: a 16-bit program's addresses. All is Near in a 32-bit one.
enum class Reach : std::uint8_t { Near, Far, Huge };

struct Qualifiers {
    bool constant = false;
    bool changing = false; // volatile
    bool any() const { return constant || changing; }
    bool operator==(const Qualifiers&) const = default;
};

enum class Basic : std::uint8_t {
    Void,
    Char,
    SignedChar,
    UnsignedChar,
    Short,
    UnsignedShort,
    Int,
    UnsignedInt,
    Long,
    UnsignedLong,
    Int64,
    UnsignedInt64,
    Float,
    Double,
    LongDouble,
    Segment, // _segment
    Bool     // (none of the three has it yet)
};
enum class Tag : std::uint8_t { Class, Struct, Union, Enum };
enum class Convention : std::uint8_t { Cdecl, Pascal, Thiscall, Stdcall, Fastcall }; // (__fortran is Pascal)

struct Type;
using TypeRef = std::shared_ptr<const Type>;

// One name of a qualified one: `A`, `List<int, 5>`, or the function (`function` its linker name) and the block a local
// name is in, 1 its body.
struct Part;
struct TemplateArgument;
struct Local {
    std::string function = {};
    int block = 1;
    bool operator==(const Local&) const = default;
};
struct Part {
    std::string text;
    std::vector<TemplateArgument> arguments = {}; // of a template
    std::optional<Local> local = {};              // in place of a name
    // (written where TemplateArgument is known)
    Part(std::string name);
    Part(const char* name);
    Part(std::string name, std::vector<TemplateArgument> given);
    explicit Part(Local in);
    bool operator==(const Part&) const;
};
using Name = std::vector<Part>; // the outermost first: N::A::f

// A template's argument: a type, a number, or something with an address (its linker name).
struct Address {
    std::string symbol;
    bool operator==(const Address&) const = default;
};
struct TemplateArgument {
    std::variant<TypeRef, std::int64_t, Address> value;
    bool operator==(const TemplateArgument& other) const;
};

struct FunctionType {
    TypeRef result = {};                  // none: a constructor or destructor
    std::vector<TypeRef> parameters = {}; // as declared: an array parameter is an Array, a function one a Function
    bool open_ended = false;              // `...`
    Convention convention = Convention::Cdecl;
    Reach reach = Reach::Near;      // of its call
    Qualifiers self = {};           // of the object a member is called for,
    Reach self_reach = Reach::Near; // and where that lies
};

// What an address is counted from: _based(...).
struct Base {
    // (16 bits tell near pointers, the address of a variable and the value of a number apart)
    enum class Kind : std::uint8_t { Void, Self, Segment, SegmentOf, Pointer, NearPointer, Address, Number };
    Kind kind = Kind::Void;
    Name name = {}; // of the segment or the pointer
    bool operator==(const Base&) const = default;
};

struct Type {
    enum class Kind : std::uint8_t { Basic, Named, Pointer, Reference, Array, Function, MemberPointer };
    Kind kind = Kind::Basic;
    Qualifiers qualifiers = {};    // of the thing itself (an array's: those of a typedef of it, not its elements')
    Reach reach = Reach::Near;     // where the thing itself lies
    std::optional<Base> base = {}; // ... counted from there
    Basic basic = Basic::Int;
    Tag tag = Tag::Class;       // Named
    Name name = {};             // Named; MemberPointer: the class
    TypeRef to = {};            // what is pointed or referred to; an array's element; the type of the member
    std::int64_t count = 0;     // Array (0: none given)
    FunctionType function = {}; // Function
};
// Whether two types are the same to the compiler, down to where things lie.
bool same(const TypeRef& a, const TypeRef& b);

namespace make {
TypeRef basic(Basic of, Qualifiers qualifiers = {}, Reach reach = Reach::Near);
TypeRef named(Tag tag, Name name, Qualifiers qualifiers = {}, Reach reach = Reach::Near);
TypeRef pointer(TypeRef to, Qualifiers qualifiers = {}, Reach reach = Reach::Near);
TypeRef based(TypeRef type, Base base);
TypeRef reference(TypeRef to);
TypeRef array(TypeRef of, std::int64_t count, Qualifiers qualifiers = {});
TypeRef function(FunctionType type);
TypeRef member_pointer(Name owner, TypeRef to, Qualifiers qualifiers = {});
} // namespace make

enum class Access : std::uint8_t { Private, Protected, Public };

// What a function is called when it has no name of its own.
enum class Special : std::uint8_t {
    None,
    Constructor,
    Destructor,
    Conversion,
    New,
    Delete,
    Assign,
    ShiftRight,
    ShiftLeft,
    Not,
    Equal,
    Unequal,
    Index,
    Arrow,
    Star,
    Increment,
    Decrement,
    Minus,
    Plus,
    Ampersand,
    ArrowStar,
    Divide,
    Remainder,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Comma,
    Call,
    Complement,
    Xor,
    Or,
    AndAnd,
    OrOr,
    StarAssign,
    PlusAssign,
    MinusAssign,
    DivideAssign,
    RemainderAssign,
    ShiftRightAssign,
    ShiftLeftAssign,
    AndAssign,
    OrAssign,
    XorAssign,
    // (made by the compiler)
    VirtualBaseDestructor, // the destructor of a whole object: its virtual bases as well
    VectorDeletingDestructor,
    ScalarDeletingDestructor,
    VectorConstructorIterator,
    VectorDestructorIterator,
    CopyConstructorClosure,        // calls a copy constructor that has more arguments than one,
    DefaultConstructorClosure,     // or any constructor whose arguments all have a value of their own
    SafeVectorConstructorIterator, // (4.0: when a constructor throws, what was made already is destroyed)
    SafeVectorDestructorIterator,
};

struct Member {
    enum class Kind : std::uint8_t { Plain, Static, Virtual };
    Access access = Access::Public;
    Kind kind = Kind::Plain;
};
// The way into a virtual function through a table of a base: `this` is moved back by `by` bytes, after the word at
// `displacement` was taken off for a virtual base whose object is still being made or already being destroyed.
struct Thunk {
    std::int32_t by = 0;
    std::optional<std::int32_t> displacement = {};
};

struct Function {
    Name name = {}; // of a special one: its class (nothing for a global operator)
    Special special = Special::None;
    FunctionType type = {};
    std::optional<Member> member = {}; // none: a function outside any class
    std::optional<Thunk> thunk = {};
};
std::string function_name(const Function& function, Compiler compiler);

struct Data {
    // (LocalOfC: a static of an extern "C" function, whose own name is c_function_part's; the type is not said)
    enum class Kind : std::uint8_t { PrivateMember, ProtectedMember, PublicMember, Global, LocalStatic, LocalOfC };
    Name name = {};
    TypeRef type = {};
    Kind kind = Kind::Global;
};
std::string data_name(const Data& data, Compiler compiler);
std::string c_function_part(std::string_view name); // (Local::function)

// `extern "C"`: `bytes` is what the arguments take on the stack (a __stdcall or __fastcall function's name says it).
std::string c_name(std::string_view name, Compiler compiler, Convention convention = Convention::Cdecl,
                   std::uint32_t bytes = 0);

// The table of a class's virtual functions, or of the places of its virtual bases. `path`: which of several, by the
// base it is for and, where that is not enough, the class that has that base.
std::string virtual_table_name(const Name& owner, const std::vector<Name>& path, Compiler compiler,
                               Reach reach = Reach::Near);
std::string virtual_base_table_name(const Name& owner, const std::vector<Name>& path, Compiler compiler,
                                    Reach reach = Reach::Near);

// The code a pointer to a virtual function points at: it calls the function `offset` bytes into the table. `far_call`,
// `far_self`: 16-bit.
std::string virtual_call_name(std::uint32_t offset, bool far_call = false, bool far_self = false,
                              bool far_table = false);

// ---- what is kept of types for `typeid`, `dynamic_cast` and exceptions ----

// A type's name as the program keeps it: ".?AVA@@", ".H".
std::string kept_type_name(const TypeRef& type, Compiler compiler);
std::string type_descriptor_name(const TypeRef& type, Compiler compiler);

// (4.0 only: the others have no run-time type information)
struct BasePlace {
    std::int32_t member = 0; // of the base in the object, or of the table of virtual bases that says where it is
    std::int32_t table = -1; // of that table's pointer; -1: no virtual base
    std::int32_t entry = 0;  // in the table
    bool operator==(const BasePlace&) const = default;
};
std::string base_class_descriptor_name(const Name& base, const BasePlace& place, std::uint32_t attributes);
std::string base_class_array_name(const Name& owner);
std::string class_hierarchy_name(const Name& owner);
std::string object_locator_name(const Name& owner, const std::vector<Name>& path);

// What may be caught of a thrown object: one type of them, all of them, and the record `throw` hands over.
enum class Copying : std::uint8_t { Bytes, Constructor, Closure };
std::string catchable_type_name(const TypeRef& type, std::uint32_t size, const BasePlace& place, Copying copying,
                                Compiler compiler);
std::string catchable_types_name(const TypeRef& thrown, std::size_t count, Compiler compiler);
std::string throw_record_name(const TypeRef& thrown, std::size_t count, Qualifiers pointed_to, Compiler compiler);

} // namespace cb::build::front::cplusplus::decorated
