// translate/rules/java_csharp_calls.cpp -- the Java to C# rule set, calls (library, program and method references), lambdas and the expression dispatch.
#include "translate/rules/java_csharp_pass.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// What the registry has no one template for: streams, Optional and Collectors (the runtime's JStream ...), String.format, a Comparator's
// combinators, the collections' iterators and their equality, Map's merge and compute, List.of, Set.of, Map.of and Arrays.asList.
Node* Pass::library_call(Node* e) {
    auto& c = *ir::get<ir::Call>(e);
    const ir::Sym& s = *c.sym;
    const std::string owner = s.owner.value_or("");
    const auto arguments = [&] {
        std::vector<Node*> out;
        for (Node* a : c.args) out.push_back(expr(a));
        return out;
    };
    const auto uses = [&] {
        runtime_.insert("JavaRt");
        runtime_.insert("JavaCollections");
        runtime_.insert("JavaStreams");
    };
    // the type argument javac inferred for the call's result: what C# cannot infer for an untyped lambda
    const auto result_arg = [&](std::size_t i) -> TypeP {
        const auto* ct = e->type ? std::get_if<ir::ClassType>(&e->type->body) : nullptr;
        if (ct == nullptr || i >= ct->args.size()) throw Declined{"library", owner + "." + s.name + " with no inferred type"};
        return ct->args[i];
    };
    const auto on_target = [&]() -> Node* {
        uses();
        c.target = expr(c.target);
        for (Node*& a : c.args) a = expr(a);
        return e;
    };
    const auto on_type = [&](const TypeP& type, const std::string& name, std::vector<Node*> args) {
        uses();
        auto sym = mk_.method(name, qual(type) != nullptr ? std::optional<std::string>(*qual(type)) : std::nullopt, true);
        return ir::make(arena_, ir::Call{.target = mk_.type_name(type), .sym = sym, .args = std::move(args)}, e->type);
    };
    const auto lib = [&](const std::string& name, std::vector<Node*> args, std::vector<TypeP> typeargs = {}) {
        uses();
        auto* made = ir::get<ir::Call>(mk_.static_call("JLib", name, std::move(args), e->type));
        for (TypeP& t : typeargs) made->typeargs.push_back(std::move(t));
        return ir::make(arena_, std::move(*made), e->type);
    };
    const bool is_static = s.is_static || ir::is<ir::TypeName>(c.target);
    const auto family = family_table().find(owner);
    const std::string fam = family != family_table().end() ? family->second : std::string();

    if (owner == "java.lang.Number" && !is_static && c.args.empty() && c.target != nullptr) {   // a Number is an object here: its box's value
        static const std::unordered_map<std::string_view, std::string_view> values = {{"intValue", "numberInt"},     {"longValue", "numberLong"},
                                                                                      {"doubleValue", "numberDouble"}, {"floatValue", "numberFloat"},
                                                                                      {"shortValue", "numberShort"}, {"byteValue", "numberByte"}};
        if (const auto v = values.find(s.name); v != values.end()) return lib(std::string(v->second), {expr(c.target)});
    }
    if (owner == "java.util.stream.Stream") return is_static ? on_type(ir::class_type("JStream", {result_arg(0)}), s.name, arguments()) : on_target();
    if (owner == "java.util.stream.IntStream") return is_static ? on_type(ir::class_type("JIntStream"), s.name, arguments()) : on_target();
    if (owner == "java.util.Optional" || owner == "java.util.OptionalInt" || owner == "java.util.OptionalDouble") {
        if (!is_static) return on_target();
        const TypeP type = owner == "java.util.Optional" ? ir::class_type("JOptional", {result_arg(0)})
                                                         : ir::class_type(owner == "java.util.OptionalInt" ? "JOptionalInt" : "JOptionalDouble");
        return on_type(type, s.name, arguments());
    }
    if (owner == "java.util.stream.Collectors") return on_type(ir::class_type("JCollectors", {result_arg(0)}), s.name, arguments());
    if (owner == "java.util.Comparator" && s.name != "compare") {
        std::vector<Node*> all;
        if (!is_static) all.push_back(expr(c.target));
        for (Node* a : arguments()) all.push_back(a);
        return on_type(ir::class_type("JCompare", {result_arg(0)}), s.name, std::move(all));
    }
    if (owner == "java.util.Arrays" && s.name == "stream" && c.args.size() == 1) {
        const auto* array = c.args[0]->type ? std::get_if<ir::ArrayType>(&c.args[0]->type->body) : nullptr;
        if (array != nullptr && array->elem && array->elem->kind() == "i32") return on_type(ir::class_type("JIntStream"), "of", arguments());
        if (array == nullptr || array->elem->is_prim()) throw Declined{"library", "Arrays.stream of this array"};
        return on_type(ir::class_type("JStream", {array->elem}), "of", arguments());
    }
    if (owner == "java.util.List" && s.name == "of" && is_static) return lib("listOf", arguments(), {result_arg(0)});
    if (owner == "java.lang.String" && ((s.name == "format" && is_static) || s.name == "formatted")) {
        if (s.name == "format" && !c.args.empty() && !is_java_string(c.args[0]->type)) throw Declined{"library", "String.format with a Locale"};
        std::vector<Node*> all;
        if (s.name == "formatted") all.push_back(expr(c.target));
        for (Node* a : arguments()) all.push_back(a);
        return lib("format", std::move(all));
    }
    if (owner == "java.io.PrintStream" && (s.name == "printf" || s.name == "format") && c.target != nullptr) {
        if (!c.args.empty() && !is_java_string(c.args[0]->type)) throw Declined{"library", "printf with a Locale"};
        Node* text = lib("format", arguments());
        text->type = ir::class_type("java.lang.String");
        return mk_.call(expr(c.target), "Write", {text}, ir::void_type());
    }
    if (owner == "java.lang.Comparable" && s.name == "compareTo" && c.args.size() == 1 && c.target != nullptr)   // (a bounded type variable: C# has no bound here)
        return lib("Natural", {expr(c.target), expr(c.args[0])});
    if (owner == "java.util.Iterator") {
        if ((s.name == "hasNext" || s.name == "next") && c.args.empty()) return on_target();
        throw Declined{"library", "Iterator." + s.name};
    }
    if (!fam.empty() && !is_static) {
        if ((fam == "List" || fam == "Set") && s.name == "iterator" && c.args.empty() && c.target != nullptr) {
            const std::string* held = qual(c.target->type);
            const auto kind = held != nullptr ? family_table().find(*held) : family_table().end();
            if (kind != family_table().end() && (kind->second == "Set" || kind->second == "Map")) {
                const std::optional<std::string> made = concrete(c.target);
                if (!made || !ordered(*made)) throw Declined{"hash-order", "iterating a " + made.value_or("?") + ": Java visits it in hash order, .NET in another"};
            }
            Node* target = strip(c.target);
            return lib("iteratorOf", {ir::is<ir::Call>(target) ? call(target, false) : expr(c.target)});
        }
        if (fam == "Map" && c.target != nullptr &&
            ((s.name == "merge" && c.args.size() == 3) || (s.name == "putIfAbsent" && c.args.size() == 2) ||
             ((s.name == "computeIfAbsent" || s.name == "computeIfPresent" || s.name == "compute") && c.args.size() == 2))) {
            std::vector<Node*> all{expr(c.target)};
            for (Node* a : arguments()) all.push_back(a);
            return lib(s.name, std::move(all));
        }
    }
    if (owner == "java.util.Set" && s.name == "of" && is_static) return lib("setOf", arguments(), {result_arg(0)});
    if (owner == "java.util.Map" && s.name == "of" && is_static) {
        std::vector<Node*> pairs;
        for (std::size_t i = 0; i + 1 < c.args.size(); i += 2)
            pairs.push_back(mk_.static_call("System.ValueTuple", "Create", {expr(c.args[i]), expr(c.args[i + 1])}, TypeP{}));
        return lib("mapOf", std::move(pairs), {result_arg(0), result_arg(1)});
    }
    if (owner == "java.util.Arrays" && s.name == "asList") {
        const TypeP list = ir::class_type("java.util.ArrayList", {result_arg(0)});
        const auto make_list = [&](std::vector<Node*> args) {
            return ir::make(arena_, ir::New{.sym = ir::make_sym(ir::SymKind::Ctor, "List"), .args = std::move(args)}, list);
        };
        if (c.args.size() == 1 && c.args[0]->type && c.args[0]->type->kind() == "array") {
            // the list reads the array as it is later: a copy is the same while nothing in the program ever stores into an array of this type
            if (stored_arrays_.contains(ir::to_text(*c.args[0]->type)))
                throw Declined{"library", "Arrays.asList over an existing array: Java's list writes through to it"};
            return make_list({expr(c.args[0])});
        }
        if (c.args.empty()) return make_list({});
        const TypeP elem = result_arg(0);
        return make_list({ir::make(arena_, ir::NewArray{.elem = elem, .init = arguments()}, ir::array_of(elem))});
    }
    if (s.name == "stream" && c.args.empty() && c.target != nullptr && (fam == "List" || fam == "Set")) {
        if (const std::string* held = qual(c.target->type); held != nullptr && family_table().contains(*held) && family_table().at(*held) == "Set") {
            const std::optional<std::string> made = concrete(c.target);
            if (!made || !ordered(*made)) throw Declined{"hash-order", "streaming a " + made.value_or("?") + ": Java visits it in hash order, .NET in another"};
        }
        return lib("stream", {expr(c.target)});
    }
    // equals and hashCode of a collection compare what it holds
    if (c.target != nullptr && ((s.name == "equals" && c.args.size() == 1) || (s.name == "hashCode" && c.args.empty()))) {
        const std::optional<std::string> held = concrete(c.target);
        const bool list = fam == "List" && owner != "java.lang.Iterable";   // (a list is equal when its elements are, in order)
        if (list || ((fam == "Map" || fam == "Set") && held && *held != "java.util.TreeMap" && *held != "java.util.TreeSet" && *held != "java.util.Hashtable")) {
            if (s.name == "hashCode") return lib("Hash", {expr(c.target)});
            return lib("Equal", {expr(c.target), expr(c.args[0])});
        }
    }
    // the statics javac's members for a record call, and the ones a method reference names
    if (s.is_static && ((box_prim(owner).has_value() && s.name == "hashCode") || (owner == "java.util.Objects" && s.name == "hashCode")) && c.args.size() == 1)
        return lib("Hash", arguments());
    if (s.is_static && owner == "java.util.Objects" && s.name == "equals" && c.args.size() == 2) return lib("Equal", arguments());
    if (s.is_static && owner == "java.lang.Float" && s.name == "compare" && c.args.size() == 2) {
        runtime_.insert("JavaRt");
        return mk_.static_call("JavaRt", "CompareDouble", arguments(), e->type);
    }
    if (s.is_static && (owner == "java.lang.Integer" || owner == "java.lang.Long" || owner == "java.lang.Double") && s.name == "sum" && c.args.size() == 2) {
        std::vector<Node*> both = arguments();
        return ir::make(arena_, ir::Binary{.op = "+", .left = both[0], .right = both[1]}, e->type);
    }
    return nullptr;
}

Node* Pass::call(Node* e, bool statement) {
    auto& c = *ir::get<ir::Call>(e);
    const ir::SymP& s = c.sym;
    const auto plain = [&]() -> Node* {
        if (c.target != nullptr) c.target = expr(c.target);
        for (Node*& a : c.args) a = expr(a);
        return e;
    };
    if (s == nullptr) return plain();
    if (const std::string& o = s->owner.value_or(""); throwable_method(s->name) && o.starts_with("java.") && (o.ends_with("Exception") || o.ends_with("Error"))) {
        // a JDK exception's own class names what it has from Throwable (the bytecode's owner): Throwable's, as javac names it
        ir::SymP of = std::make_shared<ir::Sym>(*s);
        of->owner = "java.lang.Throwable";
        c.sym = of;
    }
    const std::string owner = c.sym->owner.value_or("");
    if (s->name == "clone" && c.args.empty() && c.target != nullptr && c.target->type && c.target->type->kind() == "array")   // a copy of an array: shallow, as Java's
        return mk_.cast(c.target->type, mk_.call(expr(c.target), "Clone", {}, ir::class_type("System.Object")));
    if (s->name == "containsKey" && c.args.size() == 1 && c.target != nullptr && c.target->type && c.args[0]->type) {   // a key of another type: not there
        const auto* held = std::get_if<ir::ClassType>(&c.target->type->body);
        if (held != nullptr && !held->args.empty() && ir::to_text(*held->args[0]) != ir::to_text(*c.args[0]->type) && class_named(owner) == nullptr) {
            runtime_.insert("JavaRt");
            return mk_.static_call("JavaRt", "ContainsKey", {expr(c.target), expr(c.args[0])}, ir::bool_type());
        }
    }
    if (c.target != nullptr && c.target->type && class_named(owner) == nullptr) {   // a null put into a collection of numbers
        static const std::unordered_set<std::string_view> stores = {"add", "addFirst", "addLast", "offer", "push", "put", "putIfAbsent", "replace", "set"};
        if (const auto* held = std::get_if<ir::ClassType>(&c.target->type->body); held != nullptr && stores.contains(s->name)) {
            const bool of_boxes = std::any_of(held->args.begin(), held->args.end(), [](const TypeP& a) { return is_box(a) && !is_null_box(a); });
            const bool given_null = std::any_of(c.args.begin(), c.args.end(), [](Node* a) { return null_lit(strip(a)); });
            if (of_boxes && given_null) throw Declined{"boxed-null", "a null held in a collection of " + held->args.back()->simple() + ": the translation keeps those values"};
        }
    }
    if (!s->is_static && c.target != nullptr && !ir::is<ir::TypeName>(c.target) && is_box(c.target->type)) {   // a method of a box
        if (s->name == "equals" && c.args.size() == 1) {   // (of another type of box, false)
            const TypeP object = ir::class_type("System.Object");
            return mk_.call(mk_.cast(object, expr(c.target)), "Equals", {mk_.cast(object, kept(c.args[0]))}, ir::bool_type());
        }
        if (s->name == "compareTo" && c.args.size() == 1) return jlib("Natural", {expr(c.target), expr(c.args[0])}, ir::i32_type());
        static const std::unordered_map<std::string_view, std::pair<ir::Prim, int>> values = {
            {"byteValue", {ir::Prim::I8, 1}}, {"shortValue", {ir::Prim::I16, 2}}, {"intValue", {ir::Prim::I32, 3}}, {"longValue", {ir::Prim::I64, 4}},
            {"floatValue", {ir::Prim::F32, 5}}, {"doubleValue", {ir::Prim::F64, 6}}};
        static const std::unordered_map<std::string_view, int> ranks = {{"java.lang.Byte", 1}, {"java.lang.Short", 2}, {"java.lang.Integer", 3},
                                                                        {"java.lang.Long", 4}, {"java.lang.Float", 5}, {"java.lang.Double", 6}};
        const auto wanted = values.find(s->name);
        const auto have = ranks.find(*qual(c.target->type));
        if (wanted != values.end() && have != ranks.end() && c.args.empty() && wanted->second.second >= have->second)   // (a widening: C#'s cast is Java's)
            return mk_.cast(ir::prim_type(wanted->second.first), expr(c.target));
    }
    if (Node* got = enum_call(e)) return got;
    if ((owner == "java.lang.Class" || owner == "java.lang.reflect.Constructor") && s->ret && s->ret->kind() == "typevar" && !statement) {
        const std::string* wanted = qual(e->type);   // (an object in C#: the type Java knows it to be)
        if (wanted != nullptr && *wanted != "java.lang.Object") {
            const TypeP to = e->type;
            auto copy = std::make_shared<ir::Sym>(*s);
            copy->ret = obj_type();
            c.sym = std::move(copy);
            e->type = obj_type();
            return mk_.cast(to, call(e, false));
        }
    }
    const ir::ClassDecl* own = class_named(owner);
    if (own != nullptr && c.target == nullptr && !s->is_static && outer_path(owner) != nullptr)   // a method of an enclosing instance, by its name alone
        c.target = ir::make(arena_, ir::This{}, ir::class_type(owner));
    if (own != nullptr && (own->kind == "enum" && own->qname && object_enum(*own->qname) == nullptr) && s->is_static && (s->name == "values" || s->name == "valueOf")) {
        const TypeP tn = ir::class_type(own->qname.value_or(""));
        auto* made = ir::get<ir::Call>(mk_.static_call("System.Enum", s->name == "values" ? "GetValues" : "Parse", {}, e->type));
        made->typeargs.push_back(tn);
        if (s->name == "valueOf") made->args.push_back(expr(c.args.at(0)));
        return ir::make(arena_, std::move(*made), e->type);
    }
    if (own != nullptr || owner.empty()) {   // a method of the program: its C# name
        if (auto n = member_name(*s)) c.sym = renamed(s, *n);
        if (c.target != nullptr) c.target = expr(c.target);
        for (std::size_t i = 0; i < c.args.size(); ++i) {
            const bool typed = i < s->params.size() && s->params[i] && s->params[i]->kind() != "typevar" && !(s->varargs && i + 1 >= s->params.size());
            c.args[i] = typed ? to(c.args[i], s->params[i]) : expr(c.args[i]);
        }
        return e;
    }
    if ((owner == "java.lang.Double" || owner == "java.lang.Float") && s->is_static && c.args.size() == 1) {   // a number's bits, with Java's one NaN
        if (s->name == "doubleToLongBits") return jlib("DoubleBits", {expr(c.args[0])}, e->type);
        if (s->name == "floatToIntBits") return jlib("FloatBits", {expr(c.args[0])}, e->type);
        if (s->name == "longBitsToDouble") return mk_.static_call("System.BitConverter", "Int64BitsToDouble", {expr(c.args[0])}, e->type);
        if (s->name == "intBitsToFloat") return mk_.static_call("System.BitConverter", "Int32BitsToSingle", {expr(c.args[0])}, e->type);
        if (s->name == "floatToRawIntBits") return mk_.static_call("System.BitConverter", "SingleToInt32Bits", {expr(c.args[0])}, e->type);
    }
    {   // what .NET's collections and numbers have no one call for
        const auto helper = [&](const std::string& name, const std::vector<Node*>& given) {
            std::vector<Node*> parts;
            for (Node* a : given) parts.push_back(expr(a));
            return jlib(name, std::move(parts), e->type);
        };
        const auto family = family_table().find(owner);
        const bool collection = family != family_table().end() || owner == "java.util.Collection";
        if (collection && c.target != nullptr && s->name == "removeAll" && c.args.size() == 1) return helper("RemoveAll", {c.target, c.args[0]});
        if (c.target != nullptr && s->name == "addAll" && c.args.size() == 1) {
            const std::string* on = qual(c.target->type);
            const auto kind = on != nullptr ? family_table().find(*on) : family_table().end();
            if (kind != family_table().end() && kind->second == "Set") return helper("AddAll", {c.target, c.args[0]});
        }
        if (owner == "java.util.TreeSet" && c.target != nullptr && c.args.empty() && s->name == "first") return helper("First", {c.target});
        if (owner == "java.util.TreeSet" && c.target != nullptr && c.args.empty() && s->name == "last") return helper("Last", {c.target});
        if (owner == "java.util.Arrays" && s->name == "fill" && c.args.size() == 4) return helper("FillRange", c.args);
        if (owner == "java.lang.Integer" && s->is_static && s->name == "toString" && c.args.size() == 2) return helper("ToRadix", c.args);
        if (owner == "java.lang.Float" && s->is_static && s->name == "parseFloat" && c.args.size() == 1) return helper("ParseFloat", c.args);
        if (owner == "java.lang.Throwable" && s->name == "toString" && c.args.empty() && c.target != nullptr) return helper("ThrowableText", {c.target});
        if (owner == "java.lang.Throwable" && c.target != nullptr && s->name == "getMessage" && c.args.empty()) return helper("Message", {c.target});
        if (owner == "java.lang.Throwable" && c.target != nullptr && s->name == "getSuppressed" && c.args.empty()) return helper("Suppressed", {c.target});
        if (owner == "java.lang.Throwable" && c.target != nullptr && s->name == "addSuppressed" && c.args.size() == 1) return helper("AddSuppressed", {c.target, c.args[0]});
        if (owner == "java.util.Arrays" && s->name == "sort" && c.args.size() == 2) {   // stable, as Java's is for objects
            const auto* array = c.args[0]->type ? std::get_if<ir::ArrayType>(&c.args[0]->type->body) : nullptr;
            if (array == nullptr) throw Declined{"library", "Arrays.sort of what is not an array"};
            const std::string* given = qual(c.args[1]->type);
            Node* order = expr(c.args[1]);
            if (given != nullptr && class_named(*given) != nullptr)   // (a Comparator class of the program: its compare)
                order = ir::make(arena_, ir::MethodRef{.target = order, .sym = mk_.method("compare", *given)}, ir::class_type("System.Comparison", {array->elem}));
            Node* by = ir::make(arena_, ir::New{.sym = ir::make_sym(ir::SymKind::Ctor, "Comparison"), .args = {order}}, ir::class_type("System.Comparison", {array->elem}));
            return jlib("SortWith", {expr(c.args[0]), by}, e->type);
        }
    }
    if (owner == "java.lang.Character" && s->name == "getType" && c.args.size() == 1 && c.args[0]->type && c.args[0]->type->kind() == "u16") {
        runtime_.insert("JavaCharTypes");
        return mk_.static_call("JavaCharTypes", "Of", {expr(c.args[0])}, e->type);
    }
    check_list_change(c);
    if (Node* got = library_call(e)) return got;
    const Row row = lookup(c);
    if (!row.mapping) {
        if (object_method(s->name, c.args.size()) && c.target != nullptr) {
            const std::string* tq = qual(c.target->type);
            if (tq == nullptr || class_named(*tq) != nullptr || !library_name(*tq)) {
                c.sym = renamed(s, std::string(*object_method(s->name, c.args.size())));
                return plain();
            }
        }
        if (library_name(owner)) throw Declined{"library", "the Java library call " + owner + "." + s->name + "/" + std::to_string(c.args.size()) + " has no C# mapping"};
        return plain();
    }
    const apimap::Mapping& m = *row.mapping;
    if (m.kind == apimap::Kind::Unsupported) throw Declined{"library", owner + "." + s->name + ": " + (m.note.empty() ? std::string("no faithful C# form") : m.note)};
    const bool has_stmt = row.raw != nullptr && row.raw->stmt && !row.raw->stmt->empty();
    if (row.raw != nullptr && row.raw->ordered.value_or(false) && c.target != nullptr) {
        const std::optional<std::string> held = concrete(c.target);
        if (!held || !ordered(*held)) throw Declined{"hash-order", "iterating a " + held.value_or("?") + ": Java visits it in hash order, .NET in another"};
    }
    const std::string tmpl = statement && has_stmt ? *row.raw->stmt : m.target;
    if (tmpl.empty()) {
        if (has_stmt) throw Declined{"library", owner + "." + s->name + " used for its value"};
        return plain();
    }
    const std::string raw_target = row.raw != nullptr ? row.raw->target : std::string();
    if (raw_target.find("JavaRt") != std::string::npos) runtime_.insert("JavaRt");
    return fill(tmpl, e, c);
}

// `Type::method`, and any reference into Java's library, as the lambda it stands for.
Node* Pass::method_ref(Node* e) {
    auto& x = *ir::get<ir::MethodRef>(e);
    const ir::SymP& s = x.sym;
    if (s == nullptr || x.mode == "new" || !s->owner) throw Declined{"method-ref", "a constructor reference"};
    const bool in_library = class_named(*s->owner) == nullptr;
    const bool unbound = ir::is<ir::TypeName>(x.target) && !s->is_static;
    if (!in_library && !unbound) {   // (a method of the program: C#'s method group)
        if (auto n = member_name(*s)) x.sym = renamed(s, *n);
        x.target = expr(x.target);
        return as_interface(e, e->type);
    }
    const std::string* interface_name = qual(e->type);
    const auto single = interface_name != nullptr ? functional_method(*interface_name) : std::nullopt;
    if (!single) throw Declined{"method-ref", "a method reference of a type with no C# delegate"};
    if (!s->is_static && !unbound) {   // `out::println`: Java evaluates the receiver once, when the reference is made
        const auto* held = ir::get<ir::Select>(x.target);
        if (held == nullptr || held->sym == nullptr || held->sym->owner != "java.lang.System") throw Declined{"method-ref", "a reference to a method of a library object"};
    }
    const std::size_t count = single->second;
    const std::size_t receivers = unbound ? 1 : 0;
    if (count < receivers) throw Declined{"method-ref", "a method reference with no receiver"};
    std::vector<Node*> params, names;
    for (std::size_t i = 0; i < count; ++i) {
        TypeP type = obj_type();
        if (unbound && i == 0) type = ir::class_type(*s->owner);
        else if (i >= receivers && i - receivers < s->params.size()) type = s->params[i - receivers];
        const ir::SymP sym = ir::make_sym(ir::SymKind::Param, "a" + std::to_string(i), std::nullopt, false, type);
        params.push_back(ir::make(arena_, ir::Param{.sym = sym, .type = type}));
        names.push_back(mk_.name(sym, type));
    }
    Node* target = unbound ? names[0] : s->is_static ? mk_.type_name(*s->owner) : x.target;
    std::vector<Node*> args(names.begin() + static_cast<std::ptrdiff_t>(receivers), names.end());
    Node* body = ir::make(arena_, ir::Call{.target = target, .sym = s, .args = std::move(args)}, s->ret);
    Node* lambda = ir::make(arena_, ir::Lambda{.params = std::move(params), .body = body}, e->type);
    return expr(lambda);
}

// A lambda of a JDK functional interface named raw (Predicate: the decompiler's bytecode, or a raw source) whose parameters are declared of a
// class: its delegate takes objects (Func<object, bool>), and C# converts a lambda to it only if the lambda takes objects too. Each such
// parameter is taken as an object and read as its class (`(Item)x`), which is what Java's bridge method does.
void Pass::raw_lambda_params(ir::Lambda& l, const TypeP& face) {
    const auto* c = face ? std::get_if<ir::ClassType>(&face->body) : nullptr;
    if (c == nullptr || !c->args.empty() || !function_table().contains(c->name)) return;
    std::map<std::string, TypeP> narrowed;
    for (Node* pn : l.params) {
        auto* p = ir::get<ir::Param>(pn);
        if (p == nullptr || !p->sym || !p->type || !std::holds_alternative<ir::ClassType>(p->type->body)) continue;
        if (std::get<ir::ClassType>(p->type->body).name == "java.lang.Object") continue;
        narrowed[p->sym->name] = p->type;
        p->type = ir::class_type("java.lang.Object");
        p->sym = ir::make_sym(p->sym->kind, p->sym->name, p->sym->owner, p->sym->is_static, p->type);
    }
    if (narrowed.empty()) return;
    std::function<void(Node*&, const std::map<std::string, TypeP>&)> read_as = [&](Node*& n, const std::map<std::string, TypeP>& names) {
        if (n == nullptr || names.empty() || ir::is<ir::ClassDecl>(n)) return;
        if (const auto* inner = ir::get<ir::Lambda>(n)) {   // an inner lambda's parameters hide the names they take
            std::map<std::string, TypeP> left = names;
            for (Node* pn : inner->params)
                if (const auto* p = ir::get<ir::Param>(pn); p != nullptr && p->sym) left.erase(p->sym->name);
            ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { read_as(child, left); }); });
            return;
        }
        if (const auto* name = ir::get<ir::Name>(n); name != nullptr && name->sym && name->sym->kind == ir::SymKind::Param) {
            if (const auto it = names.find(name->sym->name); it != names.end()) {
                Node* taken = ir::make(arena_, ir::Name{.sym = ir::make_sym(ir::SymKind::Param, name->sym->name, name->sym->owner, false, ir::class_type("java.lang.Object"))},
                                       ir::class_type("java.lang.Object"));
                n = ir::make(arena_, ir::Cast{.x = taken}, it->second);
                return;
            }
        }
        ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { read_as(child, names); }); });
    };
    read_as(l.body, narrowed);
}

void Pass::check_lambda(Node* e) {
    const std::string* q = qual(e->type);
    if (q == nullptr) return;
    if (class_named(*q) != nullptr) {
        if (lambda_interfaces_.contains(*q)) return;
        throw Declined{"lambda", "a lambda of an interface of the program with no single method a delegate can stand for"};
    }
    if (!function_table().contains(*q) && *q != "java.lang.Runnable") throw Declined{"lambda", "a lambda of the interface " + *q + " (no C# delegate for it)"};
}

Node* Pass::expr(Node* e) {
    if (e == nullptr) return e;
    Node* x = strip(e);
    if (null_reads_.contains(x) && !read_as_is_.contains(x)) {   // Java reads the number: a null throws
        read_as_is_.insert(x);
        Node* inner = expr(e);
        read_as_is_.erase(x);
        runtime_.insert("JavaCollections");
        return jlib("Unbox", {inner}, plain_box(x->type));
    }
    if (Node* changed = update(x)) return changed;
    if (const auto held = capture_names_.find(x); held != capture_names_.end()) {   // a local of the methods around: the class's copy
        if (held->second.ends_with("_arg")) return mk_.name(ir::make_sym(ir::SymKind::Param, held->second, std::nullopt, false, x->type), x->type);
        const std::string owner = cls_ != nullptr ? cls_->qname.value_or("") : std::string();
        return mk_.field(ir::make(arena_, ir::This{}, ir::class_type(owner)), held->second, x->type);
    }
    if (ir::is<ir::This>(x)) return this_node(x);
    if (ir::is<ir::Call>(x)) return call(x, false);
    if (ir::is<ir::Select>(x)) return select(x);
    if (ir::is<ir::New>(x)) {
        if (const Node* body = ir::get<ir::New>(x)->body; body != nullptr) {
            if (const auto found = hoist_of_.find(body); found != hoist_of_.end()) return new_inner(x, *found->second);
            const auto why = refused_.find(body);
            throw Declined{"anonymous-class", why != refused_.end() ? why->second : std::string("an anonymous class")};
        }
        if (const std::string* q = qual(x->type)) {
            if (const ir::ClassDecl* own = class_named(*q); own != nullptr && (needs_outer(*own) || has_captures(*own))) return new_inner(x, *own);
        }
        return new_object(x);
    }
    if (auto* is = ir::get<ir::InstanceOf>(x)) {
        const auto* tested = is->test ? std::get_if<ir::ClassType>(&is->test->body) : nullptr;
        const ir::ClassDecl* own = tested != nullptr && tested->args.empty() ? class_named(tested->name) : nullptr;
        if (own != nullptr && !own->typeparams.empty()) {   // `o instanceof Box` of a generic class: a Box of any arguments (C#'s `is` names one)
            if (is->binding != nullptr) throw Declined{"instanceof", "a pattern of the raw type " + tested->name};
            Node* closed = ir::make(arena_, ir::ClassLit{.of = is->test}, ir::class_type("System.Type"));   // (its definition is what is compared)
            return jlib("isRaw", {expr(is->x), closed}, x->type);
        }
    }
    if (ir::is<ir::Binary>(x)) return binary(x);
    if (ir::is<ir::Concat>(x)) return concat(x);
    if (ir::is<ir::MethodRef>(x)) return method_ref(x);
    if (auto* l = ir::get<ir::Lambda>(x)) {
        check_lambda(x);
        raw_lambda_params(*l, x->type);
        const TypeP saved_ret = std::exchange(ret_, TypeP{});
        if (ir::is<ir::Block>(l->body)) {
            auto saved = labels_;
            l->body = stmt_node(l->body);
            labels_ = std::move(saved);
        } else {
            l->body = expr(l->body);
        }
        ret_ = saved_ret;
        return as_interface(x, x->type);
    }
    if (auto* c = ir::get<ir::Cond>(x)) {
        c->cond = expr(c->cond);
        c->then = to(c->then, x->type);
        c->orelse = to(c->orelse, x->type);
        return x;
    }
    if (auto* a = ir::get<ir::NewArray>(x)) {
        for (Node*& d : a->dims) {
            d = expr(d);
            if (catches_negative_size_ && !ir::is<ir::Lit>(strip(d))) d = jlib("ArraySize", {d}, ir::i32_type());   // (the program reads the message: Java's is the size)
        }
        if (a->dims.size() > 1 && a->init.empty()) {   // Java's arrays of arrays, each its own: C# has no one expression for them
            auto* made = ir::get<ir::Call>(jlib("Jagged", a->dims, x->type));
            made->typeargs.push_back(x->type);
            return ir::make(arena_, std::move(*made), x->type);
        }
        const auto* whole = x->type ? std::get_if<ir::ArrayType>(&x->type->body) : nullptr;   // (the array's own type says what its items hold)
        for (Node*& item : a->init) item = to(item, whole != nullptr ? whole->elem : a->elem);
        return x;
    }
    if (ir::is<ir::SwitchExpr>(x)) {
        auto& sw = *ir::get<ir::SwitchExpr>(x);
        sw.expr = enum_scrutinee(sw.expr, sw.cases);
        const TypeP saved = std::exchange(yield_type_, x->type);
        for (Node* cn : sw.cases) {
            auto* c = ir::get<ir::Case>(cn);
            for (Node*& l : c->labels) {
                if (!ir::is<ir::Select>(strip(l)) && !ir::is<ir::Lit>(strip(l))) l = expr(l);
            }
            if (c->body.size() == 1 && ir::is<ir::Block>(c->body[0])) {
                // C#'s arms are expressions: a block is a function called on the spot, its `yield` that function's return:
                // `((Func<T>)(() => { ...; return v; }))()`
                const TypeP saved_ret = std::exchange(ret_, TypeP{});
                auto saved_labels = labels_;
                Node* body = stmt_node(c->body[0]);
                labels_ = std::move(saved_labels);
                ret_ = saved_ret;
                const std::function<void(Node*&)> returns = [&](Node*& n) {
                    if (n == nullptr || ir::is<ir::SwitchExpr>(n) || ir::is<ir::Lambda>(n) || ir::is<ir::ClassDecl>(n)) return;
                    if (const auto* y = ir::get<ir::Yield>(n)) {
                        n = ir::make(arena_, ir::Return{.expr = y->expr});
                        return;
                    }
                    ir::visit(*n, [&](auto& k) { k.each_child([&](Node*& child) { returns(child); }); });
                };
                returns(body);
                const TypeP fn = ir::class_type("System.Func", {x->type});
                Node* lambda = ir::make(arena_, ir::Lambda{.body = body}, fn);
                auto invoke = ir::make_sym(ir::SymKind::Method, "Invoke");
                invoke->flags.push_back("delegate");
                Node* run = ir::make(arena_, ir::Call{.target = mk_.cast(fn, lambda), .sym = invoke}, x->type);
                c->body = {ir::make(arena_, ir::Yield{.expr = run})};
                continue;
            }
            stmts(c->body);
        }
        yield_type_ = saved;
        return x;
    }
    if (auto* w = ir::get<ir::Assign>(x)) {
        const TypeP place = w->target->type;
        w->target = expr(w->target);
        w->value = w->op ? expr(w->value) : to(w->value, place);
        // C# has no implicit conversion of an int constant to char, which `ch += 2` needs: written out as `ch = (char)(ch + 2)` (the place is read twice: only a plain
        // name or field is rewritten)
        if (w->op && place && place->kind() == "u16" && !(*w->op == "<<" || *w->op == ">>" || *w->op == ">>>")) {
            Node* target = strip(w->target);
            const auto* field = ir::get<ir::Select>(target);
            if (ir::is<ir::Name>(target) || (field != nullptr && (field->obj == nullptr || ir::is<ir::This>(strip(field->obj)) || ir::is<ir::TypeName>(strip(field->obj))))) {
                Node* sum = ir::make(arena_, ir::Binary{.op = *w->op, .left = ir::clone(arena_, w->target), .right = w->value}, ir::i32_type());
                w->value = mk_.cast(place, sum);
                w->op.reset();
                return x;
            }
        }
        // `x /= y` and `x %= y` of an int or a long through the same helper (the place is read twice: only a plain name or field is rewritten)
        if (w->op && (*w->op == "/" || *w->op == "%") && place && (place->kind() == "i32" || place->kind() == "i64") && !division_is_safe(w->value)) {
            Node* target = strip(w->target);
            const auto* field = ir::get<ir::Select>(target);
            if (ir::is<ir::Name>(target) || (field != nullptr && (field->obj == nullptr || ir::is<ir::This>(strip(field->obj)) || ir::is<ir::TypeName>(strip(field->obj))))) {
                Node* read = ir::clone(arena_, w->target);
                const std::string helper = *w->op == "/" ? "Div" : "Rem";
                w->value = jlib(helper, {read, w->value}, place);
                w->op.reset();
            }
        }
        return x;
    }
    ir::visit(*x, [&](auto& k) { k.each_child([&](Node*& child) { child = expr(child); }); });
    return x;
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
