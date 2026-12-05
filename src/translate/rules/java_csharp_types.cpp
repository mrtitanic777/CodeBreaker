// translate/rules/java_csharp_types.cpp -- the Java to C# rule set, types: Java's types restated as .NET's, and the runtime helpers the program needs.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- types ----------------------------------------------------------------------------------------------------------------------

TypeP Pass::cs(const TypeP& t) {
    if (!t) return t;
    if (const auto* p = std::get_if<ir::PrimType>(&t->body)) {
        if (p->prim == ir::Prim::U16 && !p->encoding) return char_type();
        return t;
    }
    if (const auto* a = std::get_if<ir::ArrayType>(&t->body)) {
        ir::ArrayType next = *a;
        next.elem = cs(a->elem);
        return ir::make_type(std::move(next));
    }
    if (const auto* w = std::get_if<ir::WildcardType>(&t->body)) {
        if (w->bound && w->bound->mode == ir::BoundMode::Extends) return cs(w->bound->type);
        return ir::class_type("System.Object");
    }
    const auto* c = std::get_if<ir::ClassType>(&t->body);
    if (c == nullptr) return t;
    const std::string& q = c->name;
    std::vector<TypeP> args;
    for (const TypeP& a : c->args) args.push_back(cs(a));
    if (const ir::ClassDecl* own = class_named(q)) {
        if (q == "java.lang.Class" || q == "java.lang.reflect.Constructor") return ir::class_type(q);   // (of no type: see prepare)
        if (args.empty() && !own->typeparams.empty()) args.assign(own->typeparams.size(), ir::class_type("System.Object"));   // a raw use: of Object
        ir::ClassType next = *c;
        next.args = std::move(args);
        return ir::make_type(std::move(next));
    }
    if (const auto prim = box_prim(q)) {
        const TypeP number = *prim == ir::Prim::U16 ? char_type() : ir::prim_type(*prim);
        return c->nullable ? ir::class_type("System.Nullable", {number}) : number;
    }
    if (const auto f = function_table().find(q); f != function_table().end()) {
        std::vector<TypeP> given = c->args;
        if (given.empty()) {   // a raw use: the type arguments are Object
            static const std::unordered_map<std::string_view, std::size_t> raw = {
                {"java.util.function.Function", 2}, {"java.util.function.BiFunction", 3}, {"java.util.function.Supplier", 1},
                {"java.util.function.Consumer", 1}, {"java.util.function.BiConsumer", 2}, {"java.util.function.Predicate", 1},
                {"java.util.function.BiPredicate", 2}, {"java.util.function.IntFunction", 1}, {"java.util.function.ToIntFunction", 1},
                {"java.util.Comparator", 1}};
            if (const auto r = raw.find(q); r != raw.end()) given.assign(r->second, obj_type());
        }
        std::vector<TypeP> mapped;
        for (const TypeP& a : f->second.arguments(given)) mapped.push_back(cs(a));
        return ir::class_type(std::string(f->second.generic), std::move(mapped));
    }
    if (const auto g = generic_table().find(q); g != generic_table().end()) {
        if (g->second.first.starts_with("J")) {
            runtime_.insert("JavaRt");
            runtime_.insert("JavaCollections");
        }
        if (args.empty()) args.assign(g->second.second, ir::class_type("System.Object"));
        if (args.size() != g->second.second) throw Declined{"type", "the type " + ir::to_text(*t)};
        return ir::class_type(std::string(g->second.first), std::move(args));
    }
    if (const auto m = class_table().find(q); m != class_table().end()) {
        const std::string name(m->second);
        if (name == "JavaRandom") runtime_.insert("JavaRt");
        if ((name == "System.IComparable" || name == "System.Collections.Generic.IEnumerable")) {
            if (args.empty() && name.ends_with("IEnumerable")) args.push_back(ir::class_type("System.Object"));
            return ir::class_type(name, std::move(args));
        }
        return ir::class_type(name);
    }
    if (q == "java.util.stream.Stream" || q == "java.util.stream.IntStream" || q == "java.util.Optional" || q == "java.util.OptionalInt" ||
        q == "java.util.OptionalDouble" || q == "java.util.stream.Collector") {
        runtime_.insert("JavaRt");
        runtime_.insert("JavaCollections");
        runtime_.insert("JavaStreams");
        if (q == "java.util.stream.IntStream") return ir::class_type("JIntStream");
        if (q == "java.util.OptionalInt") return ir::class_type("JOptionalInt");
        if (q == "java.util.OptionalDouble") return ir::class_type("JOptionalDouble");
        if (q == "java.util.stream.Stream" && args.size() == 1) return ir::class_type("JStream", std::move(args));
        if (q == "java.util.Optional" && args.size() == 1) return ir::class_type("JOptional", std::move(args));
        if (q == "java.util.stream.Collector" && args.size() == 3) return ir::class_type("JCollector", {args[0], args[2]});
        throw Declined{"type", "the raw type " + ir::to_text(*t)};
    }
    if (library_name(q)) throw Declined{"library", "the Java library class " + q + " has no C# mapping"};
    if (args.empty()) return t;
    ir::ClassType next = *c;   // (a runtime class: its arguments restated)
    next.args = std::move(args);
    return ir::make_type(std::move(next));
}

// Every type of the tree restated as .NET's.
void Pass::retype(Node* root) {
    for (Node* n : ir::walk(root)) {
        n->type = cs(n->type);
        ir::visit(*n, [&](auto& k) {
            using K = std::decay_t<decltype(k)>;
            if constexpr (std::is_same_v<K, ir::Local> || std::is_same_v<K, ir::Param> || std::is_same_v<K, ir::FieldDecl>) k.type = cs(k.type);
            if constexpr (std::is_same_v<K, ir::MethodDecl>) k.ret = cs(k.ret);
            if constexpr (std::is_same_v<K, ir::NewArray>) k.elem = cs(k.elem);
            if constexpr (std::is_same_v<K, ir::InstanceOf>) k.test = cs(k.test);
            if constexpr (std::is_same_v<K, ir::ClassLit>) k.of = cs(k.of);
            if constexpr (std::is_same_v<K, ir::Catch>) {
                for (TypeP& t : k.types) t = cs(t);
            }
            if constexpr (std::is_same_v<K, ir::ClassDecl>) {
                k.extends = cs(k.extends);
                for (TypeP& t : k.implements) t = cs(t);
                for (Node* tp : k.tparams) {
                    if (auto* p = ir::get<ir::TypeParam>(tp)) {
                        for (TypeP& b : p->bounds) b = cs(b);
                    }
                }
            }
            if constexpr (std::is_same_v<K, ir::MethodDecl>) {
                for (Node* tp : k.tparams) {
                    if (auto* p = ir::get<ir::TypeParam>(tp)) {
                        for (TypeP& b : p->bounds) b = cs(b);
                    }
                }
            }
            if constexpr (std::is_same_v<K, ir::Call>) {
                for (ir::TypeArg& a : k.typeargs) {
                    if (auto* t = std::get_if<TypeP>(&a)) *t = cs(*t);
                }
            }
            if constexpr (requires { k.sym; }) {
                if (k.sym != nullptr) {
                    auto copy = std::make_shared<ir::Sym>(*k.sym);
                    copy->type = cs(copy->type);
                    copy->ret = cs(copy->ret);
                    for (TypeP& p : copy->params) p = cs(p);
                    k.sym = std::move(copy);
                }
            }
        });
    }
}

// The runtime files the tree names.
void Pass::note_runtime(Node* root) {
    for (Node* n : ir::walk(root)) {
        const std::string* q = qual(n->type);
        if (q == nullptr) continue;
        if (*q == "JavaRt" || *q == "JavaRandom") runtime_.insert("JavaRt");
        if (*q == "JLib" || q->starts_with("JHash") || q->starts_with("JLinked") || *q == "JIterator") {
            runtime_.insert("JavaRt");
            runtime_.insert("JavaCollections");
        }
        if (*q == "JavaCharTypes") runtime_.insert("JavaCharTypes");
        if (q->starts_with("JStream") || q->starts_with("JIntStream") || q->starts_with("JOptional") || q->starts_with("JCollect") || *q == "JCompare") {
            runtime_.insert("JavaRt");
            runtime_.insert("JavaCollections");
            runtime_.insert("JavaStreams");
        }
    }
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
