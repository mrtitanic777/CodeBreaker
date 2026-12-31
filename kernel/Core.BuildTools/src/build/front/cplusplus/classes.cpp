// Classes and their members, functions of one name, and what stands around them: extern "C", namespaces, using (see
// cplusplus.hpp).
#include <algorithm>
#include <format>
#include <utility>

#include "build/front/cplusplus/class_layout.hpp"
#include "build/front/cplusplus/cplusplus.hpp"
#include "build/front/literals.hpp"
#include "build/front/placing.hpp"
#include "build/front/warnings.hpp"

namespace cb::build::front::cplusplus {

std::unique_ptr<CppParts> make_cpp_parts(Unit& unit, std::string source, bool makes_c) {
    return std::make_unique<Cplusplus>(unit, std::move(source), makes_c);
}

namespace {

void add(Attributes& to, const Attributes& more) {
    to.is_export |= more.is_export;
    to.is_import |= more.is_import;
    to.is_thread |= more.is_thread;
    to.is_naked |= more.is_naked;
    to.is_common |= more.is_common;
    to.no_return |= more.no_return;
    to.loads_ds |= more.loads_ds;
    to.saves_registers |= more.saves_registers;
    to.is_interrupt |= more.is_interrupt;
}

std::string name_of(const FunctionDeclaration& f) {
    std::string name = f.name != nullptr ? *f.name : "";
    if (f.of == nullptr) return name;
    const std::string own = f.of->name != nullptr ? *f.of->name : "<unnamed>";
    if (f.special == SpecialMember::Constructor) name = own;
    if (f.special == SpecialMember::Destructor) name = "~" + own;
    if (f.special == SpecialMember::Conversion) name = "operator " + text_of(f.function_type()->result);
    return text_of_class(*f.of) + "::" + name;
}

} // namespace

// ---- classes

void Cplusplus::add_class_name(Scope& scope, ClassDeclaration* c) {
    scope.add_tag(c);
    // (a function or a variable of the name hides the class: struct stat and stat())
    const Declaration* const known = scope.find(c->name);
    if (c->name != nullptr && (known == nullptr || known->kind == DeclarationKind::Typedef)) scope.add(c);
}

QualifiedType Cplusplus::record(Parser& p, ClassKey key, Position at, Specifiers& specifiers) {
    Modifiers m = p.parse_modifiers();
    Inheritance inheritance = Inheritance::Unspecified;
    if (p.accept(Word::SingleInheritance)) inheritance = Inheritance::Single;
    if (p.accept(Word::MultipleInheritance)) inheritance = Inheritance::Multiple;
    if (p.accept(Word::VirtualInheritance)) inheritance = Inheritance::Virtual;
    const Qualifier q = read_qualifier(p);
    const Token name = p.peek();
    const bool has_name = p.at_name();
    std::vector<TemplateArgument*> arguments;
    TemplateDeclaration* of_template = nullptr;
    if (has_name) {
        p.take();
        if (p.at(Mark::Less)) {
            of_template =
                as<TemplateDeclaration>((q.is_there ? look_in(q, name.text) : look_up(p, name.text)).declaration);
            if (of_template != nullptr) {
                p.take();
                arguments = read_template_arguments(p);
            }
        }
    }
    const bool defines = p.at(Mark::LeftBrace) || (p.at(Mark::Colon) && has_name && class_read(p) == nullptr) ||
                         (p.at(Mark::Colon) && p.peek(1).kind == TokenKind::Name);
    if (!has_name && !defines) {
        p.syntax_error();
        return unit_.types.basic(TypeKind::Error);
    }
    if (of_template != nullptr && !defines) {
        ClassDeclaration* const c = make_class(p, *of_template, std::move(arguments), name.at);
        specifiers.defined = c;
        return c != nullptr ? c->type : unit_.types.basic(TypeKind::Error);
    }
    Scope* in = p.scope();
    Declaration* known = nullptr;
    if (q.is_there) {
        in = q.scope != nullptr ? q.scope : in;
        known = in->find_tag(name.text);
    } else if (of_template != nullptr) {
        in = of_template->scope;
    } else if (has_name && (defines || (p.at(Mark::Semicolon) && !specifiers.is_friend))) {
        known = in->find_tag(name.text);
    } else if (has_name) {
        known = find_tag(p, name.text);
        if (known == nullptr) {
            const Found f = look_up(p, name.text);
            const auto* const t = as<TypedefDeclaration>(f.declaration);
            known = t != nullptr ? class_of(t->type) : as<ClassDeclaration>(f.declaration);
        }
        // `struct X *p` with an X nobody knows: it is one of the file, or of the block
        if (known == nullptr && in->kind() != ScopeKind::Block && in->kind() != ScopeKind::Function) in = around(p);
        if (known == nullptr && specifiers.is_friend) in = around(p);
    }
    auto* c = as<ClassDeclaration>(known);
    if (known != nullptr && (c == nullptr || (c->key == ClassKey::Union) != (key == ClassKey::Union))) {
        unit_.diagnostics.error(name.at, 2011, "'" + *name.text + "' : 'struct/union/enum' type redefinition");
        if (p.at(Mark::LeftBrace)) p.skip_brackets();
        return unit_.types.basic(TypeKind::Error);
    }
    if (c == nullptr) {
        c = p.make<ClassDeclaration>(at);
        c->name = has_name ? name.text : nullptr;
        c->key = key;
        c->type = unit_.types.class_type(c);
        if (of_template != nullptr) {
            c->made_from = of_template;
            c->template_arguments = arguments;
            c->scope = in;
            of_template->made.push_back({arguments, c, true});
        } else {
            add_class_name(*in, c);
        }
        p.numbered();
    }
    if (inheritance != Inheritance::Unspecified && !c->is_defined) {
        c->inheritance = inheritance;
        c->inheritance_is_fixed = c->inheritance_is_said = true;
    }
    if (m.qualifiers.distance != Distance::Default) c->distance = m.qualifiers.distance;
    add(c->attributes, m.attributes);
    // (in 16 bits what is exported is far, whatever the memory model says: measured with 1.52c)
    if (c->attributes.is_export && unit_.target.is_16()) c->distance = Distance::Far;
    specifiers.defined = c;
    if (!defines) return c->type;
    if (c->is_defined || c->is_being_defined) {
        unit_.diagnostics.error(at, 2011, "'" + text_of_class(*c) + "' : 'struct/union/enum' type redefinition");
        while (!p.at(Mark::LeftBrace) && !p.peek().is_end()) p.take();
        p.skip_brackets();
        return c->type;
    }
    c->key = key;
    const Parser::InScope around_it(p, in->kind() == ScopeKind::Class || q.is_there ? in : p.scope());
    read_class(p, *c);
    return c->type;
}

void Cplusplus::read_bases(Parser& p, ClassDeclaration& c) {
    do {
        BaseClass b;
        b.at = p.peek().at;
        b.access = c.key == ClassKey::Class ? Access::Private : Access::Public;
        for (bool more = true; more;) {
            if (p.accept(Word::Virtual))
                b.is_virtual = true;
            else if (p.accept(Word::Public))
                b.access = Access::Public;
            else if (p.accept(Word::Protected))
                b.access = Access::Protected;
            else if (p.accept(Word::Private))
                b.access = Access::Private;
            else
                more = false;
        }
        const QualifiedType type = named_type(p);
        const ClassDeclaration* const base = type ? class_of(type) : nullptr;
        if (base == nullptr) {
            if (!type || !type->is_error()) p.syntax_error();
            if (p.at_name()) p.take();
            continue;
        }
        complete(p, *base);
        const std::string name = text_of_class(*base);
        if (!base->is_defined)
            unit_.diagnostics.error(b.at, 2504, "'" + name + "' : base class undefined");
        else if (base->key == ClassKey::Union || c.key == ClassKey::Union)
            unit_.diagnostics.error(b.at, 2569, "'" + name + "' : a union cannot be or have a base class");
        else if (std::ranges::any_of(c.bases, [&](const BaseClass& other) { return other.type == base->type; }))
            unit_.diagnostics.error(b.at, 2500,
                                    "'" + text_of_class(c) + "' : '" + name + "' is already a direct base class");
        else {
            b.type = base->type;
            c.bases.push_back(b);
        }
    } while (p.accept(Mark::Comma));
    if (unit_.target.is_16() && c.distance == Distance::Default) take_distance_of_bases(c);
}

// A class without a word of its own is near or far as what it is derived from.
void Cplusplus::take_distance_of_bases(ClassDeclaration& c) {
    if (c.bases.empty()) return;
    const auto distance_of = [](const BaseClass& b) { return as<ClassType>(b.type)->declaration->distance; };
    const Distance first = distance_of(c.bases.front());
    const auto is_near = [&](Distance d) { return unit_.target.of_data(d) == Distance::Near; };
    for (const BaseClass& b : c.bases)
        if (is_near(distance_of(b)) != is_near(first))
            unit_.diagnostics.error(b.at, 2269,
                                    "'" + text_of_class(c) + "' : different ambient model than base class '" +
                                        text_of_class(*as<ClassType>(b.type)->declaration) + "'");
    c.distance = first;
}

void Cplusplus::read_class(Parser& p, ClassDeclaration& c) {
    c.is_being_defined = true;
    c.packing = p.packing();
    c.has_displacements = unit_.has_displacements;
    ++classes_;
    Scope* const declared_in = std::exchange(declared_in_, nullptr);
    Scope* const declared_from = std::exchange(declared_from_, nullptr);
    // (the bases are looked for with the class itself in sight, but without its members)
    if (p.accept(Mark::Colon)) read_bases(p, c);
    if (!c.inheritance_is_fixed) c.inheritance = inheritance_of(c);
    c.members = p.new_scope(ScopeKind::Class, &c);
    {
        const Parser::InScope in(p, c.members);
        p.expect(Mark::LeftBrace);
        Access access = c.key == ClassKey::Class ? Access::Private : Access::Public;
        while (!p.at(Mark::RightBrace) && !p.peek().is_end()) {
            const bool is_label =
                (p.at(Word::Public) || p.at(Word::Protected) || p.at(Word::Private)) && p.peek(1).is(Mark::Colon);
            if (is_label) {
                access = p.at(Word::Public)      ? Access::Public
                         : p.at(Word::Protected) ? Access::Protected
                                                 : Access::Private;
                p.take();
                p.take();
                continue;
            }
            const std::uint32_t start = p.place();
            const std::size_t before = c.members->all().size();
            read_member(p, c, access);
            for (std::size_t i = before; i < c.members->all().size(); ++i)
                if (Declaration* const d = c.members->all()[i]; d->access == Access::None) d->access = access;
            if (p.place() == start) p.take();
        }
        p.expect(Mark::RightBrace);
        finish_class(p, c);
    }
    declared_in_ = declared_in;
    declared_from_ = declared_from;
    if (--classes_ == 0) read_waiting_bodies(p);
}

void Cplusplus::finish_class(Parser&, ClassDeclaration& c) {
    c.is_being_defined = false;
    c.is_defined = true;
    c.has_constructor = c.members->find(constructor_name(unit_.arena)) != nullptr;
    c.has_destructor = c.members->find(destructor_name(unit_.arena)) != nullptr;
    declare_missing_members(unit_, c);
    for (Declaration* const d : c.members->all())
        for (FunctionDeclaration* const f : functions_of(d))
            if (f->is_implicit && f->of == &c) add(f->attributes, c.attributes);
    if (!c.has_destructor)
        if (FunctionDeclaration* const f = destructor_of(c)) c.in_order.push_back(f);
    lay_out(c, unit_.types);
    check_member_pointers(c, c.at);
    // (Visual C++ 4.0 only says so where an object is made)
    if (unit_.target.version < 1000 && needs_first_values(c)) {
        const char* const key = c.key == ClassKey::Union ? "union" : c.key == ClassKey::Class ? "class" : "struct";
        unit_.diagnostics.error(c.at, 2610,
                                std::format("{} '{}' can never be instantiated; user-defined constructor is required",
                                            key, c.name != nullptr ? text_of_class(c) : "__unnamed"));
    }
    // A function in a table that nobody wrote: the class has no objects of its own.
    for (const VirtualTable& t : virtual_tables(c, unit_.target))
        c.is_abstract |= std::ranges::any_of(t.entries, [](const VirtualEntry& e) { return e.function->is_pure; });
    for (const Declaration* d : c.in_order) {
        const auto* const f = as<FunctionDeclaration>(d);
        if (f == nullptr || f->overrides == nullptr || f->special == SpecialMember::Destructor) continue;
        const QualifiedType mine = f->function_type()->result, theirs = f->overrides->function_type()->result;
        if (!semantics_ || semantics_->same(mine, theirs)) continue;
        unit_.diagnostics.error(f->at, 2555,
                                std::format("'{}' : overriding virtual function differs from '{}' only by return type",
                                            name_of(*f), name_of(*f->overrides)));
    }
}

bool Cplusplus::is_made(const ClassDeclaration& c) const {
    if (made_.contains(&c)) return true;
    for (const Scope* s = c.scope; s != nullptr; s = s->outer())
        if (const auto* const outer = as<ClassDeclaration>(s->owner())) return is_made(*outer);
    return false;
}

TokenRange Cplusplus::skip_body(Parser& p) {
    const std::uint32_t first = p.place();
    while (!p.at(Mark::LeftBrace) && !p.peek().is_end()) {
        if (p.at(Mark::LeftParenthesis))
            p.skip_brackets();
        else
            p.take();
    }
    return {first, p.skip_brackets().last};
}

void Cplusplus::read_body(Parser& p, FunctionDeclaration* f, TokenRange tokens) {
    f->is_defined = true;
    f->options = p.options();
    const Parser::Replay again(p, tokens);
    p.parse_function_body(f);
    in_classes_.push_back(f);
}

void Cplusplus::read_waiting_bodies(Parser& p) {
    std::vector<Waiting> bodies = std::exchange(waiting_, {});
    Scope* const declared_in = std::exchange(declared_in_, nullptr);
    Scope* const declared_from = std::exchange(declared_from_, nullptr);
    for (const Waiting& w : bodies) {
        const Parser::InScope in(p, w.scope);
        read_body(p, w.function, w.tokens);
    }
    declared_in_ = declared_in;
    declared_from_ = declared_from;
}

// ---- members

void Cplusplus::add_field(Parser&, ClassDeclaration& c, FieldDeclaration* f, const Specifiers& s, Access access) {
    f->of = &c;
    f->access = access;
    f->linkage = Linkage::Cpp;
    if (f->name != nullptr && c.members->find(f->name) != nullptr &&
        c.members->find(f->name)->kind != DeclarationKind::Class)
        unit_.diagnostics.error(f->at, 2086, "'" + text_of_class(c) + "::" + *f->name + "' : redefinition");
    if (f->type->is_class()) {
        const ClassDeclaration* const part = class_of(f->type);
        if (part->is_abstract)
            unit_.diagnostics.error(f->at, 2259,
                                    "'" + text_of_class(*part) +
                                        (unit_.target.version < 900
                                             ? "' : illegal attempt to instantiate abstract class"
                                             : "' : cannot instantiate abstract class due to following members:"));
    }
    f->type.qualifiers.distance = Distance::Default; // (a member is where its object is)
    f->type.qualifiers.based = nullptr;
    if (s.is_mutable && semantics_) semantics_->set_mutable(f);
    c.members->add(f);
    c.in_order.push_back(f);
    // The members of a union without a name are this class's.
    if (!f->is_unnamed_record) return;
    for (Declaration* d : class_of(f->type)->members->all()) {
        if (auto* const inner = as<UsingDeclaration>(d)) d = inner->target; // (of one inside it)
        if (d != nullptr && d->name != nullptr && !d->is_implicit && d->kind == DeclarationKind::Field &&
            c.members->find(d->name) == nullptr) {
            auto* const u = unit_.arena.make<UsingDeclaration>();
            u->name = d->name;
            u->at = d->at;
            u->access = d->access = access;
            u->target = d;
            c.members->add(u);
        }
    }
}

void Cplusplus::read_friend(Parser& p, ClassDeclaration& c) {
    p.take();
    const bool is_class = p.at(Word::Class) || p.at(Word::Struct) || p.at(Word::Union);
    if (p.at_name() && p.peek(1).is(Mark::Semicolon)) { // friend X;
        const Found f = look_up(p, p.peek().text);
        if (auto* const other = as<ClassDeclaration>(f.declaration)) {
            c.friends.push_back(other);
            p.take();
            p.take();
            return;
        }
    }
    Specifiers s;
    if (is_class) {
        // (`friend class X;` names one of the namespace)
        const std::uint32_t start = p.place();
        const ClassKey key = p.at(Word::Union)    ? ClassKey::Union
                             : p.at(Word::Struct) ? ClassKey::Struct
                                                  : ClassKey::Class;
        const Position at = p.take().at;
        s.is_friend = true;
        const QualifiedType type = record(p, key, at, s);
        if (ClassDeclaration* const other = class_of(type); other != nullptr && p.accept(Mark::Semicolon)) {
            c.friends.push_back(other);
            return;
        }
        p.rewind(start);
    }
    s = p.parse_specifiers();
    s.is_friend = true;
    do {
        const Declarator d = p.parse_declarator(s, DeclaratorUse::Named);
        if (!d.type->is_function() || d.name == nullptr) {
            unit_.diagnostics.error(d.at, 2571, "a friend must be a function or a class");
            p.skip_to_end_of_declaration();
            return;
        }
        FunctionDeclaration* const f = declare_function(p, s, d);
        c.friends.push_back(f);
        if (p.at(Mark::LeftBrace)) {
            f->is_inline = true;
            f->parameters = d.parameters;
            waiting_.push_back({f, skip_body(p), p.scope()});
            p.accept(Mark::Semicolon);
            return;
        }
    } while (p.accept(Mark::Comma));
    if (!p.expect(Mark::Semicolon)) p.skip_to_end_of_declaration();
}

void Cplusplus::read_member(Parser& p, ClassDeclaration& c, Access access) {
    if (p.accept(Mark::Semicolon)) return;
    if (p.at(Word::Friend)) return read_friend(p, c);
    if (p.at(Word::Using)) return read_using(p);
    if (p.at(Word::Template)) {
        unit_.diagnostics.error(p.peek().at, 2894, "templates cannot be declared inside a class");
        while (!p.at(Mark::LeftBrace) && !p.at(Mark::Semicolon) && !p.peek().is_end()) p.take();
        return p.skip_to_end_of_declaration();
    }
    const Specifiers s = p.parse_specifiers();
    if (p.at(Mark::Semicolon)) {
        p.take();
        // union { ... }; its members are this class's
        auto* const inner = as<ClassDeclaration>(s.defined);
        if (inner != nullptr && inner->name == nullptr && inner->is_defined) {
            auto* const f = p.make<FieldDeclaration>(s.at);
            f->type = s.type;
            f->is_unnamed_record = true;
            // (a union without a name is in the language)
            if (inner->key != ClassKey::Union) Warnings(unit_).of_nameless_record(p.last_token());
            add_field(p, c, f, s, access);
        }
        return;
    }
    means(p);
    do {
        if (p.accept(Mark::Colon)) { // int : 3;
            auto* const f = p.make<FieldDeclaration>(s.at);
            f->type = s.type;
            f->is_bit_field = true;
            f->bit_width = static_cast<std::uint8_t>(p.parse_constant());
            add_field(p, c, f, s, access);
            continue;
        }
        const Declarator d = p.parse_declarator(s, DeclaratorUse::Named);
        if (d.name == nullptr) {
            p.skip_to_end_of_declaration();
            return;
        }
        // A::x; gives a member of a base the access that holds here
        if (d.of != nullptr && !s.has_type && p.at(Mark::Semicolon)) {
            const auto* const base = as<ClassDeclaration>(d.of->owner());
            auto* const u = p.make<UsingDeclaration>(d.at);
            u->name = d.name;
            u->access = access;
            u->target = base != nullptr ? find_member(*base, d.name).declaration : nullptr;
            if (u->target != nullptr) {
                c.members->add(u);
                means(p).give_access(c, u->target, access);
                for (const FunctionDeclaration* f : functions_of(u->target)) means(p).give_access(c, f, access);
            } else
                unit_.diagnostics.error(d.at, 2039, "'" + *d.name + "' : is not a member of the base class");
            declared_in_ = nullptr;
            continue;
        }
        if (s.is_typedef) {
            p.declare(s, d);
            continue;
        }
        if (d.type->is_function()) {
            FunctionDeclaration* const f = declare_function(p, s, d);
            f->access = access;
            if (p.at(Mark::Assign) && p.peek(1).kind == TokenKind::Number) { // = 0
                p.take();
                p.take();
                f->is_pure = true;
                if (!f->is_virtual)
                    unit_.diagnostics.error(d.at, 2253,
                                            "'" + name_of(*f) + "' : pure specifier only applies to virtual function");
            }
            if (d.is_function && (p.at(Mark::LeftBrace) || p.at(Mark::Colon))) {
                f->is_inline = true;
                f->parameters = d.parameters;
                Waiting w{f, skip_body(p), p.scope()};
                if (is_made(c))
                    when_used_.push_back(w);
                else
                    waiting_.push_back(w);
                p.accept(Mark::Semicolon);
                return;
            }
            continue;
        }
        if (!s.has_type) {
            p.syntax_error();
            p.skip_to_end_of_declaration();
            return;
        }
        if (s.storage == Storage::Static) {
            auto* const v = p.make<VariableDeclaration>(d.at);
            v->name = d.name;
            v->type = d.type;
            v->linkage = Linkage::Cpp;
            v->is_pascal = p.is_pascal(d);
            v->storage = Storage::Extern;
            v->access = access;
            v->attributes = s.modifiers.attributes;
            add(v->attributes, d.modifiers.attributes);
            add(v->attributes, c.attributes);
            if (c.attributes.is_export && unit_.target.is_16() && v->type.qualifiers.distance == Distance::Default)
                v->type.qualifiers.distance = Distance::Far;
            v->order = p.numbered();
            if (c.members->find(d.name) != nullptr)
                unit_.diagnostics.error(d.at, 2086, "'" + text_of_class(c) + "::" + *d.name + "' : redefinition");
            c.members->add(v);
            c.in_order.push_back(v);
            continue;
        }
        auto* const f = p.make<FieldDeclaration>(d.at);
        f->name = d.name;
        f->type = d.type;
        if (p.accept(Mark::Colon)) {
            const std::int64_t width = p.parse_constant();
            f->is_bit_field = true;
            f->bit_width = static_cast<std::uint8_t>(width);
            if (!f->type->is_integer())
                unit_.diagnostics.error(
                    f->at, 2150, "'" + *f->name + "' : bit field must have type int, signed int or unsigned int");
            else if (width < 0 || width > static_cast<std::int64_t>(unit_.types.size_of(f->type)) * 8)
                unit_.diagnostics.error(f->at, 2034,
                                        "'" + *f->name + "' : type of bit field too small for number of bits");
        } else if (f->type->is_void() || !is_whole(p, f->type)) {
            unit_.diagnostics.error(f->at, 2079, "'" + *f->name + "' uses undefined class '" + text_of(f->type) + "'");
            continue;
        }
        // (a pointer to a member of this very class: from here on they all have the size it has now)
        if (has_known_form(f->type, f->at)) (void)unit_.types.size_of(f->type);
        if (!f->type->is_error()) add_field(p, c, f, s, access);
    } while (p.accept(Mark::Comma));
    if (!p.expect(Mark::Semicolon)) p.skip_to_end_of_declaration();
}

bool Cplusplus::is_whole(Parser& p, QualifiedType type) {
    while (const auto* const a = as<ArrayType>(type.type)) type = a->element;
    const ClassDeclaration* const c = class_of(type);
    if (c != nullptr) complete(p, *c);
    return c == nullptr || c->is_defined;
}

// ---- functions and variables

namespace {

// Whether a later declaration of a function is called as the first one said (measured with 1.52c and 2.0). A member's
// convention may be left out later, and in 16 bits nothing is said of one that is added.
bool means_the_same_call(const Unit& unit, const FunctionDeclaration& f, const FunctionType& before,
                         const FunctionType& now) {
    if (before.is_interrupt || now.is_interrupt) return true;
    const bool is_member = f.of != nullptr;
    const bool class_says_it = is_member && f.of->attributes.is_export;
    if (unit.target.is_16() && !class_says_it &&
        unit.target.of_code(before.distance) != unit.target.of_code(now.distance))
        return false;
    if (is_member)
        return unit.target.is_16() || now.convention == Convention::Default || now.convention == before.convention;
    return convention_of(unit, before, f.name) == convention_of(unit, now, f.name);
}

} // namespace

FunctionDeclaration* Cplusplus::declare_function(Parser& p, const Specifiers& s, const Declarator& d) {
    in_first_value_.reset();
    Semantics& means = this->means(p);
    ClassDeclaration* of = nullptr;
    Scope* scope = nullptr;
    if (d.of != nullptr) {
        scope = d.of;
        of = as<ClassDeclaration>(scope->owner());
    } else if (p.scope()->kind() == ScopeKind::Class && !s.is_friend) {
        scope = p.scope();
        of = as<ClassDeclaration>(scope->owner());
    } else {
        scope = around(p);
    }
    const bool is_member_here = of != nullptr && d.of == nullptr;

    FunctionType type = *static_cast<const FunctionType*>(d.type.type);
    if (d.special == SpecialMember::Constructor || d.special == SpecialMember::Destructor)
        type.result = unit_.types.basic(TypeKind::Void);
    if (d.special == SpecialMember::Conversion) type.result = d.converts_to;
    if (of != nullptr) type.record_as_in_c = false;
    // (1.52c calls `operator char *()` like a function that is no member)
    if (d.converts_to_written && unit_.target.is_16() && type.convention == Convention::Default)
        type.convention = unit_.target.convention;
    const bool is_exported = s.modifiers.attributes.is_export || d.modifiers.attributes.is_export ||
                             (of != nullptr && of->attributes.is_export);
    if (is_exported && unit_.target.is_16() && type.distance == Distance::Default) type.distance = Distance::Far;
    const bool new_or_delete = d.op == Operator::New || d.op == Operator::Delete;
    // (without a result's type it is an int, and Microsoft's compilers say nothing)
    const QualifiedType whole(unit_.types.function(type));

    // (in 16 bits a function for far objects and one for near ones are two)
    const bool is_for_far =
        unit_.target.is_16() && of != nullptr &&
        unit_.target.of_data(type.of_this.distance != Distance::Default ? type.of_this.distance : of->distance) !=
            Distance::Near;

    // (nor is an operator new that gives far memory the one that gives near memory)
    const auto makes_elsewhere = [&](const FunctionDeclaration& f) {
        if (!unit_.target.is_16() || of != nullptr || f.of != nullptr || d.op != Operator::New || f.op != d.op)
            return false;
        const auto there = [&](const FunctionType& one) {
            const auto* const memory = as<PointerType>(one.result.type);
            return memory != nullptr ? unit_.target.of_data(memory->to.qualifiers.distance) : Distance::Default;
        };
        return there(type) != there(*f.function_type());
    };

    // The one it is, when it was declared before.
    const auto goes_with = [&](const FunctionDeclaration& f) {
        const FunctionType& other = *f.function_type();
        if (f.special != d.special || f.op != d.op || f.is_implicit) return false;
        if (linkage_ == Linkage::C && f.linkage == Linkage::C && of == nullptr) return true;
        if (d.special == SpecialMember::Conversion && !means.same(type.result, other.result, true)) return false;
        if (makes_elsewhere(f)) return false;
        const bool same_this =
            f.is_static_member || (type.of_this.is_const == other.of_this.is_const &&
                                   type.of_this.is_volatile == other.of_this.is_volatile && is_for_far == f.is_for_far);
        return same_this && type.variadic == other.variadic &&
               std::ranges::equal(type.parameters, other.parameters,
                                  [&](QualifiedType a, QualifiedType b) { return means.same(a, b); });
    };
    Declaration* const known = scope->find(d.name);
    // f(int*) and f(int* const) are two functions to Microsoft's compilers. A declaration beside one written otherwise still
    // goes with it, but not a second body, nor a second member of a class.
    const auto points_alike = [&](const FunctionDeclaration& one) {
        const auto as_written = [](const FunctionType& a) { return a.written.empty() ? a.parameters : a.written; };
        return std::ranges::equal(as_written(type), as_written(*one.function_type()), [](QualifiedType a, QualifiedType b) {
            return as<PointerType>(a.type) == nullptr || as<PointerType>(b.type) == nullptr ||
                   (a.qualifiers.is_const == b.qualifiers.is_const && a.qualifiers.is_volatile == b.qualifiers.is_volatile);
        });
    };
    FunctionDeclaration* f = nullptr;
    for (FunctionDeclaration* one : functions_of(known)) {
        if (!goes_with(*one)) continue;
        if (points_alike(*one)) {
            f = one;
            break;
        }
        const bool is_second = is_member_here || (one->is_defined && p.at(Mark::LeftBrace));
        if (f == nullptr && !is_second) f = one;
    }
    // A function made of a template that is written here for these arguments.
    if (f == nullptr && known != nullptr && !is_member_here && of == nullptr && reading_template_ == nullptr) {
        std::vector<Declaration*> all;
        if (const auto* const several = as<OverloadsDeclaration>(known))
            all = several->functions;
        else
            all.push_back(known);
        for (Declaration* one : all) {
            auto* const t = as<TemplateDeclaration>(one);
            if (t == nullptr || d.template_arguments.empty()) continue;
            f = p.make<FunctionDeclaration>(d.at);
            f->name = d.name;
            f->scope = scope;
            f->linkage = Linkage::Cpp;
            f->made_from = t;
            f->template_arguments = d.template_arguments;
            f->type = whole;
            t->made.push_back({d.template_arguments, f, true});
        }
    }
    const bool is_new = f == nullptr;
    if (is_new) {
        if (d.of != nullptr && of != nullptr) {
            const bool has_name = !functions_of(known).empty();
            unit_.diagnostics.error(d.at, has_name ? 2511 : 2039,
                                    has_name ? "'" + text_of_class(*of) + "::" + *d.name +
                                                   "' : overloaded member function not found"
                                             : "'" + *d.name + "' : is not a member of '" + text_of_class(*of) + "'");
        } else if (known != nullptr && functions_of(known).empty() && known->kind != DeclarationKind::Overloads &&
                   known->kind != DeclarationKind::Template && known->kind != DeclarationKind::Class &&
                   known->kind != DeclarationKind::UsingDeclaration) {
            unit_.diagnostics.error(d.at, 2365,
                                    "'" + *d.name + "' : redefinition; previous definition was of another kind");
        }
        f = p.make<FunctionDeclaration>(d.at);
        f->name = d.name;
        f->type = whole;
        f->of = of;
        f->special = d.special;
        f->op = d.op;
        f->is_for_far = is_for_far;
        const bool is_main = of == nullptr && d.name != nullptr && *d.name == "main" && p.scope()->outer() == nullptr;
        f->linkage = of != nullptr ? Linkage::Cpp : is_main ? Linkage::C : linkage_;
        f->parameters = d.parameters;
        f->order = p.numbered();
        if (of != nullptr)
            f->is_static_member = s.storage == Storage::Static || new_or_delete;
        else
            f->storage = s.storage == Storage::Extern ? Storage::None : s.storage;    // (extern: below)
        if (of != nullptr) add(f->attributes, of->attributes);
        for (const FunctionDeclaration* one : functions_of(known)) {
            const bool same_parameters =
                std::ranges::equal(type.parameters, one->function_type()->parameters,
                                   [&](QualifiedType a, QualifiedType b) { return means.same(a, b); });
            if (linkage_ == Linkage::C && one->linkage == Linkage::C && of == nullptr)
                unit_.diagnostics.error(d.at, 2733,
                                        "second C linkage of overloaded function '" + *d.name + "' not allowed");
            else if (d.special != SpecialMember::Conversion && !one->is_implicit && same_parameters &&
                     type.variadic == one->function_type()->variadic && f->is_static_member != one->is_static_member)
                unit_.diagnostics.error(
                    d.at, 2686,
                    "'" + name_of(*f) +
                        "' : cannot overload static and non-static member functions with the same parameter types");
        }
        const bool is_for_other_memory = std::ranges::any_of(functions_of(known), [&](const FunctionDeclaration* one) {
            return makes_elsewhere(*one) && one->function_type()->parameters == type.parameters;
        });
        if (as<ClassDeclaration>(known) != nullptr && known->name == d.name)
            scope->add(f);
        else if (!is_for_other_memory) // (which one `new` calls the thing decides, not its name)
            add_function(unit_.arena, *scope, f);
        if (is_member_here) of->in_order.push_back(f);
        if (of == nullptr && p.scope() != scope && p.scope()->kind() != ScopeKind::Class) p.scope()->add(f);
    } else {
        const FunctionType& before = *f->function_type();
        if (is_member_here)
            unit_.diagnostics.error(d.at, 2535, "'" + name_of(*f) + "' : member function already defined or declared");
        if (!means.same(type.result, before.result) && !are_same(type.result.type, before.result.type))
            unit_.diagnostics.error(d.at, 2556,
                                    "'" + name_of(*f) + "' : overloaded functions only differ by return type");
        if (!means_the_same_call(unit_, *f, before, type)) p.other_modifiers(d.name, d.at);
        // What was said the first time need not be said again.
        if (type.convention == Convention::Default) type.convention = before.convention;
        type.record_as_in_c = before.record_as_in_c;
        if (type.distance == Distance::Default) type.distance = before.distance;
        if (type.of_this.distance == Distance::Default) type.of_this.distance = before.of_this.distance;
        f->type = unit_.types.function(type);
        // The names in a body that was read are those of its own parameters; a later declaration only adds first
        // values.
        const bool has_body = f->body != nullptr || p.function() == f;
        for (std::size_t i = 0; i < std::min(f->parameters.size(), d.parameters.size()); ++i) {
            Expression*& before_value = f->parameters[i]->default_value;
            Expression*& now = d.parameters[i]->default_value;
            if (now != nullptr && before_value != nullptr)
                unit_.diagnostics.error(
                    d.at, 2572,
                    std::format("'{}' : redefinition of default parameter : parameter {}", name_of(*f), i + 1));
            if (now == nullptr) now = before_value;
            if (has_body) before_value = now;
        }
        if (!has_body) f->parameters = d.parameters;
        if (of == nullptr && s.storage == Storage::Static) f->storage = Storage::Static;
        if (of == nullptr && p.scope() != scope && p.scope()->kind() != ScopeKind::Class &&
            p.scope()->find(d.name) == nullptr)
            p.scope()->add(f);
    }
    // An inline function that is declared extern somewhere is there for other files, too. Measured with 1.52c, 2.0 and 4.0: a declaration in a function
    // does not count, and extern "C" without braces does when it is no definition.
    const bool says_extern = s.storage == Storage::Extern || (only_declares_ && !p.at(Mark::LeftBrace));
    if (of == nullptr && p.function() == nullptr && says_extern && f->storage == Storage::None) f->storage = Storage::Extern;
    f->is_virtual |= s.is_virtual;
    f->is_explicit |= s.is_explicit;
    f->is_inline |= s.is_inline;
    add(f->attributes, s.modifiers.attributes);
    add(f->attributes, d.modifiers.attributes);
    if (d.modifiers.segment != nullptr) f->segment = d.modifiers.segment;
    if (const Based* const b = d.modifiers.qualifiers.based; b != nullptr && b->kind == Based::Kind::Segment)
        f->segment = b->segment;
    return f;
}

// A union without a name is a variable without one, and its members are names of the scope it is in.
VariableDeclaration* Cplusplus::nameless_union(Parser& p, const Specifiers& s) {
    auto* const c = as<ClassDeclaration>(s.defined);
    if (c == nullptr || c->name != nullptr || c->key != ClassKey::Union || c->members == nullptr) return nullptr;
    const bool is_in_function = p.function() != nullptr;
    if (s.is_typedef || s.storage == Storage::Extern || (!is_in_function && s.storage != Storage::Static))
        unit_.diagnostics.error(s.at, 2646, "global anonymous unions must be declared static");
    Semantics& means = this->means(p);
    Declarator d;
    d.at = s.at;
    d.name = unit_.arena.name("$U" + std::to_string(++unions_));
    d.type = s.type;
    auto* const v = as<VariableDeclaration>(p.declare(s, d));
    if (v == nullptr) return nullptr;
    v->is_used = true;
    for (Declaration* const one : c->members->all()) {
        const auto* const inner = as<UsingDeclaration>(one);
        auto* const field = as<FieldDeclaration>(inner != nullptr ? inner->target : one);
        if (field == nullptr || field->name == nullptr) continue;
        if (p.scope()->find(field->name) != nullptr) {
            unit_.diagnostics.error(field->at, 2371, "'" + *field->name + "' : redefinition; different basic types");
            continue;
        }
        auto* const u = p.make<UsingDeclaration>(field->at);
        u->name = field->name;
        u->target = field;
        p.scope()->add(u);
        means.set_variable_of(field, v);
    }
    return v;
}

VariableDeclaration* Cplusplus::declare_variable(Parser& p, const Specifiers& s, const Declarator& d) {
    in_first_value_.reset();
    if (d.of == nullptr) return nullptr;
    Declaration* const known = find_here(d.of, d.name).declaration;
    auto* const v = as<VariableDeclaration>(known);
    if (v == nullptr || v->scope != d.of) {
        const auto* const c = as<ClassDeclaration>(d.of->owner());
        unit_.diagnostics.error(d.at, 2039,
                                "'" + *d.name + "' : is not a member of '" +
                                    (c != nullptr ? text_of_class(*c) : "the namespace") + "'");
        auto* const none = p.make<VariableDeclaration>(d.at);
        none->name = d.name;
        none->type = d.type;
        return none;
    }
    if (v->is_pascal != p.is_pascal(d))
        p.other_modifiers(d.name, d.at);
    else if (p.goes_with(v, d.type, d.name, d.at))
        v->type = p.expressions().merged(v->type, d.type);
    if (d.type.qualifiers.distance != Distance::Default) v->type.qualifiers.distance = d.type.qualifiers.distance;
    if (s.storage == Storage::Extern && d.of->kind() != ScopeKind::Class) return v;
    if (v->is_defined) {
        unit_.diagnostics.error(d.at, 2374, "'" + *d.name + "' : multiple initialization");
        return v;
    }
    v->storage = Storage::None;
    v->is_defined = true;
    v->at = d.at;
    unit_.defined.push_back(v);
    return v;
}

// ---- what stands around declarations

bool Cplusplus::read_linkage(Parser& p) {
    if (!p.at(Word::Extern) || p.peek(1).kind != TokenKind::Text) return false;
    p.take();
    const Token text = p.take();
    const std::string which = read_characters(unit_, *text.text, text.at).bytes;
    if (which != "C" && which != "C++")
        unit_.diagnostics.error(text.at, 2537, "'" + which + "' : illegal linkage specification");
    const Linkage before = std::exchange(linkage_, which == "C" ? Linkage::C : Linkage::Cpp);
    if (p.accept(Mark::LeftBrace)) {
        while (!p.at(Mark::RightBrace) && !p.peek().is_end()) read_declaration(p);
        p.expect(Mark::RightBrace);
    } else {
        const bool outer = std::exchange(only_declares_, true);
        read_declaration(p);
        only_declares_ = outer;
    }
    linkage_ = before;
    return true;
}

void Cplusplus::read_namespace(Parser& p) {
    const Position at = p.take().at;
    const Name name = p.at_name() ? p.take().text : nullptr;
    if (name != nullptr && p.accept(Mark::Assign)) {
        const Qualifier q = read_qualifier(p);
        const Token of = p.take();
        auto* const n = as<NamespaceDeclaration>(
            of.kind != TokenKind::Name ? nullptr
                                       : (q.is_there ? look_in(q, of.text) : look_up(p, of.text)).declaration);
        if (n == nullptr) {
            unit_.diagnostics.error(of.at, 2653, "'" + *of.text + "' : is not a class or namespace name");
        } else {
            auto* const a = p.make<NamespaceAliasDeclaration>(at);
            a->name = name;
            a->of = n;
            p.scope()->add(a);
        }
        p.expect(Mark::Semicolon);
        return;
    }
    NamespaceDeclaration* n = nullptr;
    if (name != nullptr) {
        n = as<NamespaceDeclaration>(p.scope()->find(name));
    } else {
        for (NamespaceDeclaration* used : p.scope()->used())
            if (used->name == nullptr && used->scope == p.scope()) n = used;
    }
    if (n == nullptr) {
        n = p.make<NamespaceDeclaration>(at);
        n->name = name;
        n->members = p.new_scope(ScopeKind::Namespace, n);
        p.scope()->add(n);
        if (name == nullptr) p.scope()->used().push_back(n);
    }
    p.expect(Mark::LeftBrace);
    const Parser::InScope in(p, n->members);
    while (!p.at(Mark::RightBrace) && !p.peek().is_end()) read_declaration(p);
    p.expect(Mark::RightBrace);
}

void Cplusplus::read_using(Parser& p) {
    const Position at = p.take().at;
    const bool is_namespace = p.accept(Word::Namespace);
    const Qualifier q = read_qualifier(p);
    Declarator d;
    if (p.at(Word::Operator))
        read_operator(p, d);
    else if (p.at_name())
        d.name = p.take().text;
    else
        p.syntax_error();
    if (d.name != nullptr && !q.is_wrong) {
        Declaration* const found = (q.is_there ? look_in(q, d.name) : look_up(p, d.name)).declaration;
        if (is_namespace) {
            if (auto* const n = as<NamespaceDeclaration>(found))
                p.scope()->used().push_back(n);
            else
                unit_.diagnostics.error(at, 2871, "'" + *d.name + "' : does not exist or is not a namespace");
        } else if (found == nullptr) {
            unit_.diagnostics.error(at, 2039, "'" + *d.name + "' : is not a member of the namespace or class");
        } else if (p.function() != nullptr && p.scope()->find(d.name) != nullptr && functions_of(found).empty()) {
            unit_.diagnostics.error(at, 2874, "using-declaration causes a multiple declaration of '" + *d.name + "'");
        } else {
            auto* const u = p.make<UsingDeclaration>(at);
            u->name = d.name;
            u->target = found;
            p.scope()->add(u);
        }
    }
    if (!p.expect(Mark::Semicolon)) p.skip_to_end_of_declaration();
}

void Cplusplus::read_declaration(Parser& p) {
    p.parse_external_declaration();
    in_first_value_.reset();
}

bool Cplusplus::external_declaration(Parser& p) {
    in_first_value_.reset();
    declared_in_ = declared_from_ = nullptr;
    check_member_pointers(p.peek().at);
    means(p);
    if (read_linkage(p)) return true;
    if (p.at(Word::Namespace)) return read_namespace(p), true;
    if (p.at(Word::Using)) return read_using(p), true;
    if (p.at(Word::Template) || (p.at(Word::Extern) && p.word(1) == Word::Template)) return read_template(p), true;
    return false;
}

} // namespace cb::build::front::cplusplus
