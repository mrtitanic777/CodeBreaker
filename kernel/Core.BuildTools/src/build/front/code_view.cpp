#include "build/front/code_view_record.hpp"

#include <algorithm>
#include <utility>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front {
namespace {

// The kinds of symbols. Those with an address are there for 16 and for 32 bits.
enum Symbol : unsigned {
    kCompile = 0x0001, kRegister = 0x0002, kConstant = 0x0003, kUserType = 0x0004, kEnd = 0x0006, kObjectName = 0x0009,
    kInFrame = 0x00, kStatic = 0x01, kGlobal = 0x02, kStaticFunction = 0x04, kGlobalFunction = 0x05, kBlock = 0x07, kStaticOfThread = 0x0E, kGlobalOfThread = 0x0F,
    k16 = 0x0100, k32 = 0x0200,
};

const VariableDeclaration* variable_of(const Expression* e) {
    while (e != nullptr) {
        if (const auto* n = as<ReferenceExpression>(e)) return as<VariableDeclaration>(n->declaration);
        const auto* c = as<CastExpression>(e);
        e = c != nullptr ? c->operand : nullptr;
    }
    return nullptr;
}

std::string without_key(std::string name) {
    for (const std::string_view key : {"struct ", "class ", "union ", "enum "})
        if (name.starts_with(key)) name.erase(0, key.size());
    return name;
}

}  // namespace

CodeView::CodeView(const Unit& unit, std::string_view object, std::function<int(const std::string&)> section_of)
    : unit_(unit), is_16_(unit.target.is_16()), section_of_(std::move(section_of)) {
    for (const Declaration* d : unit.file_scope->all())
        if (const auto* t = as<TypedefDeclaration>(d); t != nullptr && t->type->is_class())
            if (const auto* c = static_cast<const ClassType*>(t->type.type)->declaration; !has_name(*c)) given_names_.emplace(c, t->name);
    add(Record(kObjectName).dword(0).name(object));
}

// ---- symbols

void CodeView::add(const Record& r) {
    symbols_.bytes.push_back(static_cast<std::uint8_t>(r.bytes.size() & 0xFF));
    symbols_.bytes.push_back(static_cast<std::uint8_t>(r.bytes.size() >> 8));
    symbols_.bytes.insert(symbols_.bytes.end(), r.bytes.begin(), r.bytes.end());
}

// The next bytes of a record that is written next: an address, the segment behind the offset.
void CodeView::place(Record& r, int symbol, std::uint32_t plus) {
    using Kind = ObjectFile::Reference::Kind;
    const auto at = static_cast<std::uint32_t>(symbols_.bytes.size() + 2 + r.bytes.size());
    if (is_16_ || unit_.target.in_omf) {        // (OMF has one place for both)
        symbols_.references.push_back({at, Kind::FarPointer, symbol, -1});
    } else {
        symbols_.references.push_back({at, Kind::SectionOffset, symbol, -1});
        symbols_.references.push_back({at + 4, Kind::SectionIndex, symbol, -1});
    }
    r.offset(plus, is_16_).word(0);
}

void CodeView::data(const VariableDeclaration& v, int symbol) {
    if (!has_name(v)) return;
    const bool is_static = v.storage == Storage::Static;
    Record r((is_16_ ? k16 : k32) + (v.attributes.is_thread ? is_static ? kStaticOfThread : kGlobalOfThread : is_static ? kStatic : kGlobal));
    const Index t = type_of(v);
    place(r, symbol, 0);
    r.word(t).name(*v.name);
    add(r);
}

void CodeView::variable(const VariableDeclaration& v, int symbol) { data(v, symbol); }

// As C++ has it, when the variable or function was made C since.
CodeView::Index CodeView::type_of(const ValueDeclaration& d) {
    if (const auto* p = as<ParameterDeclaration>(&d); p != nullptr && is_written(d) && *d.name == "this" && d.type->is_pointer()) return this_pointer(static_cast<const PointerType*>(d.type.type)->to);
    return type(d.in_cpp.type != nullptr ? d.in_cpp : d.type);
}

std::string CodeView::name_of(const FunctionDeclaration& f) const {
    if (f.of == nullptr) return *f.name;
    const std::string own = name_of(*f.of), of = whole_name(*f.of, own);
    switch (f.special) {
    case SpecialMember::Constructor: return of + "::" + own;
    case SpecialMember::Destructor: return of + "::~" + own;
    default: return of + "::" + member_name(f);
    }
}

void CodeView::function(const Function& f) {
    const FunctionDeclaration& d = *f.declaration;
    if (!is_written(d)) return;         // (made by the compiler: a destructor that deletes, a way into another one)
    for (const Variable& v : f.variables) places_.emplace(v.declaration, v.place);
    const Index t = function_type(*d.type_in_source(), d.name, d.of != nullptr ? &d : nullptr);
    Record r((is_16_ ? k16 : k32) + (d.storage == Storage::Static ? kStaticFunction : kGlobalFunction));
    r.dword(0).dword(0).dword(0);       // (the linker's: what is around it, its end, the next one)
    r.offset(f.size, is_16_).offset(f.body, is_16_).offset(f.end, is_16_);
    place(r, f.symbol, 0);
    constexpr unsigned kReturnsFar = 4;
    const bool is_far = is_16_ && unit_.target.of_code(d.function_type()->distance) == Distance::Far;
    r.word(t).byte(is_far ? kReturnsFar : 0).name(name_of(d));
    add(r);
    block(f, 0);
    add(Record(kEnd));
    places_.clear();
}

// The variables of a block and the blocks in it.
void CodeView::block(const Function& f, std::size_t number) {
    const auto is_here = [&](const VariableDeclaration& v) {
        const auto own = std::ranges::find(f.blocks, static_cast<const Scope*>(v.scope), &Block::scope);
        return (own == f.blocks.end() ? 0 : static_cast<std::size_t>(own - f.blocks.begin())) == number;
    };
    for (const Variable& v : f.variables) {
        const VariableDeclaration& d = *v.declaration;
        if (!is_written(d) || !is_here(d)) continue;
        const Index t = type_of(d);
        if (v.place.kind == Place::Kind::Frame) {
            add(Record((is_16_ ? k16 : k32) + kInFrame).offset(static_cast<std::uint32_t>(v.place.at), is_16_).word(t).name(*d.name));
            continue;
        }
        // (AL, CL, DL, BL are 1 to 4, AX to DI 9 to 16, EAX to EDI 17 to 24)
        const int at = v.place.at;
        const unsigned first = unit_.types.size_of(d.type) == 1 && at < 4 ? 1 : is_16_ ? 9 : 17;
        add(Record(kRegister).word(t).word(first + static_cast<unsigned>(at)).name(*d.name));
    }
    for (const Static& s : f.statics)
        if (is_here(*s.declaration)) data(*s.declaration, s.symbol);
    for (std::size_t i = 1; i < f.blocks.size(); ++i) {
        const Block& b = f.blocks[i];
        if (b.outer != static_cast<int>(number)) continue;
        Record r((is_16_ ? k16 : k32) + kBlock);
        r.dword(0).dword(0).offset(b.end - b.begin, is_16_);
        place(r, f.symbol, b.begin);
        add(r.name(""));
        block(f, i);
        add(Record(kEnd));
    }
}

CodeView::Parts CodeView::finish() {
    // The names of types: what a typedef of a header stands for is not described for its sake.
    only_known_ = true;
    for (const Declaration* d : unit_.file_scope->all())
        if (const auto* t = as<TypedefDeclaration>(d); t != nullptr && has_name(*t))
            if (const Index known = type(t->type); known != kNoType) add(Record(kUserType).word(known).name(*t->name));
    only_known_ = false;
    for (const auto& [c, t] : records_)
        if (has_name(*c) && c->is_defined) add(Record(kUserType).word(t).name(whole_name(*c, name_of(*c))));
    for (const auto& [e, t] : enumerations_) {
        if (has_name(*e)) add(Record(kUserType).word(t).name(whole_name(*e, name_of(*e))));
        if (e->scope == nullptr || e->scope->kind() != ScopeKind::Class)
            for (const EnumeratorDeclaration* one : e->enumerators) add(Record(kConstant).word(t).signed_number(one->value).name(*one->name));
    }

    const Target& target = unit_.target;
    // (1: 8086, 2: 80286 and so on; an 80486 when nothing is said for 32 bits)
    const unsigned processor = target.processor != 0 ? static_cast<unsigned>(target.processor) : is_16_ ? 1 : 4;
    unsigned model = target.is_cpp() ? 1 : 0;       // the language, then how floating point is done and which distances data and code have
    if (is_16_) {
        const auto distance = [](Distance d) { return d == Distance::Huge ? 2U : d == Distance::Far ? 1U : 0U; };
        const unsigned floats = target.floats == Target::Floats::Emulated ? 1 : target.floats == Target::Floats::Inline ? 0 : 2;
        model |= floats << 11 | distance(target.of_data(Distance::Default)) << 13 | distance(target.of_code(Distance::Default)) << 16;
    }
    add(Record(kCompile).byte(processor).byte(model).byte(model >> 8).byte(model >> 16).name("CodeBreaker C"));

    Parts out;
    out.symbols = std::move(symbols_);
    for (std::size_t i = 0; i < types_.size(); ++i) {
        const std::vector<std::uint8_t>& t = types_[i];
        const std::size_t start = out.types.bytes.size() + 2;
        out.types.bytes.push_back(static_cast<std::uint8_t>(t.size() & 0xFF));
        out.types.bytes.push_back(static_cast<std::uint8_t>(t.size() >> 8));
        out.types.bytes.insert(out.types.bytes.end(), t.begin(), t.end());
        if (const auto s = segments_.find(i); s != segments_.end())
            out.types.references.push_back({static_cast<std::uint32_t>(start + kPlaceOfSegment), is_16_ || unit_.target.in_omf ? ObjectFile::Reference::Kind::Segment : ObjectFile::Reference::Kind::SectionIndex, -1, s->second});
    }
    // Both begin with the version of what they hold.
    constexpr std::uint8_t kVersion[] = {1, 0, 0, 0};
    for (Part* p : {&out.symbols, &out.types}) {
        p->bytes.insert(p->bytes.begin(), std::begin(kVersion), std::end(kVersion));
        for (ObjectFile::Reference& r : p->references) r.at += sizeof kVersion;
    }
    return out;
}

// ---- types

std::size_t CodeView::reserve() {
    types_.emplace_back();
    return types_.size() - 1;
}

CodeView::Index CodeView::fill(std::size_t number, Record r) {
    types_[number] = std::move(r.fill_up(2).bytes);
    return static_cast<Index>(kFirstOwn + number);
}

// A type is there once.
CodeView::Index CodeView::made(Record r) {
    constexpr std::size_t kMost = 0xFFFF - kFirstOwn;
    r.fill_up(2);
    if (const auto known = known_.find(r.bytes); known != known_.end()) return known->second;
    if (only_known_ || types_.size() >= kMost) return kNoType;
    const Index n = fill(reserve(), r);
    known_.emplace(std::move(r.bytes), n);
    return n;
}

// Those with a number of their own; else 0.
CodeView::Index CodeView::number_of(const Type* t) const {
    switch (t->kind) {
    case TypeKind::Void: return kVoid;
    case TypeKind::Segment: return kSegmentType;
    case TypeKind::Bool: return 0x30;
    case TypeKind::Char: case TypeKind::SignedChar: return 0x70;
    case TypeKind::UnsignedChar: return 0x20;
    case TypeKind::Short: return kShort;
    case TypeKind::UnsignedShort: return 0x21;
    case TypeKind::Enum:
        if (unit_.target.is_cpp()) return kNoType;      // (a type of its own; in C it is an int)
        return is_16_ ? 0x72 : 0x74;
    case TypeKind::Int: return is_16_ ? 0x72 : 0x74;
    case TypeKind::UnsignedInt: return is_16_ ? 0x73 : 0x75;
    case TypeKind::Long: return 0x12;
    case TypeKind::UnsignedLong: return 0x22;
    case TypeKind::Int64: return 0x76;
    case TypeKind::UnsignedInt64: return 0x77;
    case TypeKind::Float: return 0x40;
    case TypeKind::Double: return 0x41;
    case TypeKind::LongDouble: return unit_.types.size_of(t) == 10 ? 0x42 : 0x41;
    default: return kNoType;
    }
}

CodeView::Index CodeView::modified(Index t, const Qualifiers& q) {
    if (t == kNoType || (!q.is_const && !q.is_volatile)) return t;
    return made(Record(kModifier).word((q.is_const ? 1U : 0U) | (q.is_volatile ? 2U : 0U)).word(t));
}

CodeView::Index CodeView::type(QualifiedType t) {
    switch (t->kind) {
    // (a pointer's own const is left out, as Microsoft's compiler does)
    case TypeKind::Pointer: return pointer(static_cast<const PointerType*>(t.type)->to, 0, nullptr);
    case TypeKind::Reference: return pointer(static_cast<const ReferenceType*>(t.type)->to, kReferenceMode, nullptr);
    case TypeKind::MemberPointer: {
        const auto* m = static_cast<const MemberPointerType*>(t.type);
        return pointer(m->to, m->to->is_function() ? kMemberFunctionMode : kMemberMode, m->of);
    }
    case TypeKind::Array: return array(t);
    case TypeKind::Function: return function_type(*static_cast<const FunctionType*>(t.type), nullptr, nullptr);
    case TypeKind::Enum:
        if (!unit_.target.is_cpp()) return modified(number_of(t.type), t.qualifiers);
        return modified(enumeration(*static_cast<const EnumType*>(t.type)->declaration), t.qualifiers);
    case TypeKind::Class: return modified(record(*static_cast<const ClassType*>(t.type)->declaration), t.qualifiers);
    default: return modified(number_of(t.type), t.qualifiers);
    }
}

// `mode`: 0, a reference's, or that of a pointer to a member.
CodeView::Index CodeView::pointer(QualifiedType to, unsigned mode, const Type* member_of) {
    const Target& target = unit_.target;
    const Distance distance = to->is_function() ? target.of_code(static_cast<const FunctionType*>(to.type)->distance) : target.of_data(to.qualifiers.distance);
    const unsigned how = !is_16_ || distance == Distance::Near32 ? kNear32 : distance == Distance::Huge ? kHuge16 : distance == Distance::Far ? kFar16 : kNear16;
    // (what it leads to has no const when it has a number of its own, nor when it is a pointer)
    const Index own = number_of(to.type);
    const Index t = own != kNoType ? own : mode == kMemberFunctionMode ? function_type(*static_cast<const FunctionType*>(to.type), nullptr, nullptr, true) : type(to);
    if (t == kNoType) return kNoType;
    if (to.qualifiers.based != nullptr && is_16_)
        if (const auto b = based(t, *to.qualifiers.based)) return *b;
    if (mode == 0 && own != kNoType && own != kSegmentType) return static_cast<Index>((is_16_ ? kFirstPointer * (how + 1) : 4 * kFirstPointer) | own);
    Record r(kPointer);
    r.word(how | mode << 5).word(t);
    if (member_of != nullptr) r.word(member_of->is_class() ? type(member_of) : kNoType).word(0);
    return made(std::move(r));
}

// One of 16 bits that is based on something; none: it is said as any near one is.
std::optional<CodeView::Index> CodeView::based(Index to, const Based& on) {
    switch (on.kind) {
    case Based::Kind::Void: return made(Record(kPointer).word(kOfType).word(to).word(kVoid).name(""));
    case Based::Kind::Self: return made(Record(kPointer).word(kOfSelf).word(to));
    case Based::Kind::Segment: {
        if (on.segment == nullptr || only_known_) return std::nullopt;
        const int section = section_of_(*on.segment);
        for (const auto& [n, s] : segments_)
            if (s == section && types_[n][4] == (to & 0xFF) && types_[n][5] == to >> 8) return static_cast<Index>(kFirstOwn + n);
        const std::size_t n = reserve();
        segments_.emplace(n, section);
        return fill(n, Record(kPointer).word(kOfSegment).word(to).word(0));
    }
    case Based::Kind::SegmentOf: case Based::Kind::Pointer: break;
    }
    // The variable is said as a symbol is.
    const VariableDeclaration* v = variable_of(on.expression);
    if (v == nullptr || !has_name(*v)) return std::nullopt;
    const Index t = type(v->type);
    const bool is_in_frame = v->is_local && v->storage != Storage::Static && v->storage != Storage::Extern;
    Record symbol(k16 + (is_in_frame ? kInFrame : v->storage == Storage::Static ? kStatic : kGlobal));
    if (is_in_frame) {
        const auto place = places_.find(v);
        if (place == places_.end() || place->second.kind != Place::Kind::Frame) return std::nullopt;
        symbol.word(static_cast<unsigned>(place->second.at));
    } else {
        symbol.word(0).word(0);
    }
    symbol.word(t).name(*v->name);
    Record r(kPointer);
    r.word(on.kind == Based::Kind::SegmentOf && v->type->is_pointer() ? kOfSegmentOfValue : kOfValue).word(to).word(static_cast<unsigned>(symbol.bytes.size()));
    r.bytes.insert(r.bytes.end(), symbol.bytes.begin(), symbol.bytes.end());
    return made(std::move(r));
}


CodeView::Index CodeView::this_pointer(QualifiedType to) {
    const Distance distance = unit_.target.of_data(to.qualifiers.distance);
    return made(Record(kPointer).word(kConstPointer | (!is_16_ ? kNear32 : distance == Distance::Default || distance == Distance::Near ? kNear16 : kFar16)).word(type(to)));
}

// `member`: the member function it is the type of. `by_pointer`: a pointer to a member function leads to it.
CodeView::Index CodeView::function_type(const FunctionType& t, Name name, const FunctionDeclaration* member, bool by_pointer) {
    const bool has_this = by_pointer || (member != nullptr && !member->is_static_member);
    const bool has_result = member == nullptr || (member->special != SpecialMember::Constructor && member->special != SpecialMember::Destructor);
    const Index result = has_result ? type(t.result) : static_cast<Index>(kVoid);
    const unsigned count = static_cast<unsigned>(t.parameters.size()) + (t.variadic ? 1 : 0);
    Record arguments(kArguments);
    arguments.word(count);
    for (const QualifiedType& p : t.parameters) arguments.word(type(p));
    if (t.variadic) arguments.word(kNoType);
    const Index list = made(std::move(arguments));
    const bool is_far = is_16_ && unit_.target.of_code(t.distance) == Distance::Far;
    constexpr unsigned kC = 0, kPascal = 2, kFastcall = 4, kStdcall = 7, kThiscall = 11;
    unsigned convention = kC;
    if (has_this && !t.variadic && t.convention == Convention::Default) {
        convention = is_16_ ? kPascal : kThiscall;
    } else {
        switch (convention_of(unit_, t, name)) {
        case Convention::Pascal: convention = kPascal; break;
        case Convention::Fastcall: convention = kFastcall; break;
        case Convention::Stdcall: convention = kStdcall; break;
        case Convention::Thiscall: convention = is_16_ ? kPascal : kThiscall; break;
        default: break;
        }
    }
    if (is_far) ++convention;
    if (member == nullptr) return made(Record(kProcedure).word(result).byte(convention).byte(0).word(count).word(list));
    const Index of = record(*member->of);
    Qualifiers of_this = t.of_this;
    if (member->is_for_far) of_this.distance = Distance::Far;
    if (of_this.distance == Distance::Default) of_this.distance = member->of->distance;
    const Index self = has_this ? this_pointer({member->of->type, of_this}) : static_cast<Index>(kNoType);
    Record r(kMemberFunction);
    r.word(result).word(of).word(self).byte(convention).byte(0).word(count).word(list);
    // (Visual C++ has one type for all functions that differ only in what `this` is moved by, with the number of the first)
    const std::uint32_t moved = this_offsets_.try_emplace(r.bytes, cplusplus::this_offset(*member)).first->second;
    return made(std::move(r.dword(moved)));
}

CodeView::Index CodeView::array(QualifiedType t) {
    const auto* a = static_cast<const ArrayType*>(t.type);
    QualifiedType element = a->element;
    element.qualifiers.is_const = element.qualifiers.is_const || t.qualifiers.is_const;
    element.qualifiers.is_volatile = element.qualifiers.is_volatile || t.qualifiers.is_volatile;
    const Index of = type(element);
    return of == kNoType ? of : made(Record(kArray).word(of).word(kShort).number(unit_.types.size_of(t)).name(""));
}

std::string CodeView::name_of(const ClassDeclaration& c) const {
    if (const auto given = given_names_.find(&c); given != given_names_.end()) return *given->second;
    if (!has_name(c)) return "__unnamed";
    return without_key(text_of(QualifiedType(c.type)));
}
// With the classes and namespaces it is in.
std::string CodeView::whole_name(const Declaration& d, std::string name) {
    for (const Scope* s = d.scope; s != nullptr; s = s->outer())
        if (const Declaration* const owner = s->owner(); owner != nullptr && has_name(*owner) && (owner->kind == DeclarationKind::Class || owner->kind == DeclarationKind::Namespace)) name.insert(0, *owner->name + "::");
    return name;
}
// (Visual C++ 1.52c leaves them out in the type itself)
std::string CodeView::name_in_record(const Declaration& d, std::string name) const { return is_16_ ? name : whole_name(d, std::move(name)); }
std::string CodeView::name_of(const EnumDeclaration& e) const { return has_name(e) ? without_key(text_of(QualifiedType(e.type))) : "__unnamed"; }

}  // namespace cb::build::front
