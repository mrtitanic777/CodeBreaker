// The types of C and C++ with Microsoft's additions. Each type is there once (TypeTable), so two that are the same have one address; a typedef's name is
// no type of its own. In C++ a type may be there again, as a function's parameters in it are written: `int (*)(int* const)` beside `int (*)(int*)`. What is declared again
// may write them otherwise, so both lead to one `itself`: are_same, and == of QualifiedTypes. As values they are two types, which are_written_the_same tells apart.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/front/arena.hpp"
#include "build/front/target.hpp"

namespace cb::build::front {

struct Expression;
struct ClassDeclaration;
struct EnumDeclaration;
struct TemplateParameterDeclaration;
struct TemplateDeclaration;
struct TemplateArgument;

enum class TypeKind : std::uint8_t {
    Error,              // of something wrong that was reported already; it goes with everything
    Void,
    Bool,               // (C++, from version 1100 on; before that a name like another)
    Char, SignedChar, UnsignedChar,   // three types, also when two of them are the same numbers
    Short, UnsignedShort,
    Int, UnsignedInt,
    Long, UnsignedLong,
    Int64, UnsignedInt64,
    Float, Double, LongDouble,
    Segment,            // _segment: a selector
    Enum,
    Pointer,
    Reference,
    MemberPointer,      // T C::*
    Array,
    Function,
    Class,              // struct, union and class
    TemplateParameter,  // T
    Dependent,          // T::name, or a template with arguments that are not known yet
};

struct Type;

// What a based pointer or variable is based on: _based(...).
struct Based {
    enum class Kind : std::uint8_t {
        Void,       // _based(void): an offset, whose segment `:>` gives
        Self,       // _based((_segment)_self): the segment the pointer itself is in
        Segment,    // _based(_segname("NAME")): in the segment of that name
        SegmentOf,  // _based((_segment)x) with a variable x, or _based(s) with a _segment s: the selector is read when it is used
        Pointer,    // _based(p): an offset from what the pointer p holds
    };
    Kind kind = Kind::Void;
    Name segment = nullptr;                 // Segment
    const Expression* expression = nullptr; // SegmentOf, Pointer

    friend bool operator<(const Based& a, const Based& b);
    friend bool operator==(const Based&, const Based&) = default;
};

// What stands beside a type. The distance and the base are of the thing that has the type: in `int _far *p` they belong to the int, and p's size
// follows from them; in `int _far x` they say where x is.
struct Qualifiers {
    bool is_const = false;
    bool is_volatile = false;
    bool is_unaligned = false;              // __unaligned
    Distance distance = Distance::Default;
    const Based* based = nullptr;           // (there once, as the types)

    bool any() const { return is_const || is_volatile || is_unaligned || distance != Distance::Default || based != nullptr; }
    friend bool operator==(const Qualifiers&, const Qualifiers&) = default;
};

struct QualifiedType {
    const Type* type = nullptr;
    Qualifiers qualifiers;

    QualifiedType() = default;
    QualifiedType(const Type* t) : type(t) {}   // (without qualifiers)
    QualifiedType(const Type* t, Qualifiers q) : type(t), qualifiers(q) {}

    explicit operator bool() const { return type != nullptr; }
    const Type* operator->() const { return type; }
    friend bool operator==(const QualifiedType& a, const QualifiedType& b);
};

struct Type {
    TypeKind kind;
    const Type* plain = nullptr;    // the same type with no parameters written in it (FunctionType::written); none: this is it
    explicit Type(TypeKind k) : kind(k) {}

    const Type* itself() const { return plain != nullptr ? plain : this; }

    bool is_void() const { return kind == TypeKind::Void; }
    bool is_error() const { return kind == TypeKind::Error; }
    bool is_integer() const { return (kind >= TypeKind::Bool && kind <= TypeKind::UnsignedInt64) || kind == TypeKind::Enum; }
    bool is_floating() const { return kind == TypeKind::Float || kind == TypeKind::Double || kind == TypeKind::LongDouble; }
    bool is_arithmetic() const { return is_integer() || is_floating(); }
    bool is_pointer() const { return kind == TypeKind::Pointer; }
    bool is_scalar() const { return is_arithmetic() || is_pointer() || kind == TypeKind::MemberPointer || kind == TypeKind::Segment; }
    bool is_class() const { return kind == TypeKind::Class; }
    bool is_function() const { return kind == TypeKind::Function; }
    bool is_dependent() const;      // it has a template's parameter in it
};

inline bool are_same(const Type* a, const Type* b) { return a == b || (a != nullptr && b != nullptr && a->itself() == b->itself()); }
inline bool operator==(const QualifiedType& a, const QualifiedType& b) { return are_same(a.type, b.type) && a.qualifiers == b.qualifiers; }

struct PointerType : Type {
    QualifiedType to;       // (the pointer's own const and volatile are on what has the pointer's type)
    explicit PointerType(QualifiedType t) : Type(TypeKind::Pointer), to(t) {}
    static bool is(TypeKind k) { return k == TypeKind::Pointer; }
};

struct ReferenceType : Type {
    QualifiedType to;
    explicit ReferenceType(QualifiedType t) : Type(TypeKind::Reference), to(t) {}
    static bool is(TypeKind k) { return k == TypeKind::Reference; }
};

struct MemberPointerType : Type {
    const Type* of = nullptr;   // the class, or a template's parameter
    QualifiedType to;           // a member's type, or a function's
    MemberPointerType(const Type* c, QualifiedType t) : Type(TypeKind::MemberPointer), of(c), to(t) {}
    static bool is(TypeKind k) { return k == TypeKind::MemberPointer; }
};

struct ArrayType : Type {
    QualifiedType element;
    std::optional<std::uint32_t> count;     // none: `int a[]`
    const Expression* bound = nullptr;      // one that a template's arguments give
    ArrayType(QualifiedType e, std::optional<std::uint32_t> n, const Expression* b = nullptr) : Type(TypeKind::Array), element(e), count(n), bound(b) {}
    static bool is(TypeKind k) { return k == TypeKind::Array; }
};

struct CallRules;       // (call_rules.hpp)

struct FunctionType;

// Whether the parameters of functions have the same const and volatile of their own, everywhere in two types that are else alike.
bool are_written_the_same(const Type* a, const Type* b);
bool take_the_same(const FunctionType& a, const FunctionType& b);

struct FunctionType : Type {
    QualifiedType result;
    std::vector<QualifiedType> parameters;  // as the function sees them: an array is a pointer by now
    std::vector<QualifiedType> written;     // C++: the same as they are written, with their own const, when that is something else; else empty
    bool has_prototype = true;              // false: `int f()` in C, or parameters named only
    bool variadic = false;                  // `...`
    Convention convention = Convention::Default;
    Distance distance = Distance::Default;  // _near or _far: how it is called
    bool is_interrupt = false;              // _interrupt: a call pushes the flags too, which its iret takes
    Qualifiers of_this;                     // a member function's `const`, `volatile`, and _near or _far for `this`
    bool throws_listed = false;             // `throw(...)` stands after it
    std::vector<QualifiedType> throws;
    bool record_as_in_c = false;            // C++, 16 bits: declared in extern "C", and what it gives back is a class: given back as C does
    std::uint8_t last_on_stack = 0;         // 16 bits, a _fastcall member function: its last arguments (`this`, and before it a place for the result) are
                                            // on the stack, and BX is for none of the others
    const CallRules* rules = nullptr;       // #pragma aux with a type's name
    FunctionType() : Type(TypeKind::Function) {}
    static bool is(TypeKind k) { return k == TypeKind::Function; }
};

struct ClassType : Type {
    ClassDeclaration* declaration = nullptr;    // its members and its layout
    explicit ClassType(ClassDeclaration* d) : Type(TypeKind::Class), declaration(d) {}
    static bool is(TypeKind k) { return k == TypeKind::Class; }
};

struct EnumType : Type {
    EnumDeclaration* declaration = nullptr;
    explicit EnumType(EnumDeclaration* d) : Type(TypeKind::Enum), declaration(d) {}
    static bool is(TypeKind k) { return k == TypeKind::Enum; }
};

struct TemplateParameterType : Type {
    const TemplateParameterDeclaration* declaration = nullptr;
    explicit TemplateParameterType(const TemplateParameterDeclaration* d) : Type(TypeKind::TemplateParameter), declaration(d) {}
    static bool is(TypeKind k) { return k == TypeKind::TemplateParameter; }
};

struct DependentType : Type {
    const Type* scope = nullptr;                    // T::name: T
    Name name = nullptr;
    const TemplateDeclaration* of = nullptr;        // List<T>: List
    std::vector<TemplateArgument*> arguments;
    DependentType() : Type(TypeKind::Dependent) {}
    static bool is(TypeKind k) { return k == TypeKind::Dependent; }
};

struct Layout {
    std::uint32_t size = 0;
    std::uint32_t alignment = 1;
};

// All types of a translation unit, each made once.
class TypeTable {
public:
    TypeTable(Arena& arena, const Target& target);
    TypeTable(const TypeTable&) = delete;
    TypeTable& operator=(const TypeTable&) = delete;

    // Error, Void, the numbers and Segment.
    const Type* basic(TypeKind kind) const;
    const PointerType* pointer_to(QualifiedType to);
    const ReferenceType* reference_to(QualifiedType to);
    const MemberPointerType* member_pointer(const Type* of, QualifiedType to);
    const ArrayType* array_of(QualifiedType element, std::optional<std::uint32_t> count, const Expression* bound = nullptr);
    const FunctionType* function(const FunctionType& like);
    const ClassType* class_type(ClassDeclaration* declaration);
    const EnumType* enum_type(EnumDeclaration* declaration);
    const TemplateParameterType* template_parameter(const TemplateParameterDeclaration* declaration);
    const DependentType* dependent(const DependentType& like);
    const Based* based(const Based& like);

    // The number of bytes; 0 for what has none yet (void, a function, a class that is only named, an array of unknown count).
    std::uint32_t size_of(QualifiedType t) const { return layout_of(t).size; }
    std::uint32_t alignment_of(QualifiedType t) const { return layout_of(t).alignment; }
    Layout layout_of(QualifiedType t) const;

    bool is_unsigned(const Type* t) const;      // (a plain char as /J has it; an enum as its numbers; false for what is no integer)
    const Type* size_type() const { return basic(TypeKind::UnsignedInt); }
    // What a pointer to `to` minus another gives: an int, a long for huge ones.
    const Type* difference_type(QualifiedType to) const;
    // The integer promotion: char, short and enum to int, unsigned short to unsigned int where int is no wider.
    const Type* promoted(const Type* t) const;
    // What two operands are both made before they are added, compared and so on.
    const Type* common(const Type* a, const Type* b) const;

    const Target& target() const { return target_; }

    // How pointers to members are made of the classes that none is made of yet: as the switches say, then as #pragma pointers_to_members does.
    MemberPointers member_pointers() const { return member_form_; }
    void set_member_pointers(MemberPointers form) { member_form_ = form; }
    // The classes that got their form that way since the last call.
    std::vector<const ClassDeclaration*> take_settled() { return std::exchange(settled_, {}); }

private:
    void settle(ClassDeclaration& c) const;

    using QualifiedKey = std::pair<const Type*, std::uint64_t>;
    QualifiedKey key(QualifiedType t) const;

    Arena& arena_;
    Target target_;
    MemberPointers member_form_ = target_.member_pointers;
    mutable std::vector<const ClassDeclaration*> settled_;      // (asking for a size settles it, too)
    std::vector<const Type*> basic_;
    std::map<QualifiedKey, const PointerType*> pointers_;
    std::map<QualifiedKey, const ReferenceType*> references_;
    std::map<std::pair<const Type*, QualifiedKey>, const MemberPointerType*> member_pointers_;
    std::map<std::pair<QualifiedKey, std::int64_t>, const ArrayType*> arrays_;
    std::multimap<const Type*, const FunctionType*> functions_;     // by their results
    std::map<const void*, const Type*> by_declaration_;
    std::vector<const DependentType*> dependents_;
    std::map<Based, const Based*> based_;
    std::map<const Based*, std::uint32_t> based_number_;
};

// How C writes it: `const char _far *`, `int (*)(int)`; with a name, its declaration.
std::string text_of(QualifiedType t, std::string_view name = {});

}  // namespace cb::build::front
