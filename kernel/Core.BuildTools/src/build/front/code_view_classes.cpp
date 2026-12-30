// Classes and enumerations for a debugger: their members, functions, bases and the shape of their tables of virtual functions.
#include <algorithm>
#include <ranges>
#include <utility>

#include "build/front/code_view_record.hpp"
#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/class_members.hpp"

namespace cb::build::front {
namespace {

constexpr unsigned kPublic = 3;

// How a member may be used.
unsigned access_of(Access a) {
    switch (a) {
    case Access::Private: return 1;
    case Access::Protected: return 2;
    default: return kPublic;
    }
}

// An object with a constant part or a reference is not assigned to.
bool can_be_assigned(const ClassDeclaration& c) {
    return std::ranges::none_of(c.in_order, [](const Declaration* d) {
        const auto* const f = as<FieldDeclaration>(d);
        return f != nullptr && (f->type.qualifiers.is_const || f->type->kind == TypeKind::Reference);
    });
}

bool is_far(Distance d) { return d == Distance::Far || d == Distance::Huge; }

}  // namespace

struct CodeView::Fields {
    std::vector<Record> records;
    unsigned count = 0;         // (functions of one name are one record)
    unsigned marks = 0;         // of the class
    void add(Record r) {
        records.push_back(std::move(r));
        ++count;
    }
};

std::string CodeView::member_name(const FunctionDeclaration& f) {
    const std::string own = f.of != nullptr && has_name(*f.of) ? *f.of->name : "";
    if (f.special == SpecialMember::Constructor) return own;
    if (f.special == SpecialMember::Destructor) return "~" + own;
    if (f.special == SpecialMember::Conversion) return "operator " + text_of(f.type_in_source()->result);
    std::string name = *f.name;
    // (it is kept with a space in it)
    if (constexpr std::string_view kOperator = "operator "; f.special == SpecialMember::Operator && f.op != Operator::New && f.op != Operator::Delete && name.starts_with(kOperator)) name.erase(kOperator.size() - 1, 1);
    return name;
}

// Each entry leads to a function by an address of one kind.
CodeView::Index CodeView::shape_of_table(const ClassDeclaration& c) {
    constexpr unsigned kNearEntry = 0, kFarEntry = 1, kEntry32 = 5;
    Record r(kTableShape);
    r.word(static_cast<unsigned>(c.vtable.size()));
    for (std::size_t i = 0; i < c.vtable.size(); i += 2) {
        unsigned two = 0;
        for (std::size_t k = i; k < i + 2; ++k) {
            const unsigned kind = k >= c.vtable.size() ? 0 : !is_16_ ? kEntry32 : is_far(unit_.target.of_code(c.vtable[k]->type_in_source()->distance)) ? kFarEntry : kNearEntry;
            two = two << 4 | kind;
        }
        r.byte(two);
    }
    return made(std::move(r));
}

void CodeView::bases_of(const ClassDeclaration& c, std::uint32_t offset, Fields& to) {
    const auto pointer = cplusplus::virtual_base_pointer(c);
    std::vector<const ClassDeclaration*> named;
    const auto virtual_base = [&](unsigned kind, const ClassDeclaration& base, Access access) {
        const auto place = std::ranges::find(c.virtual_bases, &base, &VirtualBasePlace::type);
        if (!pointer || place == c.virtual_bases.end()) return;
        named.push_back(&base);
        // (the pointer leads to numbers: the first one is not a base's)
        const Index numbers = made(Record(kArray).word(is_16_ ? 0x72 : 0x74).word(kShort).number(0).name(""));
        const Index table = made(Record(kPointer).word(!is_16_ ? kNear32 : is_far(unit_.target.of_data(pointer->distance)) ? kFar16 : kNear16).word(numbers));
        to.add(Record(kind).word(record(base)).word(table).word(access_of(access)).number(offset + pointer->offset).number(static_cast<std::uint32_t>(place - c.virtual_bases.begin()) + 1));
    };
    for (const BaseClass& b : c.bases) {
        const ClassDeclaration* const base = b.type == nullptr ? nullptr : cplusplus::class_of(b.type);
        if (base == nullptr) continue;
        if (b.is_virtual) virtual_base(kVirtualBase, *base, b.access);
        else to.add(Record(kBase).word(record(*base)).word(access_of(b.access)).number(offset + b.offset));
    }
    for (const VirtualBasePlace& b : c.virtual_bases)
        if (std::ranges::find(named, b.type) == named.end()) virtual_base(kFurtherVirtualBase, *b.type, Access::Public);
}

// Functions of one name: one record, that leads to a list of them.
void CodeView::methods(const std::vector<const FunctionDeclaration*>& of_one_name, Fields& to) {
    enum Kind : unsigned { kPlain = 0, kOverrides = 1, kOfClass = 2, kBegins = 4 };       // (a pure one is not told apart)
    constexpr unsigned kMadeByCompiler = 0x100;     // (since Visual C++ 4.0)
    Record list(kMethodList);
    // (their types get their numbers as they are declared, the list runs from the last to the first)
    for (const FunctionDeclaration* f : of_one_name) function_type(*f->type_in_source(), f->name, f);
    for (const FunctionDeclaration* f : std::views::reverse(of_one_name)) {
        const unsigned kind = f->is_static_member ? kOfClass : !f->is_virtual ? kPlain : f->overrides == nullptr ? kBegins : kOverrides;
        list.word(access_of(f->access) | kind << 2 | (f->is_implicit && unit_.target.version >= 1000 ? kMadeByCompiler : 0)).word(function_type(*f->type_in_source(), f->name, f));
        const bool has_far_entries = is_16_ && is_far(unit_.target.of_code(f->type_in_source()->distance));
        if (kind == kBegins) list.dword(static_cast<std::uint32_t>(std::max(f->vtable_slot, 0)) * (is_16_ && !has_far_entries ? 2 : 4));
        if (f->special == SpecialMember::Constructor || f->special == SpecialMember::Destructor) to.marks |= kHasConstructor;
        if (f->special == SpecialMember::Operator || f->special == SpecialMember::Conversion) to.marks |= kHasOperators;
    }
    const Index known = made(std::move(list));
    to.records.push_back(Record(kMethod).word(static_cast<unsigned>(of_one_name.size())).word(known).name(member_name(*of_one_name.front())));
    to.count += static_cast<unsigned>(of_one_name.size());
}

void CodeView::nested_type(const Declaration& d, Fields& to) {
    Index t = kNoType;
    if (const auto* e = as<EnumDeclaration>(&d)) t = enumeration(*e);
    else if (const auto* c = as<ClassDeclaration>(&d)) t = record(*c);
    else if (const auto* other = as<TypedefDeclaration>(&d)) t = type(other->type);
    if (t != kNoType) to.add(Record(kNestedType).word(t).name(*d.name));
}

// The members, those of an unnamed record in it too.
void CodeView::fields_of(const ClassDeclaration& c, std::uint32_t offset, Fields& to) {
    bases_of(c, offset, to);
    if (c.vtable_pointer >= 0 && !c.vtable.empty()) {
        const Index shape = shape_of_table(c);
        to.add(Record(kFunctionTable).word(made(Record(kPointer).word(!is_16_ ? kNear32 : is_far(unit_.target.of_data(c.distance)) ? kFar16 : kNear16).word(shape))));
    }
    const bool is_cpp = unit_.target.is_cpp() && c.members != nullptr;
    std::vector<const FunctionDeclaration*> functions;
    for (const Declaration* d : c.in_order)
        if (const auto* f = as<FunctionDeclaration>(d); f != nullptr && f->name != nullptr && !f->is_implicit && is_cpp) functions.push_back(f);
    const std::size_t written = functions.size();
    // (what the compiler adds is only told where it does more than copy bytes)
    if (is_cpp)
        for (const Declaration* d : c.members->all())
            for (const FunctionDeclaration* f : cplusplus::functions_of(d))
                if (f->is_implicit && f->of == &c && !cplusplus::is_trivial(*f) && (f->op != Operator::Assign || can_be_assigned(c)) && std::ranges::find(functions, f) == functions.end()) functions.push_back(f);
    // (of its constructors the one without arguments is the first)
    std::ranges::stable_partition(functions.begin() + static_cast<std::ptrdiff_t>(written), functions.end(), [](const FunctionDeclaration* f) { return f->special == SpecialMember::Constructor && f->parameters.empty(); });
    const auto of_name = [&](Name name) {
        std::vector<const FunctionDeclaration*> all;
        std::erase_if(functions, [&](const FunctionDeclaration* f) {
            if (f->name != name) return false;
            all.push_back(f);
            return true;
        });
        return all;
    };
    std::vector<const Declaration*> all(c.in_order.begin(), c.in_order.end());
    if (is_cpp)
        for (const Declaration* d : c.members->all()) {
            const bool is_type = d != &c && d->scope == c.members && has_name(*d) && (as<EnumDeclaration>(d) != nullptr || as<ClassDeclaration>(d) != nullptr || as<TypedefDeclaration>(d) != nullptr) && std::ranges::find(all, d) == all.end();
            // (a class has a list of its own for them: they go in front of what stands behind them)
            const auto behind = [&](const Declaration* other) { return other->at.file == d->at.file && std::pair(other->at.line, other->at.column) > std::pair(d->at.line, d->at.column); };
            if (is_type) all.insert(std::ranges::find_if(all, behind), d);
        }
    for (const Declaration* d : all) {
        if (as<EnumDeclaration>(d) != nullptr || as<ClassDeclaration>(d) != nullptr || as<TypedefDeclaration>(d) != nullptr) nested_type(*d, to);
        if (const auto* f = as<FunctionDeclaration>(d); f != nullptr && !f->is_implicit && std::ranges::find(functions, f) != functions.end()) methods(of_name(f->name), to);
        if (const auto* v = as<VariableDeclaration>(d); v != nullptr && has_name(*v)) to.add(Record(kStaticMember).word(type_of(*v)).word(access_of(v->access)).name(*v->name));
        const auto* f = as<FieldDeclaration>(d);
        if (f == nullptr) continue;
        if (f->is_unnamed_record && f->type->is_class()) {
            fields_of(*static_cast<const ClassType*>(f->type.type)->declaration, offset + f->offset, to);
            continue;
        }
        if (!has_name(*f)) continue;
        Index t = type_of(*f);
        if (f->is_bit_field) t = made(Record(kBits).byte(f->bit_width).byte(f->bit_offset).word(t));
        to.add(Record(kMember).word(t).word(access_of(f->access)).number(offset + f->offset).name(*f->name));
    }
    while (!functions.empty()) methods(of_name(functions.front()->name), to);
}

// One list holds less than 64K: what is too much goes into another, which the first one names at its end.
CodeView::Index CodeView::field_list(const std::vector<Record>& fields) {
    constexpr std::size_t kMost = 0xF000;
    std::size_t from = fields.size();
    Index rest = kNoType;
    do {
        std::size_t size = 0;
        const std::size_t to = from;
        while (from > 0 && size + fields[from - 1].bytes.size() + 4 <= kMost) size += fields[--from].bytes.size() + 4;
        Record list(kFields);
        for (std::size_t i = from; i < to; ++i) {
            Record one = fields[i];
            one.fill_up(0);
            list.bytes.insert(list.bytes.end(), one.bytes.begin(), one.bytes.end());
        }
        if (rest != kNoType) list.word(kMoreFields).word(rest);
        rest = made(std::move(list));
    } while (from > 0);
    return rest;
}

CodeView::Index CodeView::enumeration(const EnumDeclaration& e) {
    if (const auto known = enumerations_.find(&e); known != enumerations_.end()) return known->second;
    if (only_known_) return kNoType;
    std::vector<Record> all;
    for (const EnumeratorDeclaration* one : e.enumerators) all.push_back(Record(kEnumerator).word(kPublic).signed_number(one->value).name(*one->name));
    const Index list = field_list(all);
    const bool is_inside = e.scope != nullptr && e.scope->kind() != ScopeKind::File && e.scope->kind() != ScopeKind::Namespace;
    const Index t = made(Record(kEnumeration).word(static_cast<unsigned>(all.size())).word(number_of(e.number)).word(list).word(is_inside ? kIsInside : 0).name(name_in_record(e, name_of(e))));
    enumerations_.emplace(&e, t);
    return t;
}

CodeView::Index CodeView::record(const ClassDeclaration& c) {
    if (const auto known = records_.find(&c); known != records_.end()) return known->second;
    if (only_known_) return kNoType;
    // (its number is there before its members, which may lead back to it)
    const std::size_t n = reserve();
    records_.emplace(&c, static_cast<Index>(kFirstOwn + n));
    Fields fields;
    if (c.is_defined) fields_of(c, 0, fields);
    const Index list = c.is_defined ? field_list(fields.records) : static_cast<Index>(kNoType);
    const bool is_union = c.key == ClassKey::Union, is_inside = c.scope != nullptr && c.scope->kind() != ScopeKind::File && c.scope->kind() != ScopeKind::Namespace;
    Record r(is_union ? kUnion : c.key == ClassKey::Class ? kClass : kStructure);
    r.word(fields.count).word(list).word((c.is_defined ? 0 : kNotDefined) | (is_inside ? kIsInside : 0) | fields.marks);
    if (!is_union) r.word(0).word(c.is_defined && !c.vtable.empty() ? shape_of_table(c) : static_cast<Index>(kNoType));     // (what derives from it: not said)
    r.number(c.is_defined ? unit_.types.size_of(c.type) : 0).name(name_in_record(c, name_of(c)));
    return fill(n, std::move(r));
}

}  // namespace cb::build::front
