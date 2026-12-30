// The linker names of C++ (see names.hpp).
#include "build/front/cplusplus/names.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace cb::build::front::cplusplus::decorated {

Part::Part(std::string name) : text(std::move(name)) {}
Part::Part(const char* name) : text(name) {}
Part::Part(Local in) : local(std::move(in)) {}
Part::Part(std::string name, std::vector<TemplateArgument> given)
    : text(std::move(name)), arguments(std::move(given)) {}
bool Part::operator==(const Part& other) const {
    return text == other.text && arguments == other.arguments && local == other.local;
}

bool TemplateArgument::operator==(const TemplateArgument& other) const {
    const auto* a = std::get_if<TypeRef>(&value);
    const auto* b = std::get_if<TypeRef>(&other.value);
    return a != nullptr && b != nullptr ? same(*a, *b) : value == other.value;
}

namespace {

bool same_function(const FunctionType& a, const FunctionType& b) {
    return same(a.result, b.result) && a.open_ended == b.open_ended && a.convention == b.convention &&
           a.reach == b.reach && a.self == b.self && a.self_reach == b.self_reach &&
           std::equal(a.parameters.begin(), a.parameters.end(), b.parameters.begin(), b.parameters.end(), same);
}

} // namespace

bool same(const TypeRef& a, const TypeRef& b) {
    if (a == b) return true;
    if (!a || !b || a->kind != b->kind || a->qualifiers != b->qualifiers || a->reach != b->reach || a->base != b->base)
        return false;
    switch (a->kind) {
    case Type::Kind::Basic: return a->basic == b->basic;
    case Type::Kind::Named: return a->tag == b->tag && a->name == b->name;
    case Type::Kind::Pointer:
    case Type::Kind::Reference: return same(a->to, b->to);
    case Type::Kind::Array: return a->count == b->count && same(a->to, b->to);
    case Type::Kind::Function: return same_function(a->function, b->function);
    case Type::Kind::MemberPointer: return a->name == b->name && same(a->to, b->to);
    }
    return false;
}

namespace make {

namespace {
TypeRef keep(Type type) {
    return std::make_shared<const Type>(std::move(type));
}
} // namespace

TypeRef basic(Basic of, Qualifiers qualifiers, Reach reach) {
    return keep({.kind = Type::Kind::Basic, .qualifiers = qualifiers, .reach = reach, .basic = of});
}
TypeRef named(Tag tag, Name name, Qualifiers qualifiers, Reach reach) {
    return keep(
        {.kind = Type::Kind::Named, .qualifiers = qualifiers, .reach = reach, .tag = tag, .name = std::move(name)});
}
TypeRef pointer(TypeRef to, Qualifiers qualifiers, Reach reach) {
    return keep(
        {.kind = Type::Kind::Pointer, .qualifiers = qualifiers, .reach = reach, .name = {}, .to = std::move(to)});
}
TypeRef based(TypeRef type, Base base) {
    Type t = *type;
    t.base = std::move(base);
    return keep(std::move(t));
}
TypeRef reference(TypeRef to) {
    return keep({.kind = Type::Kind::Reference, .name = {}, .to = std::move(to)});
}
TypeRef array(TypeRef of, std::int64_t count, Qualifiers qualifiers) {
    const Reach reach = of->reach;
    return keep({.kind = Type::Kind::Array,
                 .qualifiers = qualifiers,
                 .reach = reach,
                 .name = {},
                 .to = std::move(of),
                 .count = count});
}
TypeRef function(FunctionType type) {
    return keep({.kind = Type::Kind::Function, .name = {}, .to = {}, .function = std::move(type)});
}
TypeRef member_pointer(Name owner, TypeRef to, Qualifiers qualifiers) {
    return keep(
        {.kind = Type::Kind::MemberPointer, .qualifiers = qualifiers, .name = std::move(owner), .to = std::move(to)});
}

} // namespace make

namespace {

char later(char letter, int by) {
    return static_cast<char>(letter + by);
}

// A, B, C, D for plain, const, volatile and both, four further on for what is far and eight for what is huge.
int qualified(Qualifiers q) {
    return (q.constant ? 1 : 0) + (q.changing ? 2 : 0);
}
char place_letter(Qualifiers q, Reach reach) {
    return later('A', qualified(q) + 4 * static_cast<int>(reach));
}

// 1 to 10 are a digit, one less; others are written in sixteens with the letters A to P. A negative one has a ? before
// it.
std::string number(std::int64_t value) {
    if (value < 0) return "?" + number(-value);
    if (value >= 1 && value <= 10) return std::string(1, later('0', static_cast<int>(value - 1)));
    std::string digits;
    do digits.insert(digits.begin(), later('A', static_cast<int>(value % 16)));
    while ((value /= 16) != 0);
    return digits + "@";
}

std::string basic_code(Basic basic) {
    switch (basic) {
    case Basic::Void: return "X";
    case Basic::Char: return "D";
    case Basic::SignedChar: return "C";
    case Basic::UnsignedChar: return "E";
    case Basic::Short: return "F";
    case Basic::UnsignedShort: return "G";
    case Basic::Int: return "H";
    case Basic::UnsignedInt: return "I";
    case Basic::Long: return "J";
    case Basic::UnsignedLong: return "K";
    case Basic::Int64: return "_J";
    case Basic::UnsignedInt64: return "_K";
    case Basic::Float: return "M";
    case Basic::Double: return "N";
    case Basic::LongDouble: return "O";
    case Basic::Segment: return "L";
    case Basic::Bool: return "_N";
    }
    return {};
}

char convention_code(Convention convention) {
    constexpr std::array<char, 5> kCodes = {'A', 'C', 'E', 'G', 'I'};
    return kCodes[static_cast<std::size_t>(convention)];
}

std::string_view special_code(Special special) {
    switch (special) {
    case Special::None: return "";
    case Special::Constructor: return "0";
    case Special::Destructor: return "1";
    case Special::New: return "2";
    case Special::Delete: return "3";
    case Special::Assign: return "4";
    case Special::ShiftRight: return "5";
    case Special::ShiftLeft: return "6";
    case Special::Not: return "7";
    case Special::Equal: return "8";
    case Special::Unequal: return "9";
    case Special::Index: return "A";
    case Special::Conversion: return "B";
    case Special::Arrow: return "C";
    case Special::Star: return "D";
    case Special::Increment: return "E";
    case Special::Decrement: return "F";
    case Special::Minus: return "G";
    case Special::Plus: return "H";
    case Special::Ampersand: return "I";
    case Special::ArrowStar: return "J";
    case Special::Divide: return "K";
    case Special::Remainder: return "L";
    case Special::Less: return "M";
    case Special::LessEqual: return "N";
    case Special::Greater: return "O";
    case Special::GreaterEqual: return "P";
    case Special::Comma: return "Q";
    case Special::Call: return "R";
    case Special::Complement: return "S";
    case Special::Xor: return "T";
    case Special::Or: return "U";
    case Special::AndAnd: return "V";
    case Special::OrOr: return "W";
    case Special::StarAssign: return "X";
    case Special::PlusAssign: return "Y";
    case Special::MinusAssign: return "Z";
    case Special::DivideAssign: return "_0";
    case Special::RemainderAssign: return "_1";
    case Special::ShiftRightAssign: return "_2";
    case Special::ShiftLeftAssign: return "_3";
    case Special::AndAssign: return "_4";
    case Special::OrAssign: return "_5";
    case Special::XorAssign: return "_6";
    case Special::VirtualBaseDestructor: return "_D";
    case Special::VectorDeletingDestructor: return "_E";
    case Special::ScalarDeletingDestructor: return "_G";
    case Special::VectorConstructorIterator: return "_H";
    case Special::VectorDestructorIterator: return "_I";
    case Special::CopyConstructorClosure: return "_O";
    case Special::DefaultConstructorClosure: return "_F";
    case Special::SafeVectorConstructorIterator: return "_L";
    case Special::SafeVectorDestructorIterator: return "_M";
    }
    return {};
}

// One linker name being written. The first ten names in it, and the first ten types of arguments longer than a letter,
// are written once and are a digit after.
class Writer {
public:
    explicit Writer(Compiler compiler) : compiler_(compiler) {}

    std::string out;

    void part(const Part& p) {
        if (p.local) {
            out += "?" + number(p.local->block + 1) + "?" + p.local->function;
            return;
        }
        std::string text = p.text;
        if (!p.arguments.empty()) {
            Writer inside(compiler_); // (its names and types are counted on their own)
            inside.out = "?$";
            inside.part(p.text);
            for (const TemplateArgument& a : p.arguments) inside.template_argument(a);
            text = std::move(inside.out);
        }
        if (const auto known = std::find(names_.begin(), names_.end(), text); known != names_.end()) {
            out += later('0', static_cast<int>(known - names_.begin()));
            return;
        }
        if (names_.size() < kKept) names_.push_back(text);
        out += text + "@";
    }

    // `name` from the innermost part out, and the @ that ends it.
    void name(const Name& name) {
        for (auto p = name.rbegin(); p != name.rend(); ++p) part(*p);
        out += "@";
    }

    // A type and what is said of the thing itself where it is a pointer.
    void type(const Type& t) {
        switch (t.kind) {
        case Type::Kind::Basic: out += basic_code(t.basic); return;
        case Type::Kind::Named: named(t); return;
        case Type::Kind::Pointer: pointer(later('P', qualified(t.qualifiers)), t); return;
        case Type::Kind::Reference: pointer(later('A', qualified(t.qualifiers)), t); return;
        case Type::Kind::MemberPointer: member_pointer(t); return;
        case Type::Kind::Array: dimensions(t); return;
        case Type::Kind::Function: function(t.function, false); return;
        }
    }

    // What a function gives back, or a type kept by name: a class, an enum and anything qualified says so.
    void result(const Type& t) {
        const bool pointer_like = t.kind != Type::Kind::Basic && t.kind != Type::Kind::Named;
        if (!pointer_like && (t.kind == Type::Kind::Named || t.qualifiers.any())) {
            out += "?";
            place(t);
        }
        type(t);
    }

    // An array or a function that stands by itself, in a template's arguments or a type kept by name, says that it is no pointer.
    void mark(const Type& t) {
        if (t.kind == Type::Kind::Array) out += "$$B";
        if (t.kind == Type::Kind::Function) out += t.function.reach == Reach::Near ? "$$A6" : "$$A7";
    }

    void function(const FunctionType& f, bool member) {
        if (member) out += place_letter(f.self, f.self_reach);
        out += convention_code(f.convention);
        if (f.result)
            result(*f.result);
        else
            out += "@";
        for (const TypeRef& p : f.parameters) parameter(p);
        if (f.open_ended)
            out += "Z";
        else
            out += f.parameters.empty() ? "X" : "@";
        out += "Z"; // (what it may throw: never said)
    }

    // What a variable's name says after its type: where it lies, or where what it points to lies.
    void data(const Type& t) {
        switch (t.kind) {
        case Type::Kind::Pointer:
        case Type::Kind::Reference:
            type(t);
            pointed(*t.to);
            return;
        case Type::Kind::MemberPointer: {
            type(t);
            const bool far_function = t.to->kind == Type::Kind::Function && t.to->function.reach != Reach::Near;
            out += later('Q', far_function ? 4 : t.to->kind == Type::Kind::Function ? 0 : qualified(t.to->qualifiers));
            name(t.name);
            return;
        }
        case Type::Kind::Array: {
            const Type element = array_element(t);
            out += compiler_ == Compiler::Visual40 ? "P" : "Q";
            pointed(element);
            type(element);
            pointed(element);
            return;
        }
        default: type(t); place(t);
        }
    }

private:
    static constexpr std::size_t kKept = 10;

    // Where a thing lies. A based one has letters of its own, and says what it is counted from: 2.0 does not name the
    // pointer, and in 16-bit code there is another digit for it.
    void place(const Type& t) {
        if (!t.base) {
            out += place_letter(t.qualifiers, t.reach);
            return;
        }
        out += later('M', qualified(t.qualifiers));
        switch (t.base->kind) {
        case Base::Kind::Void: out += "0"; return;
        case Base::Kind::Self: out += "1"; return;
        case Base::Kind::SegmentOf: out += "6"; return;
        case Base::Kind::Segment:
            out += "7";
            for (const Part& p : t.base->name) part(p);
            return;
        case Base::Kind::NearPointer: out += "2"; return;
        case Base::Kind::Address: out += "8"; return;
        case Base::Kind::Number: return;
        case Base::Kind::Pointer:
            out += compiler_ == Compiler::Visual152 ? "3" : "2";
            if (compiler_ == Compiler::Visual40) name(t.base->name);
            return;
        }
    }
    void pointed(const Type& to) {
        if (to.kind == Type::Kind::Function)
            out += to.function.reach == Reach::Near ? "A" : "E";
        else
            place(to);
    }

    // An array that is a variable is written as a pointer to its elements. (1.52c forgets that pointers in one are
    // const)
    Type array_element(const Type& array) const {
        Type element = *array.to;
        const bool pointer_like = element.kind == Type::Kind::Pointer || element.kind == Type::Kind::MemberPointer;
        if (compiler_ == Compiler::Visual152 && pointer_like) element.qualifiers = {};
        return element;
    }

    void named(const Type& t) {
        switch (t.tag) {
        case Tag::Union: out += "T"; break;
        case Tag::Struct: out += "U"; break;
        case Tag::Class: out += "V"; break;
        case Tag::Enum: out += "W4"; break; // (an int)
        }
        name(t.name);
    }

    void pointer(char letter, const Type& t) {
        out += letter;
        if (t.to->kind == Type::Kind::Function) {
            out += t.to->function.reach == Reach::Near ? "6" : "7";
            function(t.to->function, false);
            return;
        }
        place(*t.to);
        type(*t.to);
    }

    void member_pointer(const Type& t) {
        out += later('P', qualified(t.qualifiers));
        if (t.to->kind == Type::Kind::Function) {
            out += t.to->function.reach == Reach::Near ? "8" : "9";
            name(t.name);
            function(t.to->function,
                     compiler_ == Compiler::Visual40); // (the others do not say what a member may do with its object)
            return;
        }
        out += later('Q', qualified(t.to->qualifiers));
        name(t.name);
        type(*t.to);
    }

    // An array behind a pointer: how many dimensions, each, and what the elements are.
    void dimensions(const Type& t) {
        std::string sizes;
        std::int64_t count = 0;
        const Type* element = &t;
        for (; element->kind == Type::Kind::Array; element = element->to.get(), ++count)
            sizes += number(element->count);
        out += "Y" + number(count) + sizes;
        type(*element);
    }

    // An array argument is a const pointer to its elements, a function one a pointer to it. A const number is a number,
    // but not the same type.
    void parameter(const TypeRef& p) {
        std::size_t from = out.size();
        const auto known = std::find_if(types_.begin(), types_.end(),
                                        [&](const TypeRef& before) { return same(identity(before), identity(p)); });
        if (known != types_.end()) {
            out += later('0', static_cast<int>(known - types_.begin()));
            return;
        }
        if (p->kind == Type::Kind::Array) {
            out += "Q";
            pointed(*p->to);
            type(*p->to);
        } else if (p->kind == Type::Kind::Function) {
            type(*make::pointer(p));
        } else {
            type(*p);
        }
        if (out.size() - from > 1 && types_.size() < kKept) types_.push_back(p);
    }

    // What an argument's type is compared by. 4.0 does not mind how many elements an array has; the others take a
    // function for the pointer to it.
    TypeRef identity(const TypeRef& p) const {
        if (compiler_ == Compiler::Visual40 && p->kind == Type::Kind::Array)
            return make::array(p->to, 0, p->qualifiers);
        if (compiler_ != Compiler::Visual40 && p->kind == Type::Kind::Function) return make::pointer(p);
        return p;
    }

    void template_argument(const TemplateArgument& a) {
        if (const auto* t = std::get_if<TypeRef>(&a.value)) {
            mark(**t);
            type(**t);
        } else if (const auto* n = std::get_if<std::int64_t>(&a.value)) {
            out += "$0" + number(static_cast<std::int32_t>(*n)); // (0xFFFFFFFF is -1)
        } else {
            out += "$1" + std::get<Address>(a.value).symbol;
        }
    }

    Compiler compiler_;
    std::vector<std::string> names_;
    std::vector<TypeRef> types_;
};

// Private, protected and public are eight letters apart; a far function's letter is the next one.
char member_letter(const Member& member, bool thunk, bool far_call) {
    const int kind = thunk ? 6 : member.kind == Member::Kind::Static ? 2 : member.kind == Member::Kind::Virtual ? 4 : 0;
    return later('A', 8 * static_cast<int>(member.access) + kind + (far_call ? 1 : 0));
}

std::string table_name(std::string_view code, char digit, const Name& owner, const std::vector<Name>& path,
                       Compiler compiler, Reach reach) {
    Writer w(compiler);
    w.out = "??_" + std::string(code);
    w.name(owner);
    w.out += digit;
    w.out += place_letter({.constant = true}, reach);
    for (const Name& base : path) w.name(base);
    w.out += "@";
    return w.out;
}

std::string class_record(std::string_view code, const Name& owner) {
    Writer w(Compiler::Visual40);
    w.out = "??_" + std::string(code);
    w.name(owner);
    return w.out + "8";
}

// A name as it is written in the source: N::A.
std::string written(const Name& name) {
    std::string out;
    for (const Part& p : name) out += (out.empty() ? "" : "::") + p.text;
    return out;
}

std::string type_text(const TypeRef& type, Compiler compiler) {
    Writer w(compiler);
    w.mark(*type);
    w.result(*type);
    return w.out;
}

} // namespace

std::string function_name(const Function& f, Compiler compiler) {
    Writer w(compiler);
    w.out = "?";
    if (f.special != Special::None) w.out += "?" + std::string(special_code(f.special));
    w.name(f.name);
    const bool far_call = f.type.reach != Reach::Near;
    if (!f.member) {
        w.out += far_call ? "Z" : "Y";
    } else if (f.thunk && f.thunk->displacement) {
        w.out += "$" + std::string(1, later('0', 2 * static_cast<int>(f.member->access) + (far_call ? 1 : 0)));
        w.out += number(static_cast<std::uint32_t>(*f.thunk->displacement)) +
                 number(static_cast<std::uint32_t>(f.thunk->by));
    } else {
        w.out += member_letter(*f.member, f.thunk.has_value(), far_call);
        if (f.thunk) w.out += number(static_cast<std::uint32_t>(f.thunk->by));
    }
    w.function(f.type, f.member && f.member->kind != Member::Kind::Static);
    return w.out;
}

std::string data_name(const Data& data, Compiler compiler) {
    Writer w(compiler);
    w.out = "?";
    w.name(data.name);
    if (data.kind == Data::Kind::LocalOfC) return w.out + "9";
    w.out += later('0', static_cast<int>(data.kind));
    w.data(*data.type);
    return w.out;
}

std::string c_function_part(std::string_view name) {
    return "?" + std::string(name) + "@@9";
}

std::string c_name(std::string_view name, Compiler compiler, Convention convention, std::uint32_t bytes) {
    const std::string text(name);
    if (compiler == Compiler::Visual152) {
        if (convention == Convention::Fastcall) return "@" + text;
        if (convention != Convention::Pascal && convention != Convention::Stdcall) return "_" + text;
        std::string upper = text;
        std::transform(upper.begin(), upper.end(), upper.begin(),
                       [](char c) { return c >= 'a' && c <= 'z' ? later(c, 'A' - 'a') : c; });
        return upper;
    }
    if (convention == Convention::Stdcall) return "_" + text + "@" + std::to_string(bytes);
    if (convention == Convention::Fastcall) return "@" + text + "@" + std::to_string(bytes);
    return "_" + text;
}

std::string virtual_table_name(const Name& owner, const std::vector<Name>& path, Compiler compiler, Reach reach) {
    return table_name("7", '6', owner, path, compiler, reach);
}
std::string virtual_base_table_name(const Name& owner, const std::vector<Name>& path, Compiler compiler, Reach reach) {
    return table_name("8", '7', owner, path, compiler, reach);
}

std::string virtual_call_name(std::uint32_t offset, bool far_call, bool far_self, bool far_table) {
    return "??_9@$B" + number(offset) + later('A', (far_call ? 4 : 0) + (far_self ? 2 : 0) + (far_table ? 1 : 0));
}

std::string kept_type_name(const TypeRef& type, Compiler compiler) {
    return "." + type_text(type, compiler);
}

std::string type_descriptor_name(const TypeRef& type, Compiler compiler) {
    if (compiler == Compiler::Visual40) return "??_R0" + type_text(type, compiler) + "@8";
    return "_" + kept_type_name(type, compiler);
}

std::string base_class_descriptor_name(const Name& base, const BasePlace& place, std::uint32_t attributes) {
    return class_record("R1" + number(place.member) + number(place.table) + number(place.entry) + number(attributes),
                        base);
}
std::string base_class_array_name(const Name& owner) {
    return class_record("R2", owner);
}
std::string class_hierarchy_name(const Name& owner) {
    return class_record("R3", owner);
}
std::string object_locator_name(const Name& owner, const std::vector<Name>& path) {
    return table_name("R4", '6', owner, path, Compiler::Visual40, Reach::Near);
}

std::string catchable_type_name(const TypeRef& type, std::uint32_t size, const BasePlace& place, Copying copying,
                                Compiler compiler) {
    std::string out = "__CT" + (compiler == Compiler::Visual40 ? type_descriptor_name(type, compiler)
                                                               : kept_type_name(type, compiler));
    if (copying == Copying::Closure) out += "__copy_ctor_closure";
    if (copying == Copying::Constructor) out += written(type->name) + "::" + type->name.back().text;
    out += std::to_string(size);
    if (place.table >= 0)
        out += std::to_string(place.member) + std::to_string(place.table) + std::to_string(place.entry);
    else if (place.member != 0)
        out += std::to_string(place.member);
    return out;
}

std::string catchable_types_name(const TypeRef& thrown, std::size_t count, Compiler compiler) {
    return "__CTA" + std::to_string(count) + (compiler == Compiler::Visual40 ? "" : ".") + type_text(thrown, compiler);
}

std::string throw_record_name(const TypeRef& thrown, std::size_t count, Qualifiers pointed_to, Compiler compiler) {
    return "__TI" + std::to_string(count) + (pointed_to.constant ? "C" : "") + (pointed_to.changing ? "V" : "") +
           (compiler == Compiler::Visual40 ? "" : ".") + type_text(thrown, compiler);
}

} // namespace cb::build::front::cplusplus::decorated
