// translate/rules/java_csharp_expressions.cpp -- the Java to C# rule set, expressions: operators, strings, selections and object creation, and the filling of a library template.
#include "translate/rules/java_csharp_pass.hpp"
#include "translate/rules/java_csharp_template.hpp"

namespace cb::translate::rules::java_csharp {

namespace jcs {

// ---- expressions --------------------------------------------------------------------------------------------------------------

Node* Pass::jlib(const std::string& name, std::vector<Node*> args, const TypeP& type) {
    runtime_.insert("JavaRt");
    runtime_.insert("JavaCollections");
    return mk_.static_call("JLib", name, std::move(args), type);
}

void Pass::record(const ir::SymP& sym, Node* init) {
    Node* x = init != nullptr ? strip(init) : nullptr;
    const std::string* q = x != nullptr && ir::is<ir::New>(x) ? qual(x->type) : nullptr;
    if (sym != nullptr && q != nullptr) concrete_[{sym->owner.value_or(""), sym->name}] = *q;
    if (sym != nullptr && x != nullptr) {
        const std::string_view limit = list_limit(x);
        if (limit == "fixed") concrete_[{sym->owner.value_or(""), sym->name}] = "java.util.Arrays.asList";
        if (limit == "immutable") concrete_[{sym->owner.value_or(""), sym->name}] = "java.util.stream.Stream.toList";
    }
}

std::optional<std::string> Pass::concrete(Node* e) const {
    Node* x = strip(e);
    const ir::SymP* sym = nullptr;
    if (const auto* n = ir::get<ir::Name>(x)) sym = &n->sym;
    else if (const auto* s = ir::get<ir::Select>(x)) sym = &s->sym;
    if (sym != nullptr && *sym != nullptr) {
        const auto it = concrete_.find({(*sym)->owner.value_or(""), (*sym)->name});
        if (it != concrete_.end()) return it->second;
    }
    if (const std::string* q = qual(x->type)) return *q;
    return std::nullopt;
}

std::string_view Pass::list_limit(Node* e) const {
    if (e == nullptr) return {};
    Node* x = strip(e);
    if (const auto* made = ir::get<ir::Call>(x); made != nullptr && made->sym != nullptr) {
        if (made->sym->owner == "java.util.Arrays" && made->sym->name == "asList") return "fixed";
        if (made->sym->owner == "java.util.List" && made->sym->name == "of") return "immutable";
    }
    const std::optional<std::string> held = concrete(x);
    if (held == "java.util.Arrays.asList") return "fixed";
    if (held == "java.util.stream.Stream.toList") return "immutable";
    return {};
}

void Pass::check_list_change(const ir::Call& call) const {
    const ir::Sym& s = *call.sym;
    const bool utility = s.owner == "java.util.Collections" && (s.name == "sort" || s.name == "reverse" || s.name == "shuffle");
    Node* list = utility ? (call.args.empty() ? nullptr : call.args[0]) : call.target;
    const std::string_view limit = list_limit(list);
    if (limit.empty()) return;
    const bool resizes = !utility && (s.name == "add" || s.name == "addAll" || s.name == "remove" || s.name == "removeAll" || s.name == "removeIf" ||
                                      s.name == "retainAll" || s.name == "clear");
    const bool writes = utility || s.name == "set" || s.name == "sort" || s.name == "replaceAll";
    if (limit == "fixed" && writes && list_over_array_)
        throw Declined{"fixed-list", "changing a list made over an array (" + s.name + " on Arrays.asList): Java writes through to the array, a C# copy would not"};
    if (resizes || (limit == "immutable" && writes))
        throw Declined{"fixed-list", "changing a list Java refuses to change (" + s.name + " on " + (limit == "fixed" ? "Arrays.asList" : "an immutable list") +
                                         "): Java throws, a C# List would not"};
}

Pass::Row Pass::lookup(const ir::Call& call) const {
    const ir::Sym& s = *call.sym;
    const std::string owner = s.owner.value_or("");
    const auto fam = family_table().find(owner);
    const std::string family = fam != family_table().end() ? fam->second : std::string();
    if (family.empty()) return {};
    std::vector<std::string> keys;
    if (!s.params.empty()) keys.push_back(family + "." + s.name + "(" + param_key(s.params[0]) + ")");
    keys.push_back(family + "." + s.name + "/" + std::to_string(call.args.size()));
    keys.push_back(family + "." + s.name);
    for (const std::string& k : keys) {
        std::optional<apimap::Mapping> m = registry_.resolve(k, "java", "csharp");
        if (!m || m->name != k) continue;
        const apimap::SymbolRecord* rec = registry_.record("java", k);
        const apimap::TargetMap* raw = rec != nullptr ? rec->maps.find("csharp") : nullptr;
        return {std::move(m), raw};
    }
    return {};
}

// A template filled with the call's target and arguments: `{t}` the target (`this` for none), `{out}` Console or Console.Error, `{*}`
// every argument, `{sN}` an argument as Java turns it into text, `{N}` / `{Np}` an argument.
Node* Pass::fill(const std::string& tmpl, Node* call_node, const ir::Call& call) {
    const auto all_digits = [](std::string_view s) { return !s.empty() && std::all_of(s.begin(), s.end(), [](char ch) { return ch >= '0' && ch <= '9'; }); };
    const HoleFn hole = [&](const std::string& key) -> std::vector<Node*> {
        if (key == "t") return {call.target != nullptr ? expr(call.target) : ir::make(arena_, ir::This{}, cls_ != nullptr ? ir::class_type(cls_->qname.value_or("")) : TypeP{})};
        if (key == "out") {
            const auto* sel = ir::get<ir::Select>(call.target);
            const bool err = sel != nullptr && sel->sym != nullptr && sel->sym->name == "err";
            return {err ? mk_.field(mk_.type_name("System.Console"), "Error", ir::class_type("System.IO.TextWriter"), true) : mk_.type_name("System.Console")};
        }
        if (key == "*") {
            std::vector<Node*> out;
            for (Node* a : call.args) out.push_back(expr(a));
            return out;
        }
        if (key.size() > 1 && key[0] == 's' && all_digits(key.substr(1))) return {string_of(call.args.at(std::stoul(key.substr(1))))};
        if (key.size() > 1 && key.back() == 'p' && all_digits(key.substr(0, key.size() - 1))) return {expr(call.args.at(std::stoul(key.substr(0, key.size() - 1))))};
        if (all_digits(key)) return {expr(call.args.at(std::stoul(key)))};
        throw Declined{"library", "the template hole {" + key + "}"};
    };
    TemplateReader reader(mk_, tmpl, hole, call_node->type);
    Node* out = reader.read();
    if (tmpl.find("JavaRt") != std::string::npos) runtime_.insert("JavaRt");
    return out;
}

// `a` as Java turns it into text (String.valueOf).
Node* Pass::string_of(Node* a) {
    const TypeP t = a->type;
    Node* e = strip(a);
    if (may_be_null(e)) {   // Java writes a null box as "null"
        runtime_.insert("JavaRt");
        return mk_.static_call("JavaRt", "Str", {mk_.cast(ir::class_type("java.lang.Object"), kept(a))}, ir::class_type("System.String"));
    }
    if (string_lit(e)) return expr(a);
    if (integral(t) || ir::is<ir::Concat>(e)) return expr(a);
    if (const auto* arr = t ? std::get_if<ir::ArrayType>(&t->body) : nullptr; arr != nullptr && arr->elem && arr->elem->kind() == "u16") {
        return ir::make(arena_, ir::New{.sym = ir::make_sym(ir::SymKind::Ctor, "string"), .args = {expr(a)}}, ir::class_type("System.String"));
    }
    if (is_java_string(t)) {   // a string that is never null: a literal, a concatenation, a library call that gives text
        if (const auto* c = ir::get<ir::Call>(e); c != nullptr && c->sym != nullptr && c->sym->owner) {
            static const std::unordered_set<std::string_view> owners = {"java.lang.String", "java.lang.StringBuilder", "java.lang.Integer", "java.lang.Long",
                                                                         "java.lang.Double", "java.lang.Float"};
            static const std::unordered_set<std::string_view> names = {"toString", "substring", "trim", "toUpperCase", "toLowerCase", "replace",
                                                                        "valueOf", "concat", "repeat", "join", "strip", "intern"};
            if (owners.contains(*c->sym->owner) && names.contains(c->sym->name)) return expr(a);
        }
    }
    runtime_.insert("JavaRt");
    return mk_.static_call("JavaRt", "Str", {expr(a)}, ir::class_type("System.String"));
}

Node* Pass::concat(Node* e) {
    auto& x = *ir::get<ir::Concat>(e);
    for (Node*& part : x.parts) {
        const TypeP t = part->type;
        Node* p = strip(part);
        const bool as_is = !may_be_null(p) && (string_lit(p) || integral(t));
        part = as_is ? expr(part) : string_of(part);
    }
    return e;
}

// A divisor that C#'s division cannot overflow on: an integer constant other than -1.
bool division_is_safe(Node* divisor) {
    const auto* lit = ir::get<ir::Lit>(strip(divisor));
    if (lit == nullptr) return false;
    if (const auto* v = std::get_if<std::int64_t>(&lit->value)) return *v != -1;
    return std::holds_alternative<std::uint64_t>(lit->value);
}

Node* Pass::binary(Node* e) {
    auto& b = *ir::get<ir::Binary>(e);
    if (b.op == "==" || b.op == "!=") {
        Node* l = strip(b.left);
        Node* r = strip(b.right);
        if ((null_lit(r) && may_be_null(l)) || (null_lit(l) && may_be_null(r))) {
            b.left = kept(b.left);
            b.right = kept(b.right);
            return e;
        }
        if (is_box(l->type) && is_box(r->type)) {   // two boxes: Java compares the references
            runtime_.insert("JavaCollections");
            const TypeP plain = ir::prim_type(*box_prim(*qual(l->type)));
            auto* same = ir::get<ir::Call>(jlib("SameBox", {kept(b.left), kept(b.right)}, ir::bool_type()));
            same->typeargs.push_back(plain);
            Node* made = ir::make(arena_, std::move(*same), ir::bool_type());
            if (b.op == "!=") return ir::make(arena_, ir::Unary{.op = "!", .x = made}, ir::bool_type());
            return made;
        }
        if (is_java_string(b.left->type) && is_java_string(b.right->type) && !null_lit(l) && !null_lit(r)) {   // Java compares the references
            const TypeP object = ir::class_type("System.Object");
            b.left = mk_.cast(object, expr(b.left));
            b.right = mk_.cast(object, expr(b.right));
            return e;
        }
    }
    b.left = expr(b.left);
    b.right = expr(b.right);
    // Java's `/` and `%` of int and long wrap where C#'s throw: MIN_VALUE / -1 is MIN_VALUE and MIN_VALUE % -1 is 0. A divisor that is a constant other than -1
    // cannot do it; any other goes through the runtime's helper.
    if ((b.op == "/" || b.op == "%") && e->type && (e->type->kind() == "i32" || e->type->kind() == "i64") && !division_is_safe(b.right))
        return jlib(b.op == "/" ? "Div" : "Rem", {b.left, b.right}, e->type);
    return e;
}

Node* Pass::select(Node* e) {
    auto& sel = *ir::get<ir::Select>(e);
    const ir::SymP& s = sel.sym;
    if (s == nullptr || s->kind != ir::SymKind::Field) {
        sel.obj = expr(sel.obj);
        return e;
    }
    const std::string owner = s->owner.value_or("");
    const auto keyword_member = [&](const TypeP& kw, const std::string& name) { return mk_.field(mk_.type_name(kw), name, e->type, true); };
    if (owner == "java.lang.Float" || owner == "java.lang.Double") {
        const TypeP word = ir::prim_type(owner == "java.lang.Float" ? ir::Prim::F32 : ir::Prim::F64);
        if (s->name == "POSITIVE_INFINITY") return keyword_member(word, "PositiveInfinity");
        if (s->name == "NEGATIVE_INFINITY") return keyword_member(word, "NegativeInfinity");
        if (s->name == "NaN") return keyword_member(word, "NaN");
        if (s->name == "MAX_VALUE") return keyword_member(word, "MaxValue");
        if (s->name == "MIN_VALUE") return keyword_member(word, "Epsilon");   // (Java's smallest positive value)
    }
    static const std::map<std::pair<std::string_view, std::string_view>, std::pair<ir::Prim, std::string_view>> limits = {
        {{"java.lang.Integer", "MAX_VALUE"}, {ir::Prim::I32, "MaxValue"}}, {{"java.lang.Integer", "MIN_VALUE"}, {ir::Prim::I32, "MinValue"}},
        {{"java.lang.Long", "MAX_VALUE"}, {ir::Prim::I64, "MaxValue"}}, {{"java.lang.Long", "MIN_VALUE"}, {ir::Prim::I64, "MinValue"}},
        {{"java.lang.Short", "MAX_VALUE"}, {ir::Prim::I16, "MaxValue"}}, {{"java.lang.Short", "MIN_VALUE"}, {ir::Prim::I16, "MinValue"}},
        {{"java.lang.Byte", "MAX_VALUE"}, {ir::Prim::I8, "MaxValue"}}, {{"java.lang.Byte", "MIN_VALUE"}, {ir::Prim::I8, "MinValue"}},
        {{"java.lang.Character", "MAX_VALUE"}, {ir::Prim::U16, "MaxValue"}}, {{"java.lang.Character", "MIN_VALUE"}, {ir::Prim::U16, "MinValue"}}};
    if (const auto it = limits.find({owner, s->name}); it != limits.end()) {
        const TypeP word = it->second.first == ir::Prim::U16 ? char_type() : ir::prim_type(it->second.first);
        return keyword_member(word, std::string(it->second.second));
    }
    if (owner == "java.lang.Character") {   // Java's Unicode categories, by Java's own numbers (.NET numbers them differently)
        static const std::unordered_map<std::string_view, int> categories = {
            {"UNASSIGNED", 0}, {"UPPERCASE_LETTER", 1}, {"LOWERCASE_LETTER", 2}, {"TITLECASE_LETTER", 3}, {"MODIFIER_LETTER", 4}, {"OTHER_LETTER", 5},
            {"NON_SPACING_MARK", 6}, {"ENCLOSING_MARK", 7}, {"COMBINING_SPACING_MARK", 8}, {"DECIMAL_DIGIT_NUMBER", 9}, {"LETTER_NUMBER", 10},
            {"OTHER_NUMBER", 11}, {"SPACE_SEPARATOR", 12}, {"LINE_SEPARATOR", 13}, {"PARAGRAPH_SEPARATOR", 14}, {"CONTROL", 15}, {"FORMAT", 16},
            {"PRIVATE_USE", 18}, {"SURROGATE", 19}, {"DASH_PUNCTUATION", 20}, {"START_PUNCTUATION", 21}, {"END_PUNCTUATION", 22},
            {"CONNECTOR_PUNCTUATION", 23}, {"OTHER_PUNCTUATION", 24}, {"MATH_SYMBOL", 25}, {"CURRENCY_SYMBOL", 26}, {"MODIFIER_SYMBOL", 27},
            {"OTHER_SYMBOL", 28}, {"INITIAL_QUOTE_PUNCTUATION", 29}, {"FINAL_QUOTE_PUNCTUATION", 30}};
        if (const auto category = categories.find(s->name); category != categories.end())
            return mk_.cast(ir::prim_type(ir::Prim::I8), ir::make(arena_, ir::Lit{.value = std::int64_t{category->second}}, ir::i32_type()));
    }
    if (owner == "java.lang.Math" && (s->name == "PI" || s->name == "E")) return mk_.field(mk_.type_name("System.Math"), s->name, e->type, true);
    if (owner == "java.lang.System" && (s->name == "out" || s->name == "err"))
        return mk_.field(mk_.type_name("System.Console"), s->name == "out" ? "Out" : "Error", ir::class_type("System.IO.TextWriter"), true);
    if (class_named(owner) == nullptr && library_name(owner)) throw Declined{"library", "the Java library field " + owner + "." + s->name + " has no C# mapping"};
    if (auto n = member_name(*s)) sel.sym = renamed(s, *n);
    sel.obj = expr(sel.obj);
    return e;
}

Node* Pass::new_object(Node* e) {
    auto& made = *ir::get<ir::New>(e);
    const TypeP& t = e->type;
    const std::string* q = qual(t);
    const auto args = [&] {
        std::vector<Node*> out;
        for (Node* a : made.args) out.push_back(expr(a));
        return out;
    };
    if (q == nullptr || class_named(*q) != nullptr) {
        for (std::size_t i = 0; i < made.args.size(); ++i) {
            const bool typed = made.sym != nullptr && i < made.sym->params.size() && made.sym->params[i] && made.sym->params[i]->kind() != "typevar" &&
                               !(made.sym->varargs && i + 1 >= made.sym->params.size());
            made.args[i] = typed ? to(made.args[i], made.sym->params[i]) : expr(made.args[i]);
        }
        return e;
    }
    const auto make_new = [&](const TypeP& type, std::vector<Node*> given) { return ir::make(arena_, ir::New{.sym = made.sym, .args = std::move(given)}, type); };
    if (*q == "java.util.TreeMap" || *q == "java.util.TreeSet") {   // ordered as Java orders its keys, not by the culture's rules for text
        const auto* c = std::get_if<ir::ClassType>(&t->body);
        const TypeP key = c != nullptr && !c->args.empty() ? c->args[0] : obj_type();
        const auto order = [&] {
            auto* call = ir::get<ir::Call>(jlib("Order", {}, TypeP{}));
            call->typeargs.push_back(key);
            return ir::make(arena_, std::move(*call), TypeP{});
        };
        if (made.args.empty()) return make_new(t, {order()});
        if (made.args.size() == 1) {
            const std::string* given = qual(made.args[0]->type);
            if (given != nullptr && *given == "java.util.Comparator") {
                auto* create = ir::get<ir::Call>(mk_.static_call("System.Collections.Generic.Comparer", "Create", {expr(made.args[0])}, TypeP{}));
                auto* by = ir::get<ir::TypeName>(create->target);
                (void)by;
                create->target = mk_.type_name(ir::class_type("System.Collections.Generic.Comparer", {key}));
                return make_new(t, {ir::make(arena_, std::move(*create), TypeP{})});
            }
            std::vector<Node*> given_args = args();
            given_args.push_back(order());
            return make_new(t, std::move(given_args));
        }
        throw Declined{"library", "new " + *q + " with these arguments"};
    }
    if (*q == "java.util.LinkedHashMap" && made.args.size() == 3) throw Declined{"library", "a LinkedHashMap in access order"};
    if (generic_table().contains(*q)) {
        made.args = args();
        return e;
    }
    if (*q == "java.lang.String") {
        if (made.args.empty()) return make_new(t, {ir::make(arena_, ir::NewArray{.elem = char_type(), .dims = {mk_.number(0)}}, ir::array_of(char_type()))});
        const auto* array = made.args[0]->type ? std::get_if<ir::ArrayType>(&made.args[0]->type->body) : nullptr;
        if (array != nullptr && array->elem && array->elem->kind() == "u16" && (made.args.size() == 1 || made.args.size() == 3)) {
            made.args = args();
            return e;
        }
        if (made.args.size() == 1 && is_java_string(made.args[0]->type)) return make_new(t, {mk_.call(expr(made.args[0]), "ToCharArray", {}, ir::array_of(char_type()))});
        throw Declined{"library", "new java.lang.String with these arguments"};
    }
    if (*q == "java.lang.StringBuilder" || *q == "java.lang.StringBuffer") {
        if (!made.args.empty() && is_java_string(made.args[0]->type)) return make_new(t, {string_of(made.args[0])});
        made.args = args();
        return e;
    }
    if (*q == "java.util.Random") {
        runtime_.insert("JavaRt");
        made.args = args();
        return e;
    }
    const auto mapped = class_table().find(*q);
    if (mapped != class_table().end() && mapped->second.ends_with("Exception")) {
        if (made.args.size() == 1 && !is_java_string(made.args[0]->type)) {   // made from a cause: its message is the cause's text
            Node* cause = expr(made.args[0]);
            return make_new(t, {jlib("CauseText", {cause}, ir::class_type("System.String")), ir::clone(arena_, cause)});
        }
        if (made.args.size() > 2) throw Declined{"exception", "an exception made with more than a message and a cause"};
        made.args = args();
        return e;
    }
    if (*q == "java.lang.Object") return e;
    if (is_box(t) && made.args.size() == 1 && !is_java_string(made.args[0]->type)) return mk_.cast(t, expr(made.args[0]));
    throw Declined{"library", "new " + *q + ": no C# mapping"};
}


}  // namespace jcs

}  // namespace cb::translate::rules::java_csharp
