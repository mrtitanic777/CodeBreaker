#include "translate/backends/jmodel.hpp"

#include <algorithm>
#include <deque>
#include <format>
#include <map>
#include <set>

namespace cb::translate::backends::jmodel {

namespace {

using ir::TypeP;

// ---- the library tables -------------------------------------------------------------------------------------------------

TypeP object_type() { return ir::class_type(std::string(kObject)); }

struct Tables {
    std::unordered_map<std::string, std::vector<std::string>> supers;
    std::vector<std::string> throwables;
    std::vector<std::pair<std::string, Signature>> functional_list;   // in the table's order
    std::vector<std::string> functional_names;                         // the same names alone
    std::unordered_map<std::string, std::size_t> functional_index;
    std::unordered_map<std::string, std::vector<Signature>> methods;
    std::unordered_map<std::string, std::string> runtime;
    std::vector<std::string> none;
    std::vector<Signature> no_methods;

    explicit Tables(bool cpp17) {
        const TypeP T = ir::typevar_type("T");
        const TypeP str = ir::class_type("java.lang.String");
        const TypeP obj = object_type();
        const TypeP i = ir::i32_type();
        const TypeP b = ir::bool_type();
        const TypeP v = ir::void_type();
        const TypeP i64 = ir::prim_type(ir::Prim::I64);
        const TypeP f64 = ir::prim_type(ir::Prim::F64);
        const TypeP u16 = ir::prim_type(ir::Prim::U16);

        const std::vector<std::pair<std::string, std::vector<std::string>>> supers_table = {
            {"java.lang.String", {"java.lang.CharSequence", "java.lang.Comparable"}},
            {"java.util.ArrayList", {"java.util.List"}},
            {"java.util.LinkedList", {"java.util.List", "java.util.Deque"}},
            {"java.util.List", {"java.util.Collection"}},
            {"java.util.Set", {"java.util.Collection"}},
            {"java.util.HashSet", {"java.util.Set"}},
            {"java.util.LinkedHashSet", {"java.util.Set"}},
            {"java.util.TreeSet", {"java.util.Set"}},
            {"java.util.Collection", {"java.lang.Iterable"}},
            {"java.util.Deque", {"java.util.Queue"}},
            {"java.util.Queue", {"java.util.Collection"}},
            {"java.util.ArrayDeque", {"java.util.Deque"}},
            {"java.util.HashMap", {"java.util.Map"}},
            {"java.util.LinkedHashMap", {"java.util.HashMap"}},
            {"java.util.TreeMap", {"java.util.Map"}},
            {"java.lang.Exception", {"java.lang.Throwable"}},
            {"java.lang.Error", {"java.lang.Throwable"}},
            {"java.lang.OutOfMemoryError", {"java.lang.Error"}},
            {"java.lang.RuntimeException", {"java.lang.Exception"}},
            {"java.lang.IllegalArgumentException", {"java.lang.RuntimeException"}},
            {"java.lang.IllegalStateException", {"java.lang.RuntimeException"}},
            {"java.lang.ArithmeticException", {"java.lang.RuntimeException"}},
            {"java.lang.NullPointerException", {"java.lang.RuntimeException"}},
            {"java.lang.ClassCastException", {"java.lang.RuntimeException"}},
            {"java.lang.UnsupportedOperationException", {"java.lang.RuntimeException"}},
            {"java.lang.IndexOutOfBoundsException", {"java.lang.RuntimeException"}},
            {"java.lang.ArrayIndexOutOfBoundsException", {"java.lang.IndexOutOfBoundsException"}},
            {"java.lang.StringIndexOutOfBoundsException", {"java.lang.IndexOutOfBoundsException"}},
            {"java.lang.NegativeArraySizeException", {"java.lang.RuntimeException"}},
            {"java.lang.NumberFormatException", {"java.lang.IllegalArgumentException"}},
            {"java.util.NoSuchElementException", {"java.lang.RuntimeException"}},
            {"java.io.IOException", {"java.lang.Exception"}},
            {"java.lang.Integer", {"java.lang.Number", "java.lang.Comparable"}},
            {"java.lang.Long", {"java.lang.Number", "java.lang.Comparable"}},
            {"java.lang.Double", {"java.lang.Number", "java.lang.Comparable"}},
            {"java.lang.Enum", {"java.lang.Comparable"}},
            {"java.lang.Record", {}},
            {"java.util.function.UnaryOperator", {"java.util.function.Function"}},
            {"java.util.function.BinaryOperator", {"java.util.function.BiFunction"}},
        };
        for (const auto& [name, list] : supers_table) {
            supers[name] = list;
            if (name.ends_with("Exception") || name.ends_with("Error")) throwables.push_back(name);
        }

        auto sam = [&](const std::string& q, std::string method, std::vector<TypeP> params, TypeP result) {
            functional_index[q] = functional_list.size();
            functional_list.push_back({q, Signature{std::move(method), std::move(params), std::move(result)}});
            functional_names.push_back(q);
        };
        sam("java.lang.Runnable", "run", {}, v);
        if (cpp17) {
            sam("java.lang.AutoCloseable", "close", {}, v);
            sam("java.io.Closeable", "close", {}, v);
        }
        sam("java.util.function.Function", "apply", {T}, T);
        sam("java.util.function.BiFunction", "apply", {T, T}, T);
        sam("java.util.function.UnaryOperator", "apply", {T}, T);
        sam("java.util.function.BinaryOperator", "apply", {T, T}, T);
        sam("java.util.function.Supplier", "get", {}, T);
        sam("java.util.function.Consumer", "accept", {T}, v);
        sam("java.util.function.BiConsumer", "accept", {T, T}, v);
        sam("java.util.function.Predicate", "test", {T}, b);
        sam("java.util.function.BiPredicate", "test", {T, T}, b);
        sam("java.util.function.IntBinaryOperator", "applyAsInt", {i, i}, i);
        sam("java.util.function.IntUnaryOperator", "applyAsInt", {i}, i);
        sam("java.util.function.IntPredicate", "test", {i}, b);
        sam("java.util.function.IntFunction", "apply", {i}, T);
        sam("java.util.function.IntConsumer", "accept", {i}, v);
        sam("java.util.function.IntSupplier", "getAsInt", {}, i);
        sam("java.util.function.ToIntFunction", "applyAsInt", {T}, i);
        sam("java.util.function.ToLongFunction", "applyAsLong", {T}, i64);
        sam("java.util.function.ToDoubleFunction", "applyAsDouble", {T}, f64);
        sam("java.util.function.IntToDoubleFunction", "applyAsDouble", {i}, f64);
        sam("java.util.function.IntToLongFunction", "applyAsLong", {i}, i64);
        sam("java.util.function.DoubleUnaryOperator", "applyAsDouble", {f64}, f64);
        sam("java.util.function.DoubleBinaryOperator", "applyAsDouble", {f64, f64}, f64);
        sam("java.util.function.LongBinaryOperator", "applyAsLong", {i64, i64}, i64);
        sam("java.util.function.LongUnaryOperator", "applyAsLong", {i64}, i64);
        sam("java.util.Comparator", "compare", {T, T}, i);

        methods[std::string(kObject)] = {{"toString", {}, str}, {"equals", {obj}, b}, {"hashCode", {}, i}};
        methods["java.lang.Comparable"] = {{"compareTo", {T}, i}};
        methods["java.lang.Iterable"] = {{"iterator", {}, ir::class_type("java.util.Iterator")}, {"forEach", {T}, v}};
        methods["java.util.Iterator"] = {{"hasNext", {}, b}, {"next", {}, T}, {"remove", {}, v}};
        methods["java.lang.Throwable"] = {{"getMessage", {}, str}};
        methods["java.lang.CharSequence"] = {{"length", {}, i}, {"charAt", {i}, u16}};
        for (const auto& [q, s] : functional_list) methods[q].push_back(s);

        // library classes -> the runtime's class names; the first library class of a runtime name is the one it stands for
        const std::vector<std::pair<std::string, std::string>> runtime_table = {
            {"java.lang.Object", "Object"}, {"java.lang.String", "String"}, {"java.lang.CharSequence", "Object"},
            {"java.lang.Integer", "Integer"}, {"java.lang.Long", "Long"}, {"java.lang.Short", "Short"},
            {"java.lang.Byte", "Byte"}, {"java.lang.Character", "Character"}, {"java.lang.Boolean", "Boolean"},
            {"java.lang.Float", "Float"}, {"java.lang.Double", "Double"}, {"java.lang.Number", "Object"},
            {"java.lang.StringBuilder", "StringBuilder"}, {"java.lang.StringBuffer", "StringBuilder"},
            {"java.lang.AbstractStringBuilder", "StringBuilder"}, {"java.lang.Math", "Math"},
            {"java.lang.StrictMath", "Math"}, {"java.lang.System", "System"}, {"java.lang.Comparable", "Comparable"},
            {"java.lang.Iterable", "Iterable"}, {"java.lang.Runnable", "Runnable"}, {"java.lang.Enum", "Enum"},
            {"java.lang.Record", "Object"}, {"java.lang.Throwable", "Throwable"}, {"java.io.PrintStream", "PrintStream"},
            {"java.util.List", "List"}, {"java.util.ArrayList", "ArrayList"}, {"java.util.LinkedList", "LinkedList"},
            {"java.util.Collection", "Collection"}, {"java.util.Iterator", "Iterator"}, {"java.util.Map", "Map"},
            {"java.util.HashMap", "HashMap"}, {"java.util.LinkedHashMap", "LinkedHashMap"}, {"java.util.TreeMap", "TreeMap"},
            {"java.util.Map.Entry", "MapEntry"}, {"java.util.Set", "Set"}, {"java.util.HashSet", "HashSet"},
            {"java.util.LinkedHashSet", "LinkedHashSet"}, {"java.util.TreeSet", "TreeSet"}, {"java.util.Deque", "LinkedList"},
            {"java.util.Queue", "LinkedList"}, {"java.util.ArrayDeque", "ArrayDeque"}, {"java.util.Arrays", "Arrays"},
            {"java.util.Collections", "Collections"}, {"java.util.Objects", "Objects"}, {"java.util.Optional", "Optional"},
            {"java.util.OptionalInt", "OptionalInt"}, {"java.util.OptionalDouble", "OptionalDouble"},
            {"java.util.Comparator", "Comparator"}, {"java.util.stream.Stream", "Stream"},
            {"java.util.stream.IntStream", "IntStream"}, {"java.util.stream.Collectors", "Collectors"},
            {"java.util.stream.Collector", "Collector"},
        };
        for (const auto& [q, name] : runtime_table) runtime.emplace(q, name);
        auto simple = [](const std::string& q) { return q.substr(q.rfind('.') + 1); };
        for (const auto& entry : functional_list) runtime.emplace(entry.first, simple(entry.first));
        for (const auto& [q, ignored] : supers_table) {
            (void)ignored;
            if (q.ends_with("Exception") || q.ends_with("Error")) runtime.emplace(q, simple(q));
        }
    }
};

const Tables& library(Library flavor = Library::Basic) {
    static const Tables basic(false);
    static const Tables cpp17(true);
    return flavor == Library::Cpp17 ? cpp17 : basic;
}

// The name of a class type; none for another kind of type.
const ir::ClassType* as_class(const TypeP& t) { return t ? std::get_if<ir::ClassType>(&t->body) : nullptr; }

bool is_variable(const TypeP& t) {
    return t && (std::holds_alternative<ir::TypeVarType>(t->body) || std::holds_alternative<ir::WildcardType>(t->body));
}

// A parameter of an overridden method (declared as `super_t`) and of the overriding one (`t`).
bool matches(const TypeP& super_t, const TypeP& t) {
    if (!super_t || !t) return false;
    if (is_variable(super_t)) return t->is_ref();
    return erase(super_t) == erase(t);
}

// The class names a field type can hold a reference to.
void collect_refs(const TypeP& t, std::vector<std::string>& out) {
    if (!t) return;
    if (const auto* array = std::get_if<ir::ArrayType>(&t->body)) return collect_refs(array->elem, out);
    if (const auto* cls = as_class(t)) {
        out.push_back(cls->name);
        for (const TypeP& a : cls->args) collect_refs(a, out);
    }
    if (is_variable(t)) out.emplace_back(kObject);
}

// Library types a field of which may hold anything at all (it may hold this class again).
bool holds_anything(const std::string& q) {
    static const std::set<std::string, std::less<>> names = {
        "java.lang.Object", "java.util.List", "java.util.ArrayList", "java.util.Map", "java.util.HashMap", "java.util.Set",
        "java.util.HashSet", "java.util.function.Function", "java.util.function.Supplier", "java.lang.Runnable"};
    return names.contains(q);
}

bool is_static_method(const ir::MethodDecl& m) { return m.sym && m.sym->is_static; }

}  // namespace

// ---- the library --------------------------------------------------------------------------------------------------------

const std::vector<std::string>& library_supers(std::string_view qname) {
    const Tables& lib = library();
    const auto it = lib.supers.find(std::string(qname));
    return it == lib.supers.end() ? lib.none : it->second;
}

const std::vector<std::string>& library_throwables() { return library().throwables; }

const std::vector<std::string>& library_functionals(Library flavor) { return library(flavor).functional_names; }

const Signature* library_functional(std::string_view qname, Library flavor) {
    const Tables& lib = library(flavor);
    const auto it = lib.functional_index.find(std::string(qname));
    return it == lib.functional_index.end() ? nullptr : &lib.functional_list[it->second].second;
}

const std::vector<Signature>& library_methods(std::string_view qname, Library flavor) {
    const Tables& lib = library(flavor);
    const auto it = lib.methods.find(std::string(qname));
    return it == lib.methods.end() ? lib.no_methods : it->second;
}

std::optional<std::string_view> runtime_name(std::string_view qname) {
    const Tables& lib = library();
    const auto it = lib.runtime.find(std::string(qname));
    if (it == lib.runtime.end()) return std::nullopt;
    return std::string_view(it->second);
}

// ---- types ----------------------------------------------------------------------------------------------------------------

TypeP erase(const TypeP& type) {
    if (!type) return ir::void_type();
    if (is_variable(type) || std::holds_alternative<ir::AnyType>(type->body)) return object_type();
    if (const auto* array = std::get_if<ir::ArrayType>(&type->body)) {
        ir::ArrayType erased = *array;
        erased.elem = erase(array->elem);
        return ir::make_type(std::move(erased));
    }
    if (const auto* cls = as_class(type); cls != nullptr && !cls->args.empty()) return ir::class_type(cls->name);
    return type;
}

// ---- ClassInfo ----------------------------------------------------------------------------------------------------------

std::vector<ir::Node*> ClassInfo::methods(std::optional<std::string_view> name) const {
    std::vector<ir::Node*> out;
    for (ir::Node* m : decl->members) {
        const auto* candidate = ir::get<ir::MethodDecl>(m);
        if (candidate == nullptr || !candidate->kind || (*candidate->kind != "method" && *candidate->kind != "ctor")) continue;
        if (name && candidate->name != *name) continue;
        out.push_back(m);
    }
    return out;
}

std::vector<ir::Node*> ClassInfo::fields() const {
    std::vector<ir::Node*> out;
    for (ir::Node* m : decl->members)
        if (ir::is<ir::FieldDecl>(m)) out.push_back(m);
    return out;
}

// ---- Model: the classes -------------------------------------------------------------------------------------------------

Model::Model(std::span<ir::Node* const> units, Library flavor) : library_(flavor) {
    for (ir::Node* u : units) {
        const auto* unit = ir::get<ir::Unit>(u);
        if (unit == nullptr) continue;
        if (unit->package && !unit->package->empty() &&
            std::find(packages_.begin(), packages_.end(), *unit->package) == packages_.end())
            packages_.push_back(*unit->package);
    }
    for (ir::Node* u : units) {
        auto* unit = ir::get<ir::Unit>(u);
        if (unit == nullptr) continue;
        for (ir::Node* type : unit->types) add(type, nullptr, unit->package.value_or(""));
    }
    std::vector<ClassInfo*> all;
    for (const auto& entry : classes_) all.push_back(entry.second);
    for (ClassInfo* c : all) find_supers(*c);
    for (ClassInfo* c : all)
        if (c->local || c->anon) find_captures(*c);
    // a class that makes a local class must hand it what it captured, so it captures that too (unless it declares the name itself)
    for (bool changed = true; changed;) {
        changed = false;
        for (ClassInfo* c : all) {
            if (!(c->local || c->anon)) continue;
            std::set<std::string, std::less<>> declared;
            const std::vector<ir::Node*> nodes = ir::walk(c->node);
            for (const ir::Node* n : nodes) {
                if (const auto* local = ir::get<ir::Local>(n); local != nullptr && local->sym) declared.insert(local->sym->name);
                if (const auto* param = ir::get<ir::Param>(n); param != nullptr && param->sym) declared.insert(param->sym->name);
            }
            for (const ir::Node* n : nodes) {
                const auto* made = ir::get<ir::New>(n);
                if (made == nullptr) continue;
                const ClassInfo* target = made->body != nullptr ? of_decl(made->body) : of_type(n->type);
                if (target == nullptr || target == c || !(target->local || target->anon)) continue;
                const std::vector<Capture> wanted = target->captures;
                for (const Capture& w : wanted) {
                    if (declared.contains(w.name)) continue;
                    if (std::any_of(c->captures.begin(), c->captures.end(), [&](const Capture& have) { return have.name == w.name; })) continue;
                    c->captures.push_back(w);
                    changed = true;
                }
            }
        }
    }
}

ClassInfo& Model::add(ir::Node* class_decl, ClassInfo* outer, const std::string& package, bool local, bool anon,
                      ir::Node* in_method) {
    auto* decl = ir::get<ir::ClassDecl>(class_decl);
    const std::string qname = decl->qname.value_or("");
    std::string cname, key;
    if (anon || qname.empty() || local) {
        ++anonymous_;
        const std::string base = outer != nullptr ? outer->cname : "Local";
        const std::string name = decl->name && !decl->name->empty() ? *decl->name : "local";
        cname = std::format("{}_{}{}", base, anon ? "anon" : name, anonymous_);
        // a local class with a name keeps it as its key; an anonymous one is known by its C name
        key = !qname.empty() && !anon ? qname : "<" + cname + ">";
    } else {
        std::string q = qname;
        if (!package.empty() && q.starts_with(package + ".")) q = q.substr(package.size() + 1);
        std::replace(q.begin(), q.end(), '.', '_');
        std::replace(q.begin(), q.end(), '$', '_');
        cname = std::move(q);
        key = qname;
    }
    auto owned = std::make_unique<ClassInfo>();
    ClassInfo& ci = *owned;
    owned_.push_back(std::move(owned));
    ci.node = class_decl;
    ci.decl = decl;
    ci.qname = key;
    ci.cname = cname;
    ci.outer = outer;
    ci.local = local;
    ci.anon = anon;
    ci.kind = decl->kind.value_or("");
    const bool is_static = has_mod(decl->mods, "static") || ci.kind == "interface" || ci.kind == "enum" ||
                           ci.kind == "record" || ci.kind == "annotation";
    ci.inner = outer != nullptr && !is_static && !local && !anon && outer->kind != "interface";
    ci.needs_outer = ci.inner;
    ci.package = package;
    ci.method = in_method;
    if ((local || anon) && in_method != nullptr && outer != nullptr) {
        const auto* m = ir::get<ir::MethodDecl>(in_method);
        ci.needs_outer = !is_static_method(*m) && m->kind != "static_init";
    }
    classes_.insert_or_assign(key, &ci);
    by_decl_[class_decl] = &ci;
    for (ir::Node* member : decl->members) {
        if (ir::is<ir::ClassDecl>(member)) {
            add(member, &ci, package);
        } else if (const auto* constant = ir::get<ir::EnumConst>(member); constant != nullptr && constant->body != nullptr) {
            ClassInfo& sub = add(constant->body, &ci, package, false, true);
            sub.enum_const = member;
            sub.needs_outer = false;
            sub.base = ci.qname;
        } else if (ir::is<ir::MethodDecl>(member) || ir::is<ir::FieldDecl>(member)) {
            nested_in(member, ci, package);
        }
    }
    return ci;
}

void Model::nested_in(ir::Node* member, ClassInfo& cls, const std::string& package) {
    ir::Node* method = nullptr;
    std::vector<ir::Node*> stack;
    if (auto* m = ir::get<ir::MethodDecl>(member)) {
        method = member;
        stack = ir::statements(m->body);
    } else if (auto* f = ir::get<ir::FieldDecl>(member)) {
        if (f->init != nullptr) stack.push_back(f->init);
    }
    // depth first, the last child first: the order the anonymous classes are numbered in
    while (!stack.empty()) {
        ir::Node* n = stack.back();
        stack.pop_back();
        if (const auto* local = ir::get<ir::LocalClass>(n)) {
            add(local->decl, &cls, package, true, false, method);
            continue;
        }
        if (auto* created = ir::get<ir::New>(n); created != nullptr && created->body != nullptr) {
            for (ir::Node* a : created->args) stack.push_back(a);
            if (created->outer != nullptr) stack.push_back(created->outer);
            ClassInfo& sub = add(created->body, &cls, package, false, true, method);
            sub.creation = n;
            if (method == nullptr) {   // a field initialiser: an instance one has `this`
                const auto* f = ir::get<ir::FieldDecl>(member);
                sub.needs_outer = !(f->sym && f->sym->is_static);
            }
            continue;
        }
        for (ir::Node* child : ir::children(*n)) stack.push_back(child);
    }
}

void Model::find_supers(ClassInfo& ci) {
    const ir::ClassDecl& d = *ci.decl;
    if (ci.anon && ci.creation != nullptr) {
        const TypeP& t = d.extends ? d.extends : ci.creation->type;
        const auto* named = as_class(t);
        const std::string target = named != nullptr ? named->name : std::string(kObject);
        const ClassInfo* known = info(target);
        const bool library_interface =
            known == nullptr && (library_functional(target, library_) != nullptr ||
                                 (!library_methods(target, library_).empty() && target != kObject && target != "java.lang.Throwable"));
        if ((known != nullptr && known->kind == "interface") || library_interface) {
            ci.base = std::string(kObject);
            ci.ifaces = {target};
        } else {
            ci.base = target;
        }
        return;
    }
    if (ci.enum_const != nullptr) return;
    const auto* extended = as_class(d.extends);
    if (ci.kind == "enum") {
        ci.base = "java.lang.Enum";
    } else if (ci.kind == "record") {
        ci.base = std::string(kObject);
    } else if (extended != nullptr) {
        ci.base = extended->name;
    } else if (ci.kind != "interface") {
        ci.base = std::string(kObject);
    }
    for (const TypeP& t : d.implements)
        if (const auto* named = as_class(t)) ci.ifaces.push_back(named->name);
    if (ci.kind == "interface" && extended != nullptr) ci.ifaces.insert(ci.ifaces.begin(), extended->name);
}

void Model::find_captures(ClassInfo& ci) {
    // member by member: one method's own `x` does not hide the captured `x` another method reads
    for (ir::Node* member : ci.decl->members) {
        std::set<std::string, std::less<>> declared;
        const std::vector<ir::Node*> nodes = ir::walk(member);
        for (const ir::Node* n : nodes) {
            if (const auto* local = ir::get<ir::Local>(n); local != nullptr && local->sym) declared.insert(local->sym->name);
            if (const auto* param = ir::get<ir::Param>(n); param != nullptr && param->sym) declared.insert(param->sym->name);
        }
        for (const ir::Node* n : nodes) {
            const auto* name = ir::get<ir::Name>(n);
            if (name == nullptr || !name->sym || declared.contains(name->sym->name)) continue;
            const bool seen = std::any_of(ci.captures.begin(), ci.captures.end(),
                                          [&](const Capture& c) { return c.name == name->sym->name; });
            if (!seen) ci.captures.push_back({name->sym->name, n->type});
        }
    }
}

void Model::name_anonymous() {
    for (const auto& entry : classes_) {
        ClassInfo& ci = *entry.second;
        if (!(ci.anon || ci.local)) continue;
        std::vector<ir::Node*> stack(ci.decl->members.begin(), ci.decl->members.end());
        while (!stack.empty()) {
            ir::Node* n = stack.back();
            stack.pop_back();
            if (ir::is<ir::ClassDecl>(n) && n != ci.node) continue;   // its own class does its members
            ir::visit(*n, [&](auto& k) {
                if constexpr (requires { k.sym; }) {
                    ir::Sym* s = k.sym.get();
                    if (s != nullptr && s->owner && s->owner->empty() &&
                        (s->kind == ir::SymKind::Field || s->kind == ir::SymKind::Method || s->kind == ir::SymKind::Ctor))
                        s->owner = ci.qname;
                }
            });
            if (ir::is<ir::This>(n)) {
                const auto* t = as_class(n->type);
                if (t != nullptr && t->name.empty()) n->type = ir::class_type(ci.qname);
            }
            if (const auto* m = ir::get<ir::MethodDecl>(n); m != nullptr && ir::present(m->body)) {
                for (ir::Node* s : ir::statements(m->body)) stack.push_back(s);
            } else if (const auto* f = ir::get<ir::FieldDecl>(n); f != nullptr && f->init != nullptr) {
                stack.push_back(f->init);
            } else if (const auto* created = ir::get<ir::New>(n); created != nullptr && created->body != nullptr) {
                for (ir::Node* a : created->args) stack.push_back(a);
                if (created->outer != nullptr) stack.push_back(created->outer);
            } else {
                for (ir::Node* child : ir::children(*n)) stack.push_back(child);
            }
        }
    }
}

// ---- Model: lookups -----------------------------------------------------------------------------------------------------

std::vector<ClassInfo*> Model::all() const {
    std::vector<ClassInfo*> out;
    out.reserve(classes_.size());
    for (const auto& entry : classes_) out.push_back(entry.second);
    return out;
}

ClassInfo* Model::info(std::string_view qname) const {
    if (qname.empty()) return nullptr;
    const auto* found = classes_.find(std::string(qname));
    return found != nullptr ? *found : nullptr;
}

ClassInfo* Model::of_decl(const ir::Node* class_decl) const {
    const auto it = by_decl_.find(class_decl);
    return it == by_decl_.end() ? nullptr : it->second;
}

ClassInfo* Model::of_type(const TypeP& type) const {
    const auto* named = as_class(type);
    return named != nullptr ? info(named->name) : nullptr;
}

std::vector<std::string> Model::supers(std::string_view qname) const {
    if (const ClassInfo* ci = info(qname)) {
        std::vector<std::string> out;
        if (ci->base) out.push_back(*ci->base);
        out.insert(out.end(), ci->ifaces.begin(), ci->ifaces.end());
        return out;
    }
    std::vector<std::string> out = library_supers(qname);
    if (qname != kObject) out.emplace_back(kObject);
    return out;
}

std::vector<std::string> Model::ancestors(std::string_view qname) const {
    std::vector<std::string> out;
    std::deque<std::string> todo = {std::string(qname)};
    std::set<std::string, std::less<>> seen;
    while (!todo.empty()) {
        std::string q = std::move(todo.front());
        todo.pop_front();
        if (!seen.insert(q).second) continue;
        for (std::string& s : supers(q)) todo.push_back(std::move(s));
        out.push_back(std::move(q));
    }
    return out;
}

bool Model::is_sub(std::string_view a, std::string_view b) const {
    if (b == kObject) return true;
    const auto all = ancestors(a);
    return std::find(all.begin(), all.end(), b) != all.end();
}

bool Model::is_interface(std::string_view qname) const {
    if (const ClassInfo* ci = info(qname)) return ci->kind == "interface";
    static const std::set<std::string, std::less<>> interfaces = {
        "java.lang.Comparable", "java.lang.Iterable", "java.util.Iterator", "java.lang.CharSequence",
        "java.util.List", "java.util.Map", "java.util.Set", "java.util.Collection"};
    return library_functional(qname, library_) != nullptr || interfaces.contains(qname);
}

bool Model::subclassed(std::string_view qname) const {
    return std::any_of(classes_.begin(), classes_.end(), [&](const auto& e) { return e.second->base == qname; });
}

std::optional<MethodMatch> Model::method_decl(const ir::Sym& sym) const {
    if (!sym.owner) return std::nullopt;
    const bool ctor = sym.kind != ir::SymKind::Method;
    for (const std::string& q : ancestors(*sym.owner)) {
        ClassInfo* ci = info(q);
        if (ci == nullptr) continue;
        for (ir::Node* m : ci->methods(ctor ? std::string_view("<init>") : std::string_view(sym.name))) {
            const auto* decl = ir::get<ir::MethodDecl>(m);
            if (decl->params.size() != sym.params.size()) continue;
            bool same = true;
            for (std::size_t k = 0; k < sym.params.size() && same; ++k) {
                const auto* p = ir::get<ir::Param>(decl->params[k]);
                same = erase(p != nullptr ? p->type : TypeP()) == erase(sym.params[k]);
            }
            if (same) return MethodMatch{ci, m};
        }
        if (ctor) break;
    }
    return std::nullopt;
}

std::optional<Override> Model::overrides(const ClassInfo& cls, const ir::Node* method) const {
    const auto* m = ir::get<ir::MethodDecl>(method);
    if (m == nullptr || m->kind != "method" || is_static_method(*m) || has_mod(m->mods, "private")) return std::nullopt;
    std::vector<TypeP> own;   // the types of m's parameters
    for (const ir::Node* p : m->params) {
        const auto* param = ir::get<ir::Param>(p);
        own.push_back(param != nullptr ? param->type : TypeP());
    }
    std::optional<Override> found;
    std::set<std::string, std::less<>> seen;
    std::deque<std::string> todo;
    for (std::string& s : supers(cls.qname)) todo.push_back(std::move(s));
    while (!todo.empty()) {
        const std::string q = std::move(todo.front());
        todo.pop_front();
        if (!seen.insert(q).second) continue;
        if (const ClassInfo* sci = info(q)) {
            for (const ir::Node* sn : sci->methods(m->name ? std::optional<std::string_view>(*m->name) : std::nullopt)) {
                const auto* sm = ir::get<ir::MethodDecl>(sn);
                if (sm->kind != "method" || sm->params.size() != own.size() || is_static_method(*sm) || has_mod(sm->mods, "private"))
                    continue;
                std::vector<TypeP> declared;
                bool same = true;
                for (std::size_t k = 0; k < own.size() && same; ++k) {
                    const auto* sp = ir::get<ir::Param>(sm->params[k]);
                    declared.push_back(sp != nullptr ? sp->type : TypeP());
                    same = matches(declared.back(), own[k]);
                }
                if (same) found = Override{std::move(declared), sm->ret};
            }
        } else {
            for (const Signature& sig : library_methods(q, library_)) {
                if (!m->name || sig.name != *m->name || sig.params.size() != own.size()) continue;
                bool same = true;
                for (std::size_t k = 0; k < own.size() && same; ++k) same = matches(sig.params[k], own[k]);
                if (same) found = Override{sig.params, sig.result};
            }
        }
        for (std::string& s : supers(q)) todo.push_back(std::move(s));
    }
    return found;
}

std::optional<Signature> Model::functional(std::string_view qname) const {
    if (const Signature* lib = library_functional(qname, library_)) return *lib;
    const ClassInfo* ci = info(qname);
    if (ci == nullptr || ci->kind != "interface") return std::nullopt;
    std::vector<Signature> abstract;
    for (const std::string& q : ancestors(qname)) {
        const ClassInfo* sci = info(q);
        if (sci == nullptr) {
            if (const Signature* lib = library_functional(q, library_)) {
                // (the C++17 writer's: an interface may declare again the method it inherits, still one method)
                const bool known = library_ == Library::Cpp17 && std::any_of(abstract.begin(), abstract.end(), [&](const Signature& a) {
                    return a.name == lib->name && a.params.size() == lib->params.size();
                });
                if (!known) abstract.push_back(*lib);
            }
            continue;
        }
        if (sci->kind != "interface") continue;
        for (const ir::Node* mn : sci->methods()) {
            const auto* m = ir::get<ir::MethodDecl>(mn);
            const std::string name = m->name.value_or("");
            if (ir::present(m->body) || is_static_method(*m) || name == "toString" || name == "equals" || name == "hashCode") continue;
            const bool known = std::any_of(abstract.begin(), abstract.end(), [&](const Signature& a) {
                return a.name == name && a.params.size() == m->params.size();
            });
            if (known) continue;
            std::vector<TypeP> params;
            for (const ir::Node* p : m->params) {
                const auto* param = ir::get<ir::Param>(p);
                params.push_back(param != nullptr ? param->type : TypeP());
            }
            abstract.push_back({name, std::move(params), m->ret});
        }
    }
    if (abstract.size() != 1) return std::nullopt;
    return std::move(abstract.front());
}

std::vector<std::string> Model::cycles() const {
    // (the graph is only searched: the result is sorted below, so its hash order never shows)
    // what each class's instance fields can reach ("*": anything at all, it may hold this class again)
    std::unordered_map<std::string, std::set<std::string>> graph;
    std::unordered_map<std::string, std::vector<std::string>> subclasses;   // base -> the keys of its subclasses
    for (const auto& [key, ci] : classes_) {
        if (ci->base) subclasses[*ci->base].push_back(key);
        std::set<std::string>& out = graph[ci->qname];
        for (const ir::Node* fn : ci->fields()) {
            const auto* f = ir::get<ir::FieldDecl>(fn);
            if (!f->sym || f->sym->is_static) continue;
            std::vector<std::string> refs;
            collect_refs(f->type, refs);
            for (const std::string& q : refs) {
                if (classes_.contains(q)) out.insert(q);
                else if (holds_anything(q)) out.insert("*");
            }
        }
        if (ci->needs_outer && ci->outer != nullptr) out.insert(ci->outer->qname);
    }
    std::vector<std::string> result;
    for (const auto& [q, edges] : graph) {
        std::set<std::string> seen;
        std::vector<std::string> todo(edges.begin(), edges.end());
        bool hit = false;
        while (!todo.empty() && !hit) {
            const std::string x = std::move(todo.back());
            todo.pop_back();
            if (x == q || x == "*") {
                hit = true;
                break;
            }
            if (!seen.insert(x).second) continue;
            if (const auto g = graph.find(x); g != graph.end()) todo.insert(todo.end(), g->second.begin(), g->second.end());
            // a field of type X may hold a subclass of X
            if (const auto s = subclasses.find(x); s != subclasses.end())
                for (const std::string& sub : s->second)
                    if (!seen.contains(sub)) todo.push_back(sub);
        }
        if (hit) result.push_back(classes_.at(q)->cname);
    }
    std::sort(result.begin(), result.end());
    return result;
}

// ---- literals ---------------------------------------------------------------------------------------------------------

std::string char_literal(std::uint32_t code) {
    if (code >= 32 && code < 127 && code != '\\' && code != '\'') return std::format("u'{}'", static_cast<char>(code));
    return std::format("(char16_t){}", code);
}

bool constant_init(const ir::FieldDecl& field) {
    const ir::Node* init = field.init;
    while (const auto* paren = ir::get<ir::Paren>(init)) init = paren->x;
    if (const auto* negated = ir::get<ir::Unary>(init); negated != nullptr && negated->op == "-" && ir::is<ir::Lit>(negated->x))
        init = negated->x;
    const auto* lit = ir::get<ir::Lit>(init);
    return lit != nullptr && !std::holds_alternative<std::monostate>(lit->value) &&
           !std::holds_alternative<std::string>(lit->value) && field.type && field.type->is_prim();
}

// ---- reading a Java tree ----------------------------------------------------------------------------------------------------

ir::TypeP type_of(const ir::Node* node) {
    if (node == nullptr) return {};
    if (node->type) return node->type;
    if (const auto* name = ir::get<ir::Name>(node); name != nullptr && name->sym) return name->sym->type;
    if (const auto* local = ir::get<ir::Local>(node)) return local->type ? local->type : (local->sym ? local->sym->type : ir::TypeP());
    if (const auto* param = ir::get<ir::Param>(node)) return param->type ? param->type : (param->sym ? param->sym->type : ir::TypeP());
    return {};
}

std::string_view kind_of(const ir::TypeP& type) { return type ? type->kind() : std::string_view(); }

std::string_view class_name(const ir::TypeP& type) {
    if (!type) return {};
    const auto* c = std::get_if<ir::ClassType>(&type->body);
    return c != nullptr ? std::string_view(c->name) : std::string_view();
}

ir::TypeP elem_of(const ir::TypeP& type) {
    if (!type) return {};
    const auto* a = std::get_if<ir::ArrayType>(&type->body);
    return a != nullptr ? a->elem : ir::TypeP();
}

ir::MethodDecl& method_of(const ir::Node* node) {
    auto* m = ir::get<ir::MethodDecl>(const_cast<ir::Node*>(node));
    if (m == nullptr) throw Decline("a member that is not a method where one was expected");
    return *m;
}
ir::FieldDecl& field_of(const ir::Node* node) {
    auto* f = ir::get<ir::FieldDecl>(const_cast<ir::Node*>(node));
    if (f == nullptr) throw Decline("a member that is not a field where one was expected");
    return *f;
}
const ir::Param& param_of(const ir::Node* node) {
    const auto* p = ir::get<ir::Param>(node);
    if (p == nullptr) throw Decline("a parameter that is not a Param");
    return *p;
}
ir::Sym& need_sym(const ir::SymP& sym, std::string_view what) {
    if (!sym) throw Decline(std::string(what) + " the front end did not resolve");
    return *sym;
}

std::vector<ir::Node*> body_of(const ir::MethodDecl& method) {
    std::vector<ir::Node*> out = ir::statements(method.body);
    if (out.size() == 1) {
        if (const auto* block = ir::get<ir::Block>(out[0])) return block->stmts;
    }
    return out;
}

bool is_static(const ir::MethodDecl& method) { return has_mod(method.mods, "static") || (method.sym && method.sym->is_static); }
bool is_private(const ir::MethodDecl& method) { return has_mod(method.mods, "private"); }

bool is_prim_kind(std::string_view k) { return k == "bool" || k == "i8" || k == "i16" || k == "u16" || k == "i32" || k == "i64" || k == "f32" || k == "f64"; }
bool is_integral_kind(std::string_view k) { return k == "i8" || k == "i16" || k == "u16" || k == "i32" || k == "i64"; }
bool is_float_kind(std::string_view k) { return k == "f32" || k == "f64"; }
bool is_numeric_kind(std::string_view k) { return is_integral_kind(k) || is_float_kind(k); }

std::string_view boxed_kind(const ir::TypeP& type) {
    const std::string_view n = class_name(type);
    if (n == "java.lang.Integer") return "i32";
    if (n == "java.lang.Long") return "i64";
    if (n == "java.lang.Double") return "f64";
    if (n == "java.lang.Float") return "f32";
    if (n == "java.lang.Short") return "i16";
    if (n == "java.lang.Byte") return "i8";
    if (n == "java.lang.Boolean") return "bool";
    if (n == "java.lang.Character") return "u16";
    return {};
}

ir::TypeP prim_by_kind(std::string_view k) {
    if (k == "i32") return ir::i32_type();
    if (k == "bool") return ir::bool_type();
    if (k == "i64") return ir::prim_type(ir::Prim::I64);
    if (k == "f64") return ir::prim_type(ir::Prim::F64);
    if (k == "f32") return ir::prim_type(ir::Prim::F32);
    if (k == "i16") return ir::prim_type(ir::Prim::I16);
    if (k == "i8") return ir::prim_type(ir::Prim::I8);
    if (k == "u16") return ir::prim_type(ir::Prim::U16);
    throw Decline("the primitive " + std::string(k));
}

ir::TypeP promoted(const ir::TypeP& a, const ir::TypeP& b) {
    const std::string_view x = kind_of(a), y = kind_of(b);
    if (x == "f64" || y == "f64") return ir::prim_type(ir::Prim::F64);
    if (x == "f32" || y == "f32") return ir::prim_type(ir::Prim::F32);
    if (x == "i64" || y == "i64") return ir::prim_type(ir::Prim::I64);
    return ir::i32_type();
}
ir::TypeP unary_promoted(const ir::TypeP& a) {
    const std::string_view x = kind_of(a);
    if (x == "i64" || x == "f32" || x == "f64") return a;
    return ir::i32_type();
}

bool is_pure(const ir::Node* node) {
    node = strip_paren(node);
    if (node == nullptr) return true;
    if (ir::is<ir::Lit>(node) || ir::is<ir::Name>(node) || ir::is<ir::This>(node) || ir::is<ir::TypeName>(node)) return true;
    if (const auto* s = ir::get<ir::Select>(node)) return is_pure(s->obj);
    if (const auto* l = ir::get<ir::Length>(node)) return is_pure(l->arr);
    return false;
}

// ---- the whole program ----------------------------------------------------------------------------------------------------

bool is_abstract(const ClassInfo& cls) { return cls.kind == "interface" || has_mod(cls.decl->mods, "abstract"); }
bool is_field_static(const ir::FieldDecl& f) { return has_mod(f.mods, "static") || (f.sym && f.sym->is_static); }

std::string binary_name(const ClassInfo& cls) {
    if (cls.outer == nullptr || !cls.qname.starts_with(cls.outer->qname + ".")) return cls.qname;
    return binary_name(*cls.outer) + "$" + cls.qname.substr(cls.outer->qname.size() + 1);
}

std::string short_code(const ir::TypeP& type) {
    const std::string_view k = kind_of(type);
    if (is_prim_kind(k)) return std::string(k == "u16" ? "char" : k);
    if (k == "array") return short_code(elem_of(type)) + "_arr";
    if (k == "class") {
        const std::string_view n = class_name(type);
        if (n == "java.lang.String") return "str";
        const std::size_t dot = n.rfind('.');
        std::string s(dot == std::string_view::npos ? n : n.substr(dot + 1));
        std::replace(s.begin(), s.end(), '$', '_');
        return s;
    }
    return std::string(k);
}

WholeProgram::WholeProgram(Arena& arena, std::span<ir::Node* const> units, std::span<const desugar::Form> keep) : units_(units.begin(), units.end()) {
    desugar::run(arena, units, keep);
    model_ = std::make_unique<Model>(units);
    model_->name_anonymous();
}

void WholeProgram::analyse(const std::string& main) {
    const auto codes_of = [](const ir::MethodDecl& m) {
        std::string codes;
        for (const ir::Node* pn : m.params) codes += "_" + short_code(erase(param_of(pn).type));
        return codes;
    };
    std::map<std::string, std::set<std::string>> signatures;
    for (const auto& [qname, cls] : model_->classes())
        for (const ir::Node* mn : cls->methods())
            if (const ir::MethodDecl& m = method_of(mn); m.kind == "method") signatures[m.name.value_or("")].insert(codes_of(m));
    for (const char* object_method : {"toString", "hashCode"}) signatures[object_method].insert("");
    signatures["equals"].insert("_object");
    for (const auto& [name, sigs] : signatures)
        if (sigs.size() > 1) overloaded_.insert(name);
    for (const auto& [qname, cls] : model_->classes()) {
        if (cls->kind != "class" || cls->base.value_or("java.lang.Object") != "java.lang.Object" || !cls->ifaces.empty() || is_abstract(*cls)) continue;
        if (model_->subclassed(qname)) continue;
        bool plain = true;
        for (const ir::Node* member : cls->members()) {
            if (const auto* f = ir::get<ir::FieldDecl>(member); f != nullptr && !is_field_static(*f)) plain = false;
            if (const auto* m = ir::get<ir::MethodDecl>(member)) {
                if (m->kind == "method" && !is_static(*m)) plain = false;
                if (m->kind == "init") plain = false;
                if (m->kind == "ctor" && !m->params.empty()) plain = false;
            }
        }
        if (!plain) continue;
        const auto mentions = [&](const ir::TypeP& t) {   // (a type of the class in use: it has a type of its own)
            std::vector<const ir::Type*> todo;
            if (t) todo.push_back(t.get());
            while (!todo.empty()) {
                const ir::Type* x = todo.back();
                todo.pop_back();
                if (const auto* c = std::get_if<ir::ClassType>(&x->body)) {
                    if (c->name == qname) return true;
                    for (const ir::TypeP& a : c->args) todo.push_back(a.get());
                } else if (const auto* a = std::get_if<ir::ArrayType>(&x->body)) {
                    if (a->elem) todo.push_back(a->elem.get());
                }
            }
            return false;
        };
        for (ir::Node* unit : units_) {
            for_each_node(unit, [&](const ir::Node* n) {
                if (!plain || ir::is<ir::TypeName>(n)) return;
                if (const auto* nw = ir::get<ir::New>(n); nw != nullptr && nw->sym && nw->sym->owner == qname) plain = false;
                if (mentions(n->type)) plain = false;
                if (const auto* l = ir::get<ir::Local>(n); l != nullptr && mentions(l->type)) plain = false;
                if (const auto* p = ir::get<ir::Param>(n); p != nullptr && mentions(p->type)) plain = false;
                if (const auto* f = ir::get<ir::FieldDecl>(n); f != nullptr && mentions(f->type)) plain = false;
                if (const auto* m = ir::get<ir::MethodDecl>(n); m != nullptr && mentions(m->ret)) plain = false;
            });
        }
        if (plain) static_only_.insert(qname);
    }
    std::vector<const ClassInfo*> found;   // the main class
    for (const auto& [qname, cls] : model_->classes()) {
        for (const ir::Node* mn : cls->methods("main")) {
            const ir::MethodDecl& m = method_of(mn);
            if (!is_static(m) || m.params.size() != 1) continue;
            const ir::TypeP t = param_of(m.params[0]).type;
            if (kind_of(t) == "array" && class_name(elem_of(t)) == "java.lang.String") found.push_back(cls);
        }
    }
    if (!main.empty()) {
        for (const ClassInfo* c : found) {
            if (c->qname == main || c->cname == main || (c->qname.size() > main.size() && c->qname.ends_with("." + main))) {
                main_cls_ = c;
                return;
            }
        }
        throw Decline("no main method in the class " + main);
    }
    if (found.size() != 1) throw Decline(found.empty() ? "no class has a main method" : "several classes have a main method");
    main_cls_ = found[0];
}

bool WholeProgram::is_lib_throwable(std::string_view qname) const { return model_->info(qname) == nullptr && is_throwable_type(qname); }
bool WholeProgram::is_throwable_type(std::string_view qname) const { return qname == "java.lang.Throwable" || model_->is_sub(qname, "java.lang.Throwable"); }
const ClassInfo* WholeProgram::program_class(const ir::TypeP& type) const { return kind_of(type) == "class" ? model_->info(class_name(type)) : nullptr; }
const ClassInfo* WholeProgram::base_class(const ClassInfo& cls) const { return cls.base ? model_->info(*cls.base) : nullptr; }

std::vector<const ClassInfo*> WholeProgram::ancestors(const ClassInfo& cls) const {
    std::vector<const ClassInfo*> out;
    for (const std::string& q : model_->ancestors(cls.qname))
        if (const ClassInfo* c = model_->info(q); c != nullptr && c != &cls) out.push_back(c);
    return out;
}

bool WholeProgram::is_object_method(const ir::MethodDecl& m) const {
    const std::string n = m.name.value_or("");
    if (n == "toString" || n == "hashCode") return m.params.empty();
    if (n == "equals") return m.params.size() == 1 && class_name(param_of(m.params[0]).type) == "java.lang.Object";
    return false;
}

std::string WholeProgram::overload_suffix(const ir::MethodDecl& m) const {
    if (is_object_method(m) || m.params.empty() || !overloaded_.contains(m.name.value_or(""))) return "";
    std::string out;
    for (const ir::Node* pn : m.params) out += "_" + short_code(erase(param_of(pn).type));
    return out;
}

}  // namespace cb::translate::backends::jmodel
