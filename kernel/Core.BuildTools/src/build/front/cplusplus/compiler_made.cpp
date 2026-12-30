// The functions and tables the compiler makes of its own (see lowering.hpp).
#include <algorithm>
#include <format>
#include <stdexcept>
#include <utility>

#include "build/front/cplusplus/class_members.hpp"
#include "build/front/cplusplus/lowering.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front::cplusplus {

namespace {

bool is_huge(QualifiedType pointer) {
    const auto* const p = as<PointerType>(pointer.type);
    return p != nullptr && p->to.qualifiers.distance == Distance::Huge;
}

ParameterDeclaration* parameter(CNodes& c, FunctionDeclaration& f, const char* name, const Type* type) {
    auto* const p = c.unit().arena.make<ParameterDeclaration>();
    p->name = c.unit().arena.name(name);
    p->type = p->written = type;
    p->is_local = p->is_defined = p->is_implicit = true;
    p->index = static_cast<int>(f.parameters.size());
    p->order = c.next_order();
    f.parameters.push_back(p);
    return p;
}

} // namespace

// ---- one of its own

FunctionDeclaration* Lowering::own_function(const std::string& name, const FunctionType& type, bool is_common) {
    auto* const f = unit_.arena.make<FunctionDeclaration>();
    f->name = f->link_name = unit_.arena.name(name);
    f->type = unit_.types.function(type);
    f->linkage = Linkage::Cpp;
    f->is_implicit = f->is_defined = true;
    f->is_used = true;
    f->attributes.is_common = is_common;
    f->options.favour_size = unit_.target.favours_size;
    f->options.optimizes = unit_.target.optimizes;
    f->options.checks_stack = unit_.target.checks_stack && is_common;
    f->order = c_.next_order();
    known_.insert(f);
    done_.insert(f);
    made_.push_back(f);
    return f;
}

VariableDeclaration* Lowering::own_data(const std::string& name, QualifiedType type) {
    VariableDeclaration*& v = own_data_[name];
    if (v == nullptr) {
        v = c_.data(name, type);
        known_.insert(v);
        done_.insert(v);
        made_.push_back(v);
    }
    return v;
}

FunctionDeclaration* Lowering::outside_function(const std::string& name, const FunctionType& type) {
    auto* const f = unit_.arena.make<FunctionDeclaration>();
    f->name = unit_.arena.name(name);
    f->type = unit_.types.function(type);
    f->is_implicit = true;
    f->order = c_.next_order();
    known_.insert(f);
    done_.insert(f);
    return f;
}

FunctionDeclaration* Lowering::library_function(const char* name, const Type* result,
                                                std::vector<QualifiedType> parameters, Convention convention,
                                                Distance distance) {
    FunctionDeclaration*& f = own_functions_[name];
    if (f != nullptr) return f;
    FunctionType type;
    type.result = result;
    type.parameters = std::move(parameters);
    type.convention = convention;
    type.distance = distance;
    f = outside_function(name, type);
    f->link_name = unit_.arena.name(object_name(unit_, *f));
    return f;
}

Expression* Lowering::library_call(const char* name, std::vector<Expression*> arguments, const Type* result,
                                   Distance distance) {
    std::vector<QualifiedType> types;
    for (const Expression* a : arguments) types.push_back(a->type.type);
    return c_.call(library_function(name, result, std::move(types), Convention::Cdecl, distance), std::move(arguments));
}

std::string Lowering::next_own_name() {
    return "_$E" + std::to_string(++own_names_);
}

Initializer* Lowering::first(Expression* e) {
    auto* const i = unit_.arena.make<Initializer>();
    i->value = e;
    return i;
}

VariableDeclaration* Lowering::table(const std::string& name, const Type* element,
                                     const std::vector<Expression*>& values) {
    Qualifiers constant;
    constant.is_const = true;
    VariableDeclaration* const v =
        c_.data(name, unit_.types.array_of({element, constant}, static_cast<std::uint32_t>(values.size())));
    v->initializer = unit_.arena.make<Initializer>();
    v->initializer->kind = Initializer::Kind::List;
    for (std::size_t i = 0; i < values.size(); ++i)
        v->initializer->elements.push_back({static_cast<std::uint32_t>(i), nullptr, first(values[i])});
    v->attributes.is_common = true;
    known_.insert(v);
    done_.insert(v);
    return v;
}

Expression* Lowering::address_in(FunctionDeclaration& f, const Type* as) {
    return c_.pointer(c_.address_of(&f), as);
}

// ---- the tables of a class

// A far one is out of the way of the program's near data.
void Lowering::place_table(VariableDeclaration& table, Distance distance) const {
    if (!unit_.target.is_16()) return;
    const bool is_near = unit_.target.of_data(distance) == Distance::Near;
    table.type.qualifiers.distance = is_near ? Distance::Near : Distance::Far;
}

const Type* Lowering::pointer_to_table(const Type* entry, Distance distance) {
    Qualifiers there;
    there.distance = distance;
    return c_.pointer_to({entry, there});
}

VariableDeclaration* Lowering::virtual_table(const ClassDeclaration& c, const VirtualTable& t) {
    const std::string name = names_.virtual_table(c, t.name);
    if (const auto known = own_data_.find(name); known != own_data_.end()) return known->second;
    const Type* const entry = c_.code_pointer();
    if (c.attributes.is_import && !unit_.target.is_16()) return imported_table(name, entry, t.entries.size());
    // (its place is known before its functions are, whose bodies may need it)
    VariableDeclaration* const v = table(name, entry, {});
    v->attributes.is_export = c.attributes.is_export;
    v->type = unit_.types.array_of(static_cast<const ArrayType*>(v->type.type)->element,
                                   static_cast<std::uint32_t>(t.entries.size()));
    place_table(*v, t.distance);
    own_data_[name] = v;
    std::vector<Expression*> values;
    for (const VirtualEntry& e : t.entries) {
        FunctionDeclaration* f = e.function;
        if (f->is_pure) {
            f = library_function("_purecall", c_.basic(TypeKind::Void), {}, Convention::Cdecl);
        } else {
            if (f->special == SpecialMember::Destructor)
                f = virtual_deleting_destructor(*f->of);
            else
                need(*f);
            if (!e.is_direct()) f = thunk(e, *f);
        }
        values.push_back(address_in(*f, entry));
    }
    for (std::size_t i = 0; i < values.size(); ++i)
        v->initializer->elements.push_back({static_cast<std::uint32_t>(i), nullptr, first(values[i])});
    if (unit_.target.type_information && !unit_.target.is_16())
        v->before = first(c_.address(c_.name(object_locator(c, t))));
    made_.push_back(v);
    return v;
}

VariableDeclaration* Lowering::virtual_base_table(const ClassDeclaration& c, const VirtualBaseTable& t) {
    const std::string name = names_.virtual_base_table(c, t.name);
    if (const auto known = own_data_.find(name); known != own_data_.end()) return known->second;
    if (c.attributes.is_import && !unit_.target.is_16()) return imported_table(name, c_.word(), t.entries.size());
    std::vector<Expression*> values;
    for (const std::int32_t e : t.entries) values.push_back(c_.number(e));
    VariableDeclaration* const v = table(name, c_.word(), values);
    place_table(*v, t.distance);
    v->attributes.is_export = c.attributes.is_export;
    own_data_[name] = v;
    made_.push_back(v);
    return v;
}

// ---- destructors

// The destructor of an object that is no base of another: its virtual bases go last.
FunctionDeclaration* Lowering::whole_destructor(const ClassDeclaration& c) {
    decorated::FunctionType named;
    named.result = decorated::make::basic(decorated::Basic::Void);
    named.convention = unit_.target.is_16() ? decorated::Convention::Pascal : decorated::Convention::Thiscall;
    named.reach = names_.function_type(*destructor_of(c)).reach;
    named.self_reach = names_.function_type(*destructor_of(c)).self_reach;
    const std::string name = names_.of(c, decorated::Special::VirtualBaseDestructor, named);
    FunctionDeclaration*& known = own_functions_[name];
    if (known != nullptr) return known;
    FunctionType type;
    type.result = c_.basic(TypeKind::Void);
    const Type* const self = self_type(*destructor_of(c));
    type.parameters = {self};
    type.convention = unit_.target.is_16() ? Convention::Pascal : Convention::Thiscall;
    FunctionDeclaration* const f = own_function(name, type, true);
    f->attributes.is_export = c.attributes.is_export;
    known = f;
    ParameterDeclaration* const it = parameter(c_, *f, "this", self);
    const Again where = [this, it] { return c_.load(c_.name(it)); };
    Statements out;
    out.push_back(c_.statement(destroy(where, c.type, true)));
    for (std::size_t i = c.virtual_bases.size(); i-- > 0;) {
        const VirtualBasePlace& v = c.virtual_bases[i];
        const Again base = [this, where, &v] {
            Expression* const whole = where();
            return c_.pointer(c_.plus(whole, v.offset), c_.pointer_like(whole, v.type->type));
        };
        if (Expression* const e = destroy(base, v.type->type, true)) out.push_back(c_.statement(e));
    }
    f->body = c_.compound(std::move(out));
    return f;
}

// What is far lies in the far heap when that of the program is near, and what is near in the near one when that of the
// program is far: a pair of functions of its own in the library, which only the pointer tells from the usual ones. A
// word beside the type goes before that of its class.
Distance Lowering::self_distance(const FunctionDeclaration& f) const {
    if (f.of != nullptr) {
        const Distance own = f.function_type()->of_this.distance;
        return own != Distance::Default ? own : f.of->distance;
    }
    const auto& parameters = f.function_type()->parameters;
    if (parameters.empty()) return Distance::Default;
    const auto* const self = as<PointerType>((unit_.target.is_16() ? parameters.back() : parameters.front()).type);
    return self != nullptr ? self->to.qualifiers.distance : Distance::Default;
}
const Type* Lowering::self_type(const FunctionDeclaration& f) {
    QualifiedType self = f.of->type;
    self.qualifiers.distance = self_distance(f);
    return c_.pointer_to(self);
}

// What is huge has a pair as well, whose new takes the number of the things and the size of one.
Distance Lowering::memory_distance(QualifiedType type) const {
    Distance distance = type.qualifiers.distance;
    while (const auto* const a = as<ArrayType>(type.type)) {
        type = a->element;
        if (distance == Distance::Default) distance = type.qualifiers.distance;
    }
    if (const ClassDeclaration* const c = class_of(type); c != nullptr && distance == Distance::Default)
        distance = c->distance;
    const Distance there = unit_.target.of_data(distance);
    // (objects of classes are far in the huge model, too)
    return there == Distance::Huge && distance == Distance::Default && class_of(type) != nullptr ? Distance::Far
                                                                                                 : there;
}
FunctionDeclaration& Lowering::for_memory_of(QualifiedType type, FunctionDeclaration& f) {
    if (!unit_.target.is_16() || f.of != nullptr || f.function_type()->parameters.size() != 1) return f;
    const Distance distance = memory_distance(type);
    const bool is_huge = distance == Distance::Huge;
    if (!is_huge && (distance == Distance::Near) != unit_.target.far_data() &&
        (unit_.target.model != Model::Huge || f.is_defined))
        return f;
    FunctionDeclaration*& known =
        own_functions_[std::string(f.op == Operator::New ? "operator new" : "operator delete") +
                       (is_huge ? " of huge things" : " elsewhere")];
    if (known != nullptr) return *known;
    known = unit_.arena.make<FunctionDeclaration>(f);
    known->is_defined = false;
    known->body = nullptr;
    known->link_name = nullptr;
    known->order = c_.next_order();
    Qualifiers elsewhere;
    elsewhere.distance = distance;
    const Type* const memory = c_.pointer_to({c_.basic(TypeKind::Void), elsewhere});
    FunctionType changed = *f.function_type();
    changed.written.clear();
    (f.op == Operator::New ? changed.result : changed.parameters.front()) = memory;
    if (is_huge && f.op == Operator::New) {
        changed.parameters = {c_.basic(TypeKind::UnsignedLong), c_.basic(TypeKind::UnsignedInt)};
        known->parameters.push_back(known->parameters.front());
    }
    known->type = unit_.types.function(changed);
    for (std::size_t i = 0; i < known->parameters.size(); ++i) {
        auto* const p = unit_.arena.make<ParameterDeclaration>(*known->parameters[i]);
        p->type = p->written = changed.parameters[i];
        known->parameters[i] = p;
    }
    return *known;
}

// `delete p`: the object destroyed and, as the number says, its memory given back; of several objects, all of them.
FunctionDeclaration* Lowering::deleting_destructor(const ClassDeclaration& c, bool of_vectors) {
    FunctionDeclaration& destructor = *destructor_of(c);
    decorated::FunctionType named = names_.function_type(destructor);
    named.result = decorated::make::pointer(decorated::make::basic(decorated::Basic::Void, {}, named.self_reach));
    named.parameters = {decorated::make::basic(decorated::Basic::UnsignedInt)};
    const auto special =
        of_vectors ? decorated::Special::VectorDeletingDestructor : decorated::Special::ScalarDeletingDestructor;
    const std::string name = names_.of(c, special, named, destructor.is_virtual);
    FunctionDeclaration*& known = own_functions_[name];
    if (known != nullptr) return known;
    const bool is_16 = unit_.target.is_16();
    const Type* const self = self_type(destructor);
    Qualifiers of_memory;
    of_memory.distance = self_distance(destructor); // (far for a far class)
    const Type* const memory = c_.pointer_to({c_.basic(TypeKind::Void), of_memory});
    const Type* const number = c_.basic(TypeKind::UnsignedInt);
    FunctionType type;
    type.result = memory;
    type.parameters = is_16 ? std::vector<QualifiedType>{number, self} : std::vector<QualifiedType>{self, number};
    type.convention = is_16 ? Convention::Pascal : Convention::Thiscall;
    type.distance = destructor.function_type()->distance;
    FunctionDeclaration* const f = own_function(name, type, true);
    f->is_inline = !destructor.is_virtual; // (it goes into the place of its calls)
    f->attributes.is_export = c.attributes.is_export;
    known = f;
    ParameterDeclaration* const a = parameter(c_, *f, is_16 ? "__flags" : "this", type.parameters[0].type);
    ParameterDeclaration* const b = parameter(c_, *f, is_16 ? "this" : "__flags", type.parameters[1].type);
    ParameterDeclaration *const it = is_16 ? b : a, *const flags = is_16 ? a : b;
    const Again where = [this, it] { return c_.load(c_.name(it)); };
    const auto has = [&](int bit) {
        return c_.binary(BinaryOperator::And, c_.load(c_.name(flags)), c_.number(bit, number), number);
    };
    Statements one, several;
    // (a virtual one is entered with the address of the base whose table it is in)
    if (const std::uint32_t by = this_offset(destructor); by != 0)
        one.push_back(
            c_.statement(c_.assign(c_.name(it), c_.pointer(c_.plus(where(), -static_cast<std::int64_t>(by)), self))));
    Statements out = std::exchange(one, {});
    one.push_back(c_.statement(destroy(where, c.type)));
    // Its own operator delete, else that of the whole program.
    const FoundMember own = find_member(c, operator_name(unit_.arena, Operator::Delete));
    const Declaration* const global = unit_.file_scope->find(operator_name(unit_.arena, Operator::Delete));
    const auto give_back = [&](const Declaration* d, Expression* p) {
        FunctionDeclaration& release = for_memory_of({c.type, of_memory}, *functions_of(d).front());
        need(release);
        std::vector<Expression*> arguments{c_.pointer(p, c_.type(release.function_type()->parameters[0]).type)};
        if (release.function_type()->parameters.size() > 1)
            arguments.push_back(c_.number(c.layout.size, c_.type(release.function_type()->parameters[1]).type));
        return c_.statement(c_.call(&release, std::move(arguments), c_.basic(TypeKind::Void)));
    };
    one.push_back(c_.when(has(1), give_back(own.declaration != nullptr ? own.declaration : global, where())));
    if (of_vectors) {
        const int word = unit_.target.int_size();
        FunctionDeclaration* const each = c.virtual_bases.empty() ? &destructor : whole_destructor(c);
        if (each == &destructor) need(destructor);
        const Again count = [this, where, word] { return c_.part(where(), -word, c_.word()); };
        several.push_back(c_.statement(all_elements(unit_.target.exceptions ? Iterator::SafeDestroy : Iterator::Destroy,
                                                    where(), c.type, c_.load(count()), each, nullptr)));
        // (whether the memory is wanted back is not asked)
        several.push_back(give_back(global, c_.plus(where(), -word)));
        auto* const both = static_cast<IfStatement*>(c_.when(has(2), c_.compound(std::move(several))));
        both->otherwise = c_.compound(std::move(one));
        out.push_back(both);
    } else {
        out.insert(out.end(), one.begin(), one.end());
    }
    out.push_back(c_.give_back(c_.pointer(where(), memory)));
    f->body = c_.compound(std::move(out));
    return f;
}

// In the tables stands the name of the one that destroys arrays too, whoever makes the table: another file may make
// arrays of the class. The function itself is made only where `new C[n]` is; elsewhere the name is a weak one, for
// which the one of a single object stands in. (Measured with 1.52c, 2.0 and 4.0, which look at the whole file, inline
// functions nobody calls included. Of a class that is exported 2.0 and 4.0 make both.)
FunctionDeclaration* Lowering::virtual_deleting_destructor(const ClassDeclaration& c) {
    if (c.is_made_in_arrays) return deleting_destructor(c, true);
    FunctionDeclaration* const single = deleting_destructor(c, false);
    if (c.attributes.is_export && !unit_.target.is_16()) return deleting_destructor(c, true);
    decorated::FunctionType named = names_.function_type(*destructor_of(c));
    named.result = decorated::make::pointer(decorated::make::basic(decorated::Basic::Void, {}, named.self_reach));
    named.parameters = {decorated::make::basic(decorated::Basic::UnsignedInt)};
    const std::string name = names_.of(c, decorated::Special::VectorDeletingDestructor, named, true);
    FunctionDeclaration*& known = own_functions_[name];
    if (known == nullptr) {
        known = outside_function(name, *single->function_type());
        known->link_name = known->name;
        known->linkage = Linkage::Cpp;
        known->stand_in = single;
    }
    return known;
}

// ---- all elements of an array

FunctionDeclaration* Lowering::iterator(Iterator which, Distance objects) {
    const bool is_16 = unit_.target.is_16();
    const bool is_huge = is_16 && objects == Distance::Huge;
    const bool is_far = is_16 && (is_huge || objects == Distance::Far || unit_.target.far_data());
    // The two for exceptions stand in the library, which knows what to do when one of the calls throws.
    const bool is_library = which == Iterator::SafeConstruct || which == Iterator::SafeDestroy;
    const bool two = which == Iterator::SafeConstruct;
    // Named with plain types: (void *, unsigned, int, void (*)(void *)).
    const auto nothing = decorated::make::basic(decorated::Basic::Void);
    const auto reach = [&](Distance d) {
        return is_16 && d == Distance::Far ? decorated::Reach::Far : decorated::Reach::Near;
    };
    const decorated::Reach code = reach(unit_.target.of_code(Distance::Default));
    const auto to_object = [&](bool huge) {
        return decorated::make::pointer(decorated::make::basic(decorated::Basic::Void, {},
                                                               huge     ? decorated::Reach::Huge
                                                               : is_far ? decorated::Reach::Far
                                                                        : decorated::Reach::Near));
    };
    decorated::FunctionType one;
    one.result = nothing;
    one.parameters = {to_object(false)};
    one.convention = is_16 ? decorated::Convention::Pascal : decorated::Convention::Thiscall;
    one.reach = code;
    decorated::FunctionType named;
    named.result = nothing;
    const auto to_one = decorated::make::pointer(decorated::make::function(one));
    named.parameters = {to_object(is_huge), decorated::make::basic(decorated::Basic::UnsignedInt),
                        decorated::make::basic(is_huge ? decorated::Basic::Long : decorated::Basic::Int), to_one};
    if (two) named.parameters.push_back(to_one);
    named.convention = is_16 ? decorated::Convention::Pascal : decorated::Convention::Stdcall;
    named.reach = code;
    using decorated::Special;
    const Special special = which == Iterator::Construct       ? Special::VectorConstructorIterator
                            : which == Iterator::Destroy       ? Special::VectorDestructorIterator
                            : which == Iterator::SafeConstruct ? Special::SafeVectorConstructorIterator
                                                               : Special::SafeVectorDestructorIterator;
    const std::string name = decorated::function_name(
        {.name = {}, .special = special, .type = named, .member = {}, .thunk = {}}, names_.compiler());
    FunctionDeclaration*& known = own_functions_[name];
    if (known != nullptr) return known;

    Qualifiers of_object;
    if (is_far) of_object.distance = Distance::Far;
    const Type* const of_each = c_.pointer_to({c_.basic(TypeKind::Void), of_object});
    if (is_huge) of_object.distance = Distance::Huge;
    const Type* const object = c_.pointer_to({c_.basic(TypeKind::Void), of_object});
    // (the number of things, and what a step is counted in)
    const Type* const number = is_huge ? c_.basic(TypeKind::Long) : c_.word();
    FunctionType each;
    each.result = c_.basic(TypeKind::Void);
    each.parameters = {of_each};
    each.convention = is_16 ? Convention::Pascal : Convention::Thiscall;
    const Type* const to_each = c_.pointer_to(unit_.types.function(each));
    FunctionType type;
    type.result = c_.basic(TypeKind::Void);
    type.parameters = {object, c_.basic(TypeKind::UnsignedInt), number, to_each};
    if (two) type.parameters.push_back(to_each);
    type.convention = is_16 ? Convention::Pascal : Convention::Stdcall;
    if (is_library) {
        known = outside_function(name, type);
        known->link_name = known->name;
        return known;
    }
    FunctionDeclaration* const f = own_function(name, type, true);
    known = f;
    ParameterDeclaration* const t = parameter(c_, *f, "__t", object);
    ParameterDeclaration* const s = parameter(c_, *f, "__s", type.parameters[1].type);
    ParameterDeclaration* const n = parameter(c_, *f, "__n", number);
    ParameterDeclaration* const each_one = parameter(c_, *f, "__f", to_each);
    const auto get = [&](VariableDeclaration* v) { return c_.load(c_.name(v)); };
    const auto step = [&](bool up) {
        Expression* by = is_huge ? c_.pointer(get(s), number) : get(s);
        if (!up) {
            auto* const less = unit_.arena.make<UnaryExpression>();
            less->type = by->type;
            less->op = UnaryOperator::Minus;
            less->operand = by;
            by = less;
        }
        return c_.statement(c_.assign(c_.name(t), c_.pointer(c_.plus(get(t), by), object)));
    };
    const auto loop = [&](Expression* test, Statements body) {
        auto* const w = unit_.arena.make<WhileStatement>();
        w->test = test;
        w->body = c_.compound(std::move(body));
        return w;
    };
    const auto one_less = [&](VariableDeclaration* v) {
        auto* const u = unit_.arena.make<UnaryExpression>();
        u->type = number;
        u->op = UnaryOperator::PreDecrement;
        u->operand = c_.name(v);
        return c_.binary(BinaryOperator::GreaterEqual, u, c_.number(0, number));
    };
    const auto call = [&](VariableDeclaration* v) {
        return c_.statement(c_.call(get(v), {c_.pointer(get(t), of_each)}, c_.basic(TypeKind::Void)));
    };
    Statements out;
    if (which == Iterator::Construct) {
        out.push_back(loop(one_less(n), {call(each_one), step(true)}));
    } else {
        Expression* const size = is_huge
                                     ? c_.binary(BinaryOperator::Multiply, get(n), c_.pointer(get(s), number), number)
                                     : c_.binary(BinaryOperator::Multiply, get(s), c_.pointer(get(n), c_.word()),
                                                 c_.basic(TypeKind::UnsignedInt));
        out.push_back(c_.statement(c_.assign(c_.name(t), c_.pointer(c_.plus(get(t), size), object))));
        out.push_back(loop(one_less(n), {step(false), call(each_one)}));
    }
    f->body = c_.compound(std::move(out));
    return f;
}

Expression* Lowering::all_elements(Iterator which, Expression* begin, QualifiedType element, Expression* count,
                                   FunctionDeclaration* f, FunctionDeclaration* destructor) {
    // (one library function for near objects and one for far ones, as the constructor or destructor wants them)
    FunctionDeclaration* const all = iterator(which, is_huge(begin->type) ? Distance::Huge : self_distance(*f));
    const std::vector<QualifiedType>& types = all->function_type()->parameters;
    const auto address = [&](FunctionDeclaration* one) {
        need(*one);
        if (const Place at = one->of != nullptr ? this_place(*one) : Place{}; at != Place{})
            one = thunk({one, -static_cast<std::int32_t>(this_offset(*one)), {}}, *one);
        return address_in(*one, types[3].type);
    };
    std::vector<Expression*> arguments{c_.pointer(begin, types[0].type),
                                       c_.number(unit_.types.size_of(element), types[1].type), count, address(f)};
    if (destructor != nullptr) arguments.push_back(address(destructor));
    return c_.call(all, std::move(arguments));
}

// ---- ways into functions

// A constructor called with nothing but `this` (or with one object to copy): the other arguments are those it has when
// nobody gives them.
FunctionDeclaration* Lowering::closure(FunctionDeclaration& constructor, bool of_copies) {
    const ClassDeclaration& c = *constructor.of;
    const bool is_16 = unit_.target.is_16();
    decorated::FunctionType named = names_.function_type(constructor);
    named.result = decorated::make::basic(decorated::Basic::Void);
    named.parameters.resize(of_copies ? 1 : 0);
    const auto special =
        of_copies ? decorated::Special::CopyConstructorClosure : decorated::Special::DefaultConstructorClosure;
    const std::string name = names_.of(c, special, named);
    FunctionDeclaration*& known = own_functions_[name];
    if (known != nullptr) return known;
    const Type* const self = self_type(constructor);
    FunctionType type;
    type.result = c_.basic(TypeKind::Void);
    if (of_copies) type.parameters.push_back(c_.type(constructor.function_type()->parameters[0]).type);
    type.parameters.insert(is_16 ? type.parameters.end() : type.parameters.begin(), QualifiedType(self));
    type.convention = is_16 ? Convention::Pascal : Convention::Thiscall;
    type.distance = constructor.function_type()->distance;
    FunctionDeclaration* const f = own_function(name, type, true);
    f->attributes.is_export = c.attributes.is_export;
    known = f;
    ParameterDeclaration *it = nullptr, *other = nullptr;
    for (const QualifiedType& p : type.parameters)
        (p.type == self && it == nullptr ? it : other) = parameter(c_, *f, p.type == self ? "this" : "__that", p.type);
    std::vector<Expression*> arguments;
    if (other != nullptr) arguments.push_back(c_.at(c_.load(c_.name(other))));
    auto* const made = unit_.arena.make<ConstructExpression>();
    made->type = c.type;
    made->constructor = &constructor;
    made->arguments = means_.with_defaults(constructor, std::move(arguments), of_copies ? 1 : 0);
    f->body = c_.compound({c_.statement(construct([this, it] { return c_.load(c_.name(it)); }, c.type, made))});
    return f;
}

// The same for a function with `...`: nobody knows how many arguments there are, so `this` is changed where it lies,
// nearest to the return address, and the function is jumped to.
CompoundStatement* Lowering::jump_with_arguments(const VirtualEntry& entry, FunctionDeclaration& to,
                                                 const FunctionType& type) {
    auto* const code = unit_.arena.make<AssemblyStatement>();
    const auto add = [&](std::string text) { code->lines.emplace_back().text = std::move(text); };
    if (unit_.target.is_16()) {
        const auto* const self = static_cast<const PointerType*>(type.parameters.front().type);
        const bool is_far = unit_.target.of_data(self->to.qualifiers.distance) != Distance::Near;
        const std::string place =
            std::format("ptr ss:[bx+{}]", unit_.target.of_code(type.distance) == Distance::Far ? 4 : 2);
        add("mov bx, sp");
        if (entry.displacement) {
            add((is_far ? "les bx, dword " : "mov bx, word ") + place);
            add(std::format("mov ax, word ptr {}[bx{:+}]", is_far ? "es:" : "", *entry.displacement));
            if (entry.adjust != 0) add(std::format("add ax, {}", entry.adjust));
            add("mov bx, sp");
            add("sub word " + place + ", ax");
        } else {
            add(std::format("sub word {}, {}", place, entry.adjust));
        }
    } else if (entry.displacement) {
        add("mov ecx, dword ptr [esp+4]");
        add(std::format("sub ecx, dword ptr [ecx{:+}]", *entry.displacement));
        if (entry.adjust != 0) add(std::format("sub ecx, {}", entry.adjust));
        add("mov dword ptr [esp+4], ecx");
    } else {
        add(std::format("sub dword ptr [esp+4], {}", entry.adjust));
    }
    const std::string jump = "jmp ", name = "target";
    AssemblyLine& last = code->lines.emplace_back();
    last.text = jump + name;
    last.uses.push_back({static_cast<std::uint32_t>(jump.size()), static_cast<std::uint32_t>(last.text.size()), &to});
    return c_.compound({code});
}

// The way into a virtual function from the table of another base: `this` is brought to what the function expects.
FunctionDeclaration* Lowering::thunk(const VirtualEntry& entry, FunctionDeclaration& to) {
    std::string name;
    if (entry.function == &to) {
        name = names_.of(entry);
    } else { // (a deleting destructor)
        decorated::FunctionType named = names_.function_type(*entry.function);
        named.result = decorated::make::pointer(decorated::make::basic(decorated::Basic::Void, {}, named.self_reach));
        named.parameters = {decorated::make::basic(decorated::Basic::UnsignedInt)};
        name = names_.of(*entry.function->of, decorated::Special::VectorDeletingDestructor, named, true,
                         decorated::Thunk{.by = entry.adjust, .displacement = entry.displacement});
    }
    FunctionDeclaration*& known = own_functions_[name];
    if (known != nullptr) return known;
    const Header h =
        entry.function == &to ? header_of(to) : Header{.type = to.function_type(), .self_last = unit_.target.is_16()};
    FunctionType type = *h.type;
    FunctionDeclaration* const f = own_function(name, type, true);
    known = f;
    if (type.variadic) {
        f->attributes.is_naked = true;
        f->options.checks_stack = false;
        f->body = jump_with_arguments(entry, to, type);
        return f;
    }
    std::vector<ParameterDeclaration*> all;
    for (const QualifiedType& p : type.parameters) all.push_back(parameter(c_, *f, "__a", p.type));
    ParameterDeclaration* const it = h.self_last ? all.back() : all.front();
    const Type* const self = it->type.type;
    const auto get = [&](VariableDeclaration* v) { return c_.load(c_.name(v)); };
    Expression* moved = get(it);
    if (entry.displacement) {
        auto* const less = unit_.arena.make<UnaryExpression>();
        less->type = c_.word();
        less->op = UnaryOperator::Minus;
        less->operand = c_.load(c_.part(get(it), *entry.displacement, c_.word()));
        moved = c_.plus(moved, less);
    }
    moved = c_.pointer(c_.plus(moved, -static_cast<std::int64_t>(entry.adjust)), self);
    std::vector<Expression*> arguments;
    for (ParameterDeclaration* p : all) arguments.push_back(p == it ? moved : get(p));
    Expression* const e = c_.call(&to, std::move(arguments), type.result.type);
    f->body = c_.compound({type.result->is_void() ? c_.statement(e) : c_.give_back(e)});
    return f;
}

// What a pointer to a virtual member function points at: it goes on to the function the object's table has.
Expression* Lowering::virtual_call(const FunctionDeclaration& function, const Type* as) {
    const std::uint32_t offset = virtual_call_offset(function, unit_.target).value_or(0);
    const bool is_16 = unit_.target.is_16();
    const bool far_call = is_16 && unit_.target.of_code(function.function_type()->distance) == Distance::Far;
    const auto is_far = [&](Distance d) { return is_16 && unit_.target.of_data(d) != Distance::Near; };
    const Distance own = function.function_type()->of_this.distance;
    const bool far_self = is_far(own != Distance::Default ? own : function.of->distance);
    const bool far_table = is_far(table_distance(function));
    const std::string name = decorated::virtual_call_name(offset, far_call, far_self, far_table);
    VariableDeclaration*& known = own_data_[name];
    if (known == nullptr) {
        // It jumps with the arguments as they are, which no function in C can do: the instructions themselves.
        std::vector<int> code;
        const auto add = [&](std::initializer_list<int> more) { code.insert(code.end(), more); };
        const bool is_short = offset < 128;
        if (!is_16) {
            add({0x8B, 0x01, 0xFF, is_short ? 0x60 : 0xA0}); // mov eax, [ecx]; jmp [eax + offset]
        } else {
            // (`this` is nearest to the return address)
            const int self = far_call ? 4 : 2;
            add({0x8B, 0xDC});                               // mov bx, sp
            add({0x36, far_self ? 0xC4 : 0x8B, 0x5F, self}); // les or mov bx, ss:[bx + self]
            if (far_self) add({0x26});                       // es:
            add({far_table ? 0xC4 : 0x8B, 0x1F});            // les or mov bx, [bx]
            if (far_table) add({0x26});
            add({0xFF, (far_call ? 0x6F : 0x67) + (is_short ? 0x00 : 0x40)}); // jmp [bx + offset]
        }
        for (int n = 0; n < (is_short ? 1 : is_16 ? 2 : 4); ++n) add({static_cast<int>(offset >> 8 * n & 0xFF)});
        const Type* const byte = c_.basic(TypeKind::UnsignedChar);
        std::vector<Expression*> values;
        for (const int b : code) values.push_back(c_.number(b, byte));
        known = table(name, byte, values);
        known->segment = unit_.arena.name("_CODE");
        if (far_call) known->type.qualifiers.distance = Distance::Far;
        made_.push_back(known);
    }
    return c_.pointer(c_.address(c_.name(known)), as);
}

} // namespace cb::build::front::cplusplus
