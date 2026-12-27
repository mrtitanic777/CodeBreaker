#include <algorithm>
#include <array>

#include "sema_internal.hpp"

namespace cb::translate::frontends::swift {

namespace typed {

bool is_integer(Prim p) { return p >= Prim::I8 && p <= Prim::U64; }
bool is_signed(Prim p) { return p >= Prim::I8 && p <= Prim::I64; }
bool is_float(Prim p) { return p == Prim::F32 || p == Prim::F64; }
unsigned bits_of(Prim p) {
    switch (p) {
        case Prim::I8: case Prim::U8: return 8;
        case Prim::I16: case Prim::U16: return 16;
        case Prim::I32: case Prim::U32: case Prim::F32: return 32;
        case Prim::I64: case Prim::U64: case Prim::F64: return 64;
        default: return 0;
    }
}

std::string to_text(Type t) {
    if (t == nullptr) return "?";
    const auto list = [](const Ty& of) {
        std::string s;
        for (std::size_t i = 0; i < of.args.size(); ++i) {
            if (i > 0) s += ", ";
            if (i < of.labels.size() && !of.labels[i].empty()) s += of.labels[i] + ": ";
            if (i < of.inout.size() && of.inout[i]) s += "inout ";
            s += to_text(of.args[i]);
        }
        return s;
    };
    switch (t->form) {
        case TypeForm::Nominal: {
            if (t->nominal->of_prelude && t->args.size() == 1 && t->nominal->name == "Optional") {
                const bool wrap = t->args[0]->form == TypeForm::Function || t->args[0]->form == TypeForm::Existential;
                return (wrap ? "(" + to_text(t->args[0]) + ")" : to_text(t->args[0])) + "?";
            }
            if (t->nominal->of_prelude && t->nominal->name == "Array") return "[" + list(*t) + "]";
            if (t->nominal->of_prelude && t->nominal->name == "Dictionary") return "[" + to_text(t->args[0]) + ": " + to_text(t->args[1]) + "]";
            return t->nominal->path + (t->args.empty() ? "" : "<" + list(*t) + ">");
        }
        case TypeForm::Tuple: return "(" + list(*t) + ")";
        case TypeForm::Function: return "(" + list(*t) + ")" + (t->throws ? " throws" : "") + " -> " + to_text(t->result);
        case TypeForm::Existential: {
            if (t->protocols.empty()) return "Any";
            std::string s = "any ";
            for (std::size_t i = 0; i < t->protocols.size(); ++i) s += (i > 0 ? " & " : "") + t->protocols[i]->path;
            return s;
        }
        case TypeForm::Metatype: return to_text(t->args[0]) + ".Type";
        case TypeForm::Variable: return t->name.starts_with('?') ? t->name.substr(1) : t->name;
        case TypeForm::Dependent: return to_text(t->args[0]) + "." + t->name;
    }
    return "?";
}

}  // namespace typed

using Impl = Sema::Impl;

bool has_modifier(const Decl& d, std::string_view word) { return std::ranges::find(d.modifiers, word) != d.modifiers.end(); }

std::string_view attribute(const Decl& d, std::string_view name) {   // what `@_prim("i64")` says: `i64`
    for (const std::string& m : d.modifiers)
        if (m.starts_with(name) && m.size() > name.size() && m[name.size()] == '(') {
            std::string_view v = std::string_view(m).substr(name.size() + 1);
            v.remove_suffix(1);
            return v;
        }
    return {};
}

namespace {

ty::Prim prim_named(std::string_view text) {
    constexpr std::array<std::pair<std::string_view, ty::Prim>, 16> kNames = {{{"bool", ty::Prim::Bool}, {"i8", ty::Prim::I8}, {"i16", ty::Prim::I16}, {"i32", ty::Prim::I32},
        {"i64", ty::Prim::I64}, {"u8", ty::Prim::U8}, {"u16", ty::Prim::U16}, {"u32", ty::Prim::U32}, {"u64", ty::Prim::U64}, {"f32", ty::Prim::F32}, {"f64", ty::Prim::F64},
        {"string", ty::Prim::String}, {"character", ty::Prim::Character}, {"buffer", ty::Prim::Buffer}, {"pointer", ty::Prim::Pointer}, {"never", ty::Prim::Never}}};
    for (const auto& [n, p] : kNames)
        if (n == text) return p;
    return ty::Prim::None;
}

const std::string* simple_name(const Type* t) {
    const auto* n = t != nullptr ? std::get_if<NamedType>(&t->form) : nullptr;
    return n != nullptr && n->outer == nullptr ? &n->name : nullptr;
}

constexpr std::array<std::string_view, 4> kMarkers = {"Sendable", "Copyable", "Escapable", "BitwiseCopyable"};   // protocols that ask for nothing

}  // namespace

// ---- making types

ty::Type Impl::make(ty::Ty t) {
    std::vector<std::uintptr_t> key{static_cast<std::uintptr_t>(t.form), reinterpret_cast<std::uintptr_t>(t.nominal), t.throws ? 1u : 0u, reinterpret_cast<std::uintptr_t>(t.result), t.args.size()};
    for (const ty::Type a : t.args) key.push_back(reinterpret_cast<std::uintptr_t>(a));
    for (const ty::Nominal* p : t.protocols) key.push_back(reinterpret_cast<std::uintptr_t>(p));
    for (const bool b : t.inout) key.push_back(b ? 3 : 2);
    const auto add_text = [&](const std::string& s) {
        key.push_back(s.size());
        for (const char c : s) key.push_back(static_cast<unsigned char>(c));
    };
    bool labelled = false;
    for (const std::string& l : t.labels) labelled |= !l.empty();
    if (!labelled) t.labels.clear();
    for (const std::string& l : t.labels) add_text(l);
    add_text(t.name);
    const auto [at, fresh] = types.try_emplace(std::move(key), nullptr);
    if (fresh) {
        t.id = static_cast<std::uint32_t>(types.size());
        at->second = arena.make<ty::Ty>(std::move(t));
    }
    return at->second;
}
ty::Type Impl::nominal(const ty::Nominal* n, std::vector<ty::Type> args) {
    ty::Ty t{.form = ty::TypeForm::Nominal, .nominal = n, .args = std::move(args)};
    return make(std::move(t));
}
ty::Type Impl::prelude(std::string_view name, std::vector<ty::Type> args) {
    const auto at = top_types.find(name);
    if (at == top_types.end() || !at->second->of_prelude) throw Error("the Swift prelude has no type " + std::string(name));
    return nominal(at->second, std::move(args));
}
ty::Type Impl::tuple(std::vector<ty::Type> elements, std::vector<std::string> labels) {
    if (elements.size() == 1) return elements[0];
    ty::Ty t{.form = ty::TypeForm::Tuple, .args = std::move(elements), .labels = std::move(labels)};
    return make(std::move(t));
}
ty::Type Impl::function(std::vector<ty::Type> params, ty::Type result, bool throws, std::vector<bool> inout) {
    inout.resize(params.size());
    ty::Ty t{.form = ty::TypeForm::Function, .args = std::move(params), .inout = std::move(inout), .result = result, .throws = throws};
    return make(std::move(t));
}
ty::Type Impl::existential(std::vector<const ty::Nominal*> protocols) {
    std::ranges::sort(protocols, {}, &ty::Nominal::path);
    protocols.erase(std::unique(protocols.begin(), protocols.end()), protocols.end());
    ty::Ty t{.form = ty::TypeForm::Existential, .protocols = std::move(protocols)};
    return make(std::move(t));
}
ty::Type Impl::metatype(ty::Type of) {
    ty::Ty t{.form = ty::TypeForm::Metatype, .args = {of}};
    return make(std::move(t));
}
ty::Type Impl::variable(std::string name) {
    ty::Ty t{.form = ty::TypeForm::Variable, .name = std::move(name)};
    return make(std::move(t));
}
ty::Type Impl::dependent(ty::Type of, std::string name) {
    ty::Ty t{.form = ty::TypeForm::Dependent, .args = {of}, .name = std::move(name)};
    return make(std::move(t));
}

bool Impl::is(ty::Type t, std::string_view prelude_name) { return t != nullptr && t->form == ty::TypeForm::Nominal && t->nominal->of_prelude && t->nominal->name == prelude_name; }
bool Impl::open(ty::Type t) {
    if (t == nullptr) return true;
    if (t->form == ty::TypeForm::Variable || t->form == ty::TypeForm::Dependent) return true;
    for (const ty::Type a : t->args)
        if (open(a)) return true;
    return t->form == ty::TypeForm::Function && open(t->result);
}

// ---- declarations

Impl::Impl(Arena& a, std::vector<Source> list) : arena(a), sources(std::move(list)) {
    // the types first, so that extensions find them wherever they stand
    for (const Source& s : sources) {
        file = s.file;
        for (const swift::Stmt* st : s.body)
            if (const auto* d = std::get_if<DeclStmt>(&st->form))
                if (const auto* t = std::get_if<TypeDecl>(&d->decl->form); t != nullptr && t->kind != TypeKind::Extension) {
                    ty::Nominal* n = declare(*t, *d->decl, nullptr, s);
                    if (!top_types.emplace(n->name, n).second && !s.prelude) {
                        if (!top_types[n->name]->of_prelude) fail(d->decl->at, "the type '" + n->name + "' is declared twice");
                        top_types[n->name] = n;
                    }
                }
    }
    for (const Source& s : sources)
        for (const Decl* d : s.local_types) {
            file = s.file;
            const auto& t = std::get<TypeDecl>(d->form);
            if (t.kind == TypeKind::Extension) fail(d->at, "an extension belongs at the program's top level");
            ty::Nominal* n = declare(t, *d, nullptr, s);
            if (const auto [at, fresh] = top_types.emplace(n->name, n); !fresh) {
                if (!at->second->of_prelude) fail(d->at, "two types named '" + n->name + "', one of them inside a function, are not supported yet");
                at->second = n;
            }
        }
    for (const Source& s : sources) collect(s);
    find_overridden();
}

void Impl::collect(const Source& s) {
    file = s.file;
    for (const swift::Stmt* st : s.body) {
        const auto* ds = std::get_if<DeclStmt>(&st->form);
        if (ds == nullptr) continue;
        const Decl& d = *ds->decl;
        if (const auto* t = std::get_if<TypeDecl>(&d.form); t != nullptr && t->kind == TypeKind::Extension) {
            ty::Nominal* n = nominal_named(*t->name);
            if (n == nullptr) fail(d.at, "there is no type '" + to_text(*t->name) + "' to extend");
            source_of_type[t] = &s;
            for (const Type* i : t->inherits) n->inherits.push_back({i, t});
            add_members(*n, t->members, t, s);
        } else if (const auto* f = std::get_if<FunctionDecl>(&d.form)) {
            top_functions.emplace(f->name, &d);
            source_of[&d] = &s;
        } else if (const auto* al = std::get_if<AliasDecl>(&d.form)) top_aliases[al->name] = al;
        else if (const auto* v = std::get_if<VariableDecl>(&d.form); v != nullptr && v->bindings.size() == 1 && has_accessors(v->bindings[0])) {
            if (top_level == nullptr) {
                auto* holder = arena.make<TypeDecl>();
                holder->kind = TypeKind::Struct;
                holder->name = arena.make<Type>(Type{d.at, NamedType{nullptr, "top", {}}});
                top_level = declare(*holder, d, nullptr, s);
            }
            add_members(*top_level, {&d}, nullptr, s);
            top_level->members.back().is_static = true;
        }
    }
}

ty::Nominal* Impl::declare(const TypeDecl& d, const Decl& at, ty::Nominal* outer, const Source& s) {
    auto* n = arena.make<ty::Nominal>();
    n->name = *simple_name(d.name);
    n->path = outer != nullptr ? outer->path + "." + n->name : n->name;
    n->kind = d.kind;
    n->decl = &d;
    n->outer = outer;
    n->prim = s.prelude ? prim_named(attribute(at, "@_prim")) : ty::Prim::None;
    n->params = d.generics.params;
    if (outer != nullptr) n->param_names = outer->param_names;
    for (const GenericParam& p : n->params) n->param_names.push_back(p.name);
    n->of_prelude = s.prelude;
    n->id = static_cast<std::uint32_t>(nominals.size());
    if (d.kind == TypeKind::Actor) fail(at.at, "actors are not supported yet");
    nominals.push_back(n);
    source_of_type[&d] = &s;
    for (const Type* i : d.inherits) n->inherits.push_back({i, nullptr});
    add_members(*n, d.members, nullptr, s);
    return n;
}

void Impl::add_members(ty::Nominal& n, const std::vector<const Decl*>& list, const TypeDecl* extension, const Source& s) {
    const auto add = [&](ty::Member m, const Decl& d) {
        m.decl = &d;
        m.owner = &n;
        m.extension = extension;
        source_of[&d] = &s;
        n.by_name.emplace(m.name, n.members.size());
        n.members.push_back(std::move(m));
    };
    for (const Decl* dp : list) {
        const Decl& d = *dp;
        const bool is_static = has_modifier(d, "static") || has_modifier(d, "class");
        if (const auto* v = std::get_if<VariableDecl>(&d.form)) {
            for (const VariableBinding& b : v->bindings) {
                const auto* name = std::get_if<BindPattern>(&b.pattern->form);
                if (name == nullptr) fail(b.pattern->at, "a property is one name");
                bool stored = n.kind != TypeKind::Protocol;
                for (const Accessor& a : b.accessors)
                    if (a.kind == "get" || a.kind == "unsafeAddress") stored = false;
                if (has_modifier(d, "override")) stored = false;   // (what it holds is the class's above: stored_accessor)
                if (stored && !is_static && extension != nullptr) fail(d.at, "an extension cannot hold a stored property");
                if (stored && !is_static && n.kind == TypeKind::Enum) fail(d.at, "an enumeration cannot hold a stored property");
                add({.kind = ty::MemberKind::Variable, .name = name->name, .binding = &b, .is_static = is_static, .constant = v->constant, .stored = stored}, d);
            }
        } else if (const auto* f = std::get_if<FunctionDecl>(&d.form)) {
            const auto kind = f->kind == FunctionKind::Function ? ty::MemberKind::Function
                              : f->kind == FunctionKind::Subscript ? ty::MemberKind::Subscript
                              : f->kind == FunctionKind::Deinitializer ? ty::MemberKind::Deinitializer
                                                                       : ty::MemberKind::Initializer;
            const std::string name = kind == ty::MemberKind::Function ? f->name : kind == ty::MemberKind::Subscript ? "subscript" : kind == ty::MemberKind::Initializer ? "init" : "deinit";
            add({.kind = kind, .name = name, .is_static = is_static || kind == ty::MemberKind::Initializer, .mutating = has_modifier(d, "mutating")}, d);
        } else if (const auto* c = std::get_if<EnumCaseDecl>(&d.form)) {
            for (const EnumElement& e : c->elements) add({.kind = ty::MemberKind::Case, .name = e.name, .element = &e, .index = n.cases++, .is_static = true}, d);
        } else if (const auto* t = std::get_if<TypeDecl>(&d.form)) {
            if (t->kind == TypeKind::Extension) fail(d.at, "an extension belongs at the program's top level");
            ty::Nominal* inner = declare(*t, d, &n, s);
            add({.kind = ty::MemberKind::Type, .name = inner->name, .is_static = true, .type = inner}, d);
        } else if (const auto* a = std::get_if<AliasDecl>(&d.form)) {
            add({.kind = ty::MemberKind::Alias, .name = a->name, .is_static = true}, d);
        } else fail(d.at, "this is not a member of a type");
    }
}

ty::Nominal* Impl::nominal_named(const Type& t) {
    if (const auto* a = std::get_if<ArrayTypeForm>(&t.form); a != nullptr) return top_types.find("Array")->second;
    const auto* n = std::get_if<NamedType>(&t.form);
    if (n == nullptr) return nullptr;
    if (n->outer == nullptr) {
        if (const auto al = top_aliases.find(n->name); al != top_aliases.end()) return nominal_named(*al->second->type);
        const auto at = top_types.find(n->name);
        return at == top_types.end() ? nullptr : at->second;
    }
    ty::Nominal* outer = nominal_named(*n->outer);
    if (outer == nullptr) return nullptr;
    const auto [from, to] = outer->by_name.equal_range(n->name);
    for (auto i = from; i != to; ++i)
        if (outer->members[i->second].kind == ty::MemberKind::Type) return outer->members[i->second].type;
    return nullptr;
}
const ty::Nominal* Impl::protocol_named(std::string_view name) const {
    const auto at = top_types.find(name);
    if (at == top_types.end() || at->second->kind != TypeKind::Protocol) throw Error("the Swift prelude has no protocol " + std::string(name));
    return at->second;
}
ty::Nominal* Impl::syntactic_base(const ty::Nominal& n) {
    if (n.kind != TypeKind::Class) return nullptr;
    for (const auto& i : n.inherits)
        if (ty::Nominal* b = nominal_named(*i.type); b != nullptr && b->kind == TypeKind::Class) return b;
    return nullptr;
}
bool has_accessors(const VariableBinding& b) {
    return std::ranges::any_of(b.accessors, [](const Accessor& a) { return a.kind == "get" || a.kind == "willSet" || a.kind == "didSet"; });
}
bool same_member(const ty::Member& a, const ty::Member& b) {
    if (a.kind != b.kind || a.name != b.name || a.is_static != b.is_static) return false;
    const auto *f = std::get_if<FunctionDecl>(&a.decl->form), *g = std::get_if<FunctionDecl>(&b.decl->form);
    if (f == nullptr || g == nullptr) return true;
    return std::ranges::equal(f->params, g->params, [](const Param& p, const Param& q) { return p.label == q.label && to_text(*p.type) == to_text(*q.type); });
}
void Impl::find_overridden() {
    for (const ty::Nominal* n : nominals)
        for (const ty::Member& m : n->members) {
            if (!has_modifier(*m.decl, "override") || m.kind == ty::MemberKind::Initializer) continue;
            bool found = false;
            for (const ty::Nominal* b = syntactic_base(*n); b != nullptr; b = syntactic_base(*b))
                for (const ty::Member& o : b->members)
                    if (same_member(o, m)) {
                        overridden.insert(o.decl);
                        found = true;
                    }
            if (!found) {
                file = source_of[m.decl]->file;
                fail(m.decl->at, "'" + m.name + "' overrides nothing: no class above " + n->path + " has it");
            }
        }
}
const Source* Impl::source_of_member(const ty::Member& m) const { return source_of.at(m.decl); }

// ---- what a written type means

TypeNames Impl::names_of(ty::Type t) {
    TypeNames out;
    out.self = t;
    if (t->form == ty::TypeForm::Nominal) {
        out.in = t->nominal;
        for (std::size_t i = 0; i < t->args.size() && i < t->nominal->param_names.size(); ++i) out.known[t->nominal->param_names[i]] = t->args[i];
    }
    return out;
}
TypeNames Impl::names_in(const ty::Member& m, ty::Type self) {
    TypeNames out = names_of(self);
    out.in = m.owner;
    return out;
}

ty::Type Impl::resolve(const Type& t, const TypeNames& n) {
    const auto elements = [&](const std::vector<TupleTypeElement>& list, std::vector<ty::Type>& types_, std::vector<std::string>& labels, std::vector<bool>& inout) {
        for (const TupleTypeElement& e : list) {
            const Type* of = e.type;
            bool in = false;
            while (const auto* q = std::get_if<QualifiedType>(&of->form)) {
                if (q->word == "inout") in = true;
                else if (!q->word.starts_with('@')) break;
                of = q->of;
            }
            types_.push_back(resolve(*of, n));
            labels.push_back(e.label.value_or("") == "_" ? "" : e.label.value_or(""));
            inout.push_back(in);
        }
    };
    if (const auto* m = std::get_if<NamedType>(&t.form)) return resolve_name(t, *m, n);
    if (const auto* o = std::get_if<OptionalType>(&t.form)) return optional(resolve(*o->of, n));
    if (const auto* a = std::get_if<ArrayTypeForm>(&t.form)) return prelude("Array", {resolve(*a->element, n)});
    if (const auto* d = std::get_if<DictionaryType>(&t.form)) return prelude("Dictionary", {resolve(*d->key, n), resolve(*d->value, n)});
    std::vector<ty::Type> list;
    std::vector<std::string> labels;
    std::vector<bool> inout;
    if (const auto* u = std::get_if<TupleTypeForm>(&t.form)) {
        elements(u->elements, list, labels, inout);
        return tuple(std::move(list), std::move(labels));
    }
    if (const auto* f = std::get_if<FunctionType>(&t.form)) {
        if (f->async) fail(t.at, "async functions are not supported yet");
        elements(f->params, list, labels, inout);
        return function(std::move(list), resolve(*f->result, n), f->throws, std::move(inout));
    }
    if (const auto* c = std::get_if<CompositionType>(&t.form)) {
        std::vector<const ty::Nominal*> all;
        for (const Type* p : c->parts) {
            const ty::Type r = resolve(*p, n);
            if (r->form != ty::TypeForm::Existential) fail(p->at, "a class joined with protocols is not supported yet");
            all.insert(all.end(), r->protocols.begin(), r->protocols.end());
        }
        return existential(std::move(all));
    }
    const auto& q = std::get<QualifiedType>(t.form);
    return resolve(*q.of, n);
}

ty::Type Impl::resolve_open(const Type& t) {
    if (const auto* n = std::get_if<NamedType>(&t.form); n != nullptr && n->outer == nullptr)
        if (const ty::Type r = find_type(n->name, names, n->args, t.at)) return r;
    return resolve(t, names);
}
ty::Type Impl::resolve_name(const Type& at, const NamedType& t, const TypeNames& n) {
    ty::Type out = nullptr;
    if (t.outer != nullptr) {
        const auto* o = std::get_if<NamedType>(&t.outer->form);
        const bool module = o != nullptr && o->outer == nullptr && (o->name == "Swift" || o->name == "Foundation") && find_type(o->name, n, {}, at.at) == nullptr;
        if (module) out = find_type(t.name, TypeNames{}, t.args, at.at);
        else {
            const ty::Type outer = resolve(*t.outer, n);
            if (t.name == "Type") return metatype(outer);
            if (outer->form == ty::TypeForm::Variable || outer->form == ty::TypeForm::Dependent) return dependent(outer, t.name);
            out = member_type(outer, t.name, at.at);
            if (out != nullptr && !t.args.empty()) {
                std::vector<ty::Type> args(out->args.begin(), out->args.end() - static_cast<std::ptrdiff_t>(std::min(out->args.size(), t.args.size())));
                for (const Type* a : t.args) args.push_back(resolve(*a, n));
                out = nominal(out->nominal, std::move(args));
            }
        }
    } else out = find_type(t.name, n, t.args, at.at);
    if (out == nullptr) fail(at.at, "there is no type '" + to_text(at) + "'");
    if (out->form == ty::TypeForm::Nominal)
        for (const ty::Type a : out->args)
            if (a->form == ty::TypeForm::Variable && a->name.starts_with('?') && !std::ranges::any_of(n.known, [&](const auto& k) { return k.second == a; })) fail(at.at, "the types '" + ty::to_text(out) + "' is made with are not written");
    return out;
}

ty::Type Impl::find_type(const std::string& name, const TypeNames& n, const std::vector<const Type*>& args, Position at) {
    if (args.empty()) {
        if (const auto k = n.known.find(name); k != n.known.end()) return k->second;
        if (name == "Self" && n.self != nullptr) return n.self;
        if (name == "Any") return existential({});
        if (name == "Void") return void_();
    }
    const auto with_args = [&](const ty::Nominal* k) -> ty::Type {
        if (k->kind == TypeKind::Protocol) {
            if (!args.empty()) fail(at, "a protocol with its types in brackets is not supported yet");
            return existential({k});
        }
        std::vector<ty::Type> list;
        const std::size_t outer = k->param_names.size() - k->params.size();
        for (std::size_t i = 0; i < outer; ++i) {
            const auto v = n.known.find(k->param_names[i]);
            list.push_back(v != n.known.end() ? v->second : variable("?" + k->param_names[i]));
        }
        if (args.empty() && !k->params.empty()) {
            // inside the type itself its name alone means it with its own arguments
            for (const ty::Nominal* i = n.in; i != nullptr; i = i->outer)
                if (i == k) {
                    for (std::size_t p = outer; p < k->param_names.size(); ++p) list.push_back(n.known.at(k->param_names[p]));
                    return nominal(k, std::move(list));
                }
            for (const GenericParam& p : k->params) list.push_back(variable("?" + p.name));
            return nominal(k, std::move(list));
        }
        if (args.size() != k->params.size()) fail(at, "'" + k->path + "' takes " + std::to_string(k->params.size()) + " types in brackets, not " + std::to_string(args.size()));
        for (const Type* a : args) list.push_back(resolve(*a, n));
        return nominal(k, std::move(list));
    };
    for (const ty::Nominal* i = n.in; i != nullptr; i = i->outer) {
        for (const ty::Nominal* c = i; c != nullptr; c = syntactic_base(*c)) {
            const auto [from, to] = c->by_name.equal_range(name);
            for (auto m = from; m != to; ++m) {
                const ty::Member& x = c->members[m->second];
                if (x.kind == ty::MemberKind::Type) return with_args(x.type);
                if (x.kind == ty::MemberKind::Alias) {
                    const auto& a = std::get<AliasDecl>(x.decl->form);
                    if (a.associated) return n.self != nullptr && n.self->form != ty::TypeForm::Existential ? member_type(n.self, name, at) : variable(name);
                    TypeNames there = n;
                    there.in = c;
                    return resolve(*a.type, there);
                }
            }
        }
        if (i->name == name && i->kind != TypeKind::Extension && i->outer != nullptr) return with_args(i);
    }
    if (n.in != nullptr && n.in->kind == TypeKind::Protocol && n.self != nullptr && n.self->form == ty::TypeForm::Nominal)
        if (const ty::Type t = member_type(n.self, name, at)) return t;
    if (const auto a = top_aliases.find(name); a != top_aliases.end()) {
        TypeNames there;
        if (a->second->generics.params.size() != args.size()) fail(at, "'" + name + "' takes " + std::to_string(a->second->generics.params.size()) + " types in brackets");
        for (std::size_t i = 0; i < args.size(); ++i) there.known[a->second->generics.params[i].name] = resolve(*args[i], n);
        return resolve(*a->second->type, there);
    }
    if (const auto t = top_types.find(name); t != top_types.end()) return with_args(t->second);
    return nullptr;
}

ty::Type Impl::member_type(ty::Type of, const std::string& name, Position at) {
    if (of->form == ty::TypeForm::Variable || of->form == ty::TypeForm::Dependent) return dependent(of, name);
    if (of->form == ty::TypeForm::Existential) {
        for (const ty::Nominal* p : of->protocols)
            if (p->by_name.contains(name)) fail(at, "'" + name + "' of a value known only as " + ty::to_text(of) + " is not known");
        return nullptr;
    }
    if (of->form != ty::TypeForm::Nominal) return nullptr;
    const auto key = std::make_pair(of, name);
    if (const auto a = associated.find(key); a != associated.end()) return a->second;
    const TypeNames inside = names_of(of);
    for (ty::Type t = of; t != nullptr; t = base_class(t)) {
        const auto [from, to] = t->nominal->by_name.equal_range(name);
        for (auto m = from; m != to; ++m) {
            const ty::Member& x = t->nominal->members[m->second];
            if (x.kind == ty::MemberKind::Alias) return associated[key] = resolve(*std::get<AliasDecl>(x.decl->form).type, names_of(t));
            if (x.kind == ty::MemberKind::Type) {
                std::vector<ty::Type> args = t->args;
                for (const GenericParam& p : x.type->params) args.push_back(variable("?" + p.name));
                return nominal(x.type, std::move(args));
            }
        }
    }
    if (const auto k = inside.known.find(name); k != inside.known.end()) return k->second;
    if (!associating.insert(key).second) return nullptr;   // (it is being worked out: another requirement must say)
    const ty::Type found = infer_associated(of, name);
    associating.erase(key);
    if (found != nullptr) associated[key] = found;
    return found;
}

// An associated type nobody named: what the functions that meet the protocol's requirements make of it.
ty::Type Impl::infer_associated(ty::Type of, const std::string& name) {
    const auto protocols = protocols_of(of);
    const auto declares = [&](const ty::Nominal* p, std::string_view n) -> const AliasDecl* {
        const auto [from, to] = p->by_name.equal_range(n);
        for (auto i = from; i != to; ++i)
            if (const auto* a = std::get_if<AliasDecl>(&p->members[i->second].decl->form)) return a;
        return nullptr;
    };
    bool any = false;
    for (const ty::Nominal* p : protocols) {
        const AliasDecl* a = declares(p, name);
        if (a == nullptr) continue;
        any = true;
        if (!a->associated) {
            TypeNames there = names_of(of);
            there.in = p;
            return resolve(*a->type, there);
        }
    }
    if (!any) return nullptr;
    for (const ty::Nominal* p : protocols) {
        // the requirement read with the protocol's associated types unknown, against what the type has
        TypeNames loose;
        loose.self = of;
        for (const ty::Nominal* q : protocols)
            for (const ty::Member& m : q->members)
                if (const auto* a = std::get_if<AliasDecl>(&m.decl->form); a != nullptr && a->associated) loose.known[a->name] = variable(a->name);
        for (const ty::Member& r : p->members) {
            if (r.extension != nullptr || (r.kind != ty::MemberKind::Function && r.kind != ty::MemberKind::Variable && r.kind != ty::MemberKind::Subscript)) continue;
            for (const Found& f : members(of, r.name, r.is_static)) {
                if (f.member->kind != r.kind || f.member->owner == p) continue;
                std::map<std::string, ty::Type, std::less<>> known;
                const Source* s = source_of_member(*f.member);
                bool fits = true;
                if (r.kind == ty::MemberKind::Variable) fits = unify(resolve(*r.binding->type, loose), property_type(*f.member, f.self), known);
                else {
                    const auto &want = std::get<FunctionDecl>(r.decl->form), &have = std::get<FunctionDecl>(f.member->decl->form);
                    if (want.params.size() != have.params.size() || !have.generics.params.empty()) continue;
                    elsewhere(s, names_in(*f.member, f.self), [&] {
                        const TypeNames there = names;
                        for (std::size_t i = 0; i < want.params.size() && fits; ++i) fits = want.params[i].label == have.params[i].label && unify(resolve(*want.params[i].type, loose), resolve(*have.params[i].type, there), known);
                        if (fits && want.result != nullptr && have.result != nullptr) fits = unify(resolve(*want.result, loose), resolve(*have.result, there), known);
                        return 0;
                    });
                }
                if (!fits) continue;
                if (const auto k = known.find(name); k != known.end() && !open(k->second)) return k->second;
            }
        }
    }
    for (const ty::Nominal* p : protocols)
        if (const AliasDecl* a = declares(p, name); a != nullptr && a->type != nullptr) {
            TypeNames there = names_of(of);
            there.in = p;
            return resolve(*a->type, there);
        }
    return nullptr;
}

ty::Type Impl::substitute(ty::Type t, const std::map<std::string, ty::Type, std::less<>>& known, Position at) {
    if (t == nullptr || !open(t)) return t;
    if (t->form == ty::TypeForm::Variable) {
        const auto k = known.find(t->name);
        return k == known.end() ? t : k->second;
    }
    if (t->form == ty::TypeForm::Dependent) {
        const ty::Type of = substitute(t->args[0], known, at);
        const ty::Type m = member_type(of, t->name, at);
        if (m == nullptr) fail(at, ty::to_text(of) + " has no type '" + t->name + "'");
        return m;
    }
    ty::Ty copy = *t;
    for (ty::Type& a : copy.args) a = substitute(a, known, at);
    if (copy.result != nullptr) copy.result = substitute(copy.result, known, at);
    return make(std::move(copy));
}

// Finds what the parameters in `param` must be for `arg` to be given for it. What does not depend on them is not compared: that is coerce's.
bool Impl::unify(ty::Type param, ty::Type arg, std::map<std::string, ty::Type, std::less<>>& known) {
    if (param == nullptr || arg == nullptr || !open(param)) return true;
    if (param->form == ty::TypeForm::Variable) {
        if (open(arg)) return true;
        const auto [at, fresh] = known.try_emplace(param->name, arg);
        if (!fresh && at->second != arg) {
            if (is_optional(arg) && arg->args[0] == at->second) at->second = arg;   // (`T` was seen first, then `T?`)
            else if (is_class(arg) && is_class(at->second) && derives(at->second, arg)) at->second = arg;
        }
        return true;
    }
    if (param->form == ty::TypeForm::Dependent) return true;
    if (is_optional(param) && !is_optional(arg)) return unify(param->args[0], arg, known);
    if (param->form != arg->form) return false;
    if (param->form == ty::TypeForm::Nominal) {
        for (; arg != nullptr && arg->nominal != param->nominal; arg = base_class(arg)) {}
        if (arg == nullptr) return false;
    }
    if (param->args.size() != arg->args.size()) return false;
    for (std::size_t i = 0; i < param->args.size(); ++i)
        if (!unify(param->args[i], arg->args[i], known)) return false;
    return param->form != ty::TypeForm::Function || unify(param->result, arg->result, known);
}

// ---- classes and protocols

ty::Type Impl::base_class(ty::Type t) {
    if (!is_class(t)) return nullptr;
    for (const auto& i : t->nominal->inherits)
        if (const ty::Nominal* b = nominal_named(*i.type); b != nullptr && b->kind == TypeKind::Class) return resolve(*i.type, names_of(t));
    return nullptr;
}
bool Impl::derives(ty::Type t, ty::Type base) {
    for (; t != nullptr; t = base_class(t))
        if (t == base) return true;
    return false;
}
void Impl::add_protocols(const ty::Nominal* p, std::vector<const ty::Nominal*>& out) {
    if (std::ranges::find(out, p) != out.end()) return;
    for (const auto& i : p->inherits)
        if (const ty::Nominal* q = nominal_named(*i.type); q != nullptr && q->kind == TypeKind::Protocol) add_protocols(q, out);
        else if (const auto* c = std::get_if<CompositionType>(&i.type->form)) {
            for (const Type* part : c->parts)
                if (const ty::Nominal* r = nominal_named(*part); r != nullptr && r->kind == TypeKind::Protocol) add_protocols(r, out);
        }
    if (std::ranges::find(out, p) == out.end()) out.push_back(p);
}
std::vector<const ty::Nominal*> Impl::protocols_of(ty::Type t) {
    std::vector<const ty::Nominal*> out;
    if (t->form == ty::TypeForm::Existential) {
        for (const ty::Nominal* p : t->protocols) add_protocols(p, out);
        return out;
    }
    if (t->form != ty::TypeForm::Nominal) return out;
    for (ty::Type c = t; c != nullptr; c = base_class(c)) {
        for (const auto& i : c->nominal->inherits) {
            if (i.extension != nullptr && !i.extension->generics.where.empty() && !requirements_hold(i.extension->generics.where, names_of(c))) continue;
            std::vector<const Type*> parts{i.type};
            if (const auto* s = std::get_if<CompositionType>(&i.type->form)) parts = s->parts;
            for (const Type* part : parts) {
                const ty::Nominal* p = nominal_named(*part);
                if (p == nullptr) {
                    file = source_of_type.at(i.extension != nullptr ? i.extension : c->nominal->decl)->file;
                    fail(part->at, "there is no type '" + to_text(*part) + "'");
                }
                if (p->kind == TypeKind::Protocol) add_protocols(p, out);
                else if (c->nominal->kind == TypeKind::Enum) {   // `enum E: Int`
                    add_protocols(protocol_named("RawRepresentable"), out);
                    add_protocols(protocol_named("Hashable"), out);
                }
            }
        }
        if (c->nominal->kind == TypeKind::Enum && c->nominal->prim == ty::Prim::None && !c->nominal->of_prelude) {
            const bool plain = std::ranges::none_of(c->nominal->members, [](const ty::Member& m) { return m.kind == ty::MemberKind::Case && !m.element->values.empty(); });
            if (plain) add_protocols(protocol_named("Hashable"), out);
        }
    }
    return out;
}
bool Impl::conforms(ty::Type t, const ty::Nominal* p) {
    if (std::ranges::find(kMarkers, p->name) != kMarkers.end() && p->of_prelude) return true;
    if (open(t)) return true;
    if (p->of_prelude && p->name == "AnyObject") return is_class(t);
    const auto all = protocols_of(t);
    return std::ranges::find(all, p) != all.end();
}
bool Impl::requirements_hold(const std::vector<Requirement>& where, const TypeNames& n) {
    for (const Requirement& r : where) {
        const ty::Type left = resolve(*r.left, n);
        if (open(left)) continue;
        const ty::Type right = resolve(*r.right, n);
        if (r.same ? left != right && !open(right) : right->form == ty::TypeForm::Existential ? !std::ranges::all_of(right->protocols, [&](const ty::Nominal* p) { return conforms(left, p); }) : !derives(left, right)) return false;
    }
    return true;
}

// ---- what a type holds

ty::Type Impl::property_type(const ty::Member& m, ty::Type self) {
    if (m.binding->type != nullptr) {
        const ty::Type t = resolve(*m.binding->type, names_in(m, self));
        return t;
    }
    if (m.binding->initial == nullptr) fail(m.decl->at, "'" + m.name + "' needs a type");
    return elsewhere(source_of_member(m), names_in(m, self), [&] { return check(*m.binding->initial)->type; });
}

ty::Layout& Impl::layout(ty::Type t) {
    if (const auto at = layouts.find(t); at != layouts.end()) return *at->second;
    auto* l = arena.make<ty::Layout>();
    layouts[t] = l;
    if (t->form != ty::TypeForm::Nominal) return *l;
    const ty::Nominal& n = *t->nominal;
    const std::string_view before = file;
    if (const auto s = source_of_type.find(n.decl); s != source_of_type.end()) file = s->second->file;
    if (n.kind == TypeKind::Class) {
        l->base = base_class(t);
        if (l->base != nullptr) l->fields = layout(l->base).fields;
    }
    const TypeNames inside = names_of(t);
    if (n.kind == TypeKind::Enum && !n.inherits.empty() && n.inherits[0].extension == nullptr)
        if (const ty::Nominal* r = nominal_named(*n.inherits[0].type); r != nullptr && r->kind != TypeKind::Protocol) l->raw = resolve(*n.inherits[0].type, inside);
    const bool all_indirect = [&] {
        for (const Source& s : sources)
            for (const swift::Stmt* st : s.body)
                if (const auto* d = std::get_if<DeclStmt>(&st->form); d != nullptr && std::get_if<TypeDecl>(&d->decl->form) == n.decl) return has_modifier(*d->decl, "indirect");
        return false;
    }();
    std::int64_t next = 0;
    for (const ty::Member& m : n.members) {
        if (m.kind == ty::MemberKind::Variable && m.stored && !m.is_static) {
            const bool lazy = has_modifier(*m.decl, "lazy");
            ty::Type type = property_type(m, t);
            const bool weak = has_modifier(*m.decl, "weak"), unowned = has_modifier(*m.decl, "unowned") || has_modifier(*m.decl, "unowned(unsafe)") || has_modifier(*m.decl, "unowned(safe)");
            if (weak && !is_optional(type)) type = optional(type);
            l->fields.push_back({m.name, lazy ? optional(type) : type, lazy ? nullptr : m.binding->initial, m.constant, weak, unowned, !lazy && unwraps_itself(m.binding->type), &m});
        } else if (m.kind == ty::MemberKind::Case) {
            ty::Case c{.name = m.name, .indirect = all_indirect || has_modifier(*m.decl, "indirect")};
            for (const Param& p : m.element->values) {
                c.values.push_back(resolve(*p.type, inside));
                c.labels.push_back(p.label == "_" ? "" : p.label);
            }
            if (l->raw != nullptr) {
                if (m.element->raw != nullptr) {
                    const Expr* r = m.element->raw;
                    bool minus = false;
                    if (const auto* p = std::get_if<PrefixExpr>(&r->form); p != nullptr && p->op == "-") {
                        minus = true;
                        r = p->of;
                    }
                    if (const auto* i = std::get_if<IntegerLiteral>(&r->form)) {
                        const auto v = static_cast<std::int64_t>(minus ? 0 - i->value : i->value);
                        if (is_float(prim(l->raw))) c.raw = static_cast<double>(v);
                        else c.raw = v;
                        next = v + 1;
                    } else if (const auto* f = std::get_if<FloatLiteral>(&r->form)) c.raw = minus ? -f->value : f->value;
                    else if (const auto* s = std::get_if<StringLiteral>(&r->form); s != nullptr && s->parts.size() <= 1 && (s->parts.empty() || std::holds_alternative<std::string>(s->parts[0])))
                        c.raw = s->parts.empty() ? std::string() : std::get<std::string>(s->parts[0]);
                    else fail(m.element->raw->at, "a case's value is a number or a text written out");
                } else if (is(l->raw, "String")) c.raw = m.name;
                else if (is_integer(prim(l->raw))) c.raw = next++;
                else fail(m.decl->at, "the case '" + m.name + "' needs its value written");
            }
            l->cases.push_back(std::move(c));
        } else if (m.kind == ty::MemberKind::Deinitializer) l->deinit = instance(m.decl, std::get<FunctionDecl>(m.decl->form), &m, t, names_in(m, t), {});
    }
    file = before;
    return *l;
}

std::optional<std::uint32_t> Impl::field_index(ty::Type t, const ty::Member* m) {
    const ty::Layout& l = layout(t);
    for (std::size_t i = 0; i < l.fields.size(); ++i)
        if (l.fields[i].member == m) return static_cast<std::uint32_t>(i);
    return std::nullopt;
}

std::vector<Impl::Found> Impl::members(ty::Type t, std::string_view name, bool of_type) {
    std::vector<Found> out;
    const auto take = [&](const ty::Nominal* n, ty::Type self, int distance, bool requirements) {
        const auto [from, to] = n->by_name.equal_range(name);
        for (auto i = from; i != to; ++i) {
            const ty::Member& m = n->members[i->second];
            if (m.is_static != of_type || m.kind == ty::MemberKind::Alias || m.kind == ty::MemberKind::Deinitializer) continue;
            if (n->kind == TypeKind::Protocol && m.extension == nullptr && !requirements) continue;
            if (m.extension != nullptr && !m.extension->generics.where.empty()) {
                TypeNames there = names_of(self);
                there.in = n;
                if (!requirements_hold(m.extension->generics.where, there)) continue;
            }
            out.push_back({&m, self, distance + (m.extension != nullptr && n->kind == TypeKind::Protocol && requirements ? 1 : 0)});
        }
    };
    if (t->form == ty::TypeForm::Nominal) {
        int distance = 0;
        for (ty::Type c = t; c != nullptr; c = base_class(c)) take(c->nominal, c, distance++, false);
        if (const auto ps = protocols_of(t); !ps.empty()) {
            int far = distance + 10;   // (the most refined protocol is last)
            for (auto p = ps.rbegin(); p != ps.rend(); ++p) take(*p, t, far++, false);
        }
    } else if (t->form == ty::TypeForm::Existential) {
        const auto ps = protocols_of(t);
        int distance = 0;
        for (auto p = ps.rbegin(); p != ps.rend(); ++p) take(*p, t, distance++, true);
    }
    return out;
}

}  // namespace cb::translate::frontends::swift
