// translate/rules/csharp_java.cpp -- the rule set csharp of the Java-shaped back ends (see the header).
//
// One Pass per call. It clones the C# units and rewrites each in place: a member that cannot be restated is recorded with its reason and the walk goes on,
// so one call reports everything the program holds that Java cannot carry. Library members are restated through small tables keyed by the C# owner, name and
// argument count; a call whose target is a library class is handled before its children are, because the TypeName of System.Console has no Java type.
#include "translate/rules/csharp_java.hpp"

#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "core/text.hpp"

namespace cb::translate::rules::csharp_java {

namespace {

using ir::Node;
using ir::SymP;
using ir::TypeP;

// A construct that cannot be restated: thrown inside a member, caught and recorded by the member's loop.
struct Declined {
    std::string why;
};

[[noreturn]] void decline(std::string why) { throw Declined{std::move(why)}; }

bool has(const std::vector<std::string>& v, std::string_view x) { return std::find(v.begin(), v.end(), x) != v.end(); }

const std::string* class_of(const TypeP& t) {
    const auto* c = t ? std::get_if<ir::ClassType>(&t->body) : nullptr;
    return c != nullptr ? &c->name : nullptr;
}

TypeP char_type() {
    static const TypeP t = ir::prim_type(ir::Prim::U16, std::nullopt, ir::CharEncoding::Utf16);
    return t;
}

TypeP string_type() {
    static const TypeP t = ir::class_type("java.lang.String");
    return t;
}

bool is_string_type(const TypeP& t) {
    const std::string* q = class_of(t);
    return q != nullptr && (*q == "java.lang.String" || *q == "System.String");
}

bool null_lit(const Node* e) {
    const auto* l = ir::get<ir::Lit>(e);
    return l != nullptr && std::holds_alternative<std::monostate>(l->value);
}

Node* strip(Node* e) {
    while (const auto* p = ir::get<ir::Paren>(e)) e = p->x;
    return e;
}

// A node whose evaluation twice is the same as once (so a rewrite may write it twice).
bool pure(Node* e) {
    e = strip(e);
    if (ir::is<ir::Lit>(e) || ir::is<ir::Name>(e) || ir::is<ir::This>(e) || ir::is<ir::TypeName>(e)) return true;
    if (const auto* s = ir::get<ir::Select>(e)) return s->obj == nullptr || pure(s->obj);
    // a read of the library's: List.get, String.charAt and length of what is itself pure
    if (const auto* c = ir::get<ir::Call>(e); c != nullptr && c->sym && c->sym->owner && (*c->sym->owner == "java.util.List" || *c->sym->owner == "java.lang.String") &&
                                              (c->sym->name == "get" || c->sym->name == "size" || c->sym->name == "charAt" || c->sym->name == "length")) {
        if (c->target != nullptr && !pure(c->target)) return false;
        for (Node* a : c->args)
            if (!pure(a)) return false;
        return true;
    }
    return false;
}

// ---- the tables ----------------------------------------------------------------------------------------------------------------------------

const std::unordered_map<std::string_view, std::string_view>& class_table() {
    static const std::unordered_map<std::string_view, std::string_view> m = {
        {"System.String", "java.lang.String"},
        {"System.Object", "java.lang.Object"},
        {"System.Text.StringBuilder", "java.lang.StringBuilder"},
        {"System.Collections.Generic.List", "java.util.List"},
        {"System.Collections.Generic.IList", "java.util.List"},
        {"System.Collections.Generic.ICollection", "java.util.Collection"},
        {"System.Collections.Generic.IEnumerable", "java.lang.Iterable"},
        {"System.Exception", "java.lang.RuntimeException"},
        {"System.SystemException", "java.lang.RuntimeException"},
        {"System.ArgumentException", "java.lang.IllegalArgumentException"},
        {"System.InvalidOperationException", "java.lang.IllegalStateException"},
        {"System.NotSupportedException", "java.lang.UnsupportedOperationException"},
        {"System.NotImplementedException", "java.lang.UnsupportedOperationException"},
        {"System.ArithmeticException", "java.lang.ArithmeticException"},
        {"System.DivideByZeroException", "java.lang.ArithmeticException"},
        {"System.NullReferenceException", "java.lang.NullPointerException"},
        {"System.ArgumentNullException", "java.lang.NullPointerException"},
        {"System.IndexOutOfRangeException", "java.lang.ArrayIndexOutOfBoundsException"},
        {"System.FormatException", "java.lang.NumberFormatException"},
        {"System.InvalidCastException", "java.lang.ClassCastException"}};
    return m;
}

// the exceptions of the table: Message is the runtime's own text
bool library_exception(std::string_view java_name) {
    return java_name.ends_with("Exception") && java_name.starts_with("java.lang.");
}

std::string_view box_name(ir::Prim p) {
    switch (p) {
        case ir::Prim::Bool: return "java.lang.Boolean";
        case ir::Prim::I8: return "java.lang.Byte";
        case ir::Prim::I16: return "java.lang.Short";
        case ir::Prim::I32: return "java.lang.Integer";
        case ir::Prim::I64: return "java.lang.Long";
        case ir::Prim::U16: return "java.lang.Character";
        case ir::Prim::F32: return "java.lang.Float";
        case ir::Prim::F64: return "java.lang.Double";
        default: return {};
    }
}

class Pass {
public:
    Pass(Arena& arena, std::span<Node* const> units) : arena_(arena), input_(units) {}

    Result run() {
        Result result;
        for (Node* unit : input_)
            if (const auto* u = ir::get<ir::Unit>(unit); u != nullptr && u->lang == "csharp") collect(unit);
        for (Node* unit : input_) {
            const auto* u = ir::get<ir::Unit>(unit);
            if (u == nullptr || u->lang != "csharp") {
                result.units.push_back(unit);
                continue;
            }
            Node* copy = ir::clone(arena_, unit);
            lower_unit(copy);
            result.units.push_back(copy);
        }
        result.declined = std::move(declined_);
        return result;
    }

private:
    Arena& arena_;
    std::span<Node* const> input_;
    std::set<std::string> program_;                    // the qualified names of the program's own types
    std::set<std::string> with_to_string_;             // ... those that are, or inherit from, a class that defines ToString
    std::set<std::string> exceptions_;                 // ... those that are exceptions
    std::map<std::string, std::string> base_of_;       // a class's base class
    std::unordered_map<const ir::Sym*, SymP> symbols_;
    std::map<std::string, std::vector<SymP>> declared_;    // owner.name -> the symbols of the program's own methods and constructors, as declared (before mapping)
    int catches_ = 0;
    std::vector<std::string> declined_;
    std::string where_;
    std::string unit_package_;

    // ---- the program
    void collect(Node* unit) {
        for (Node* n : ir::walk(unit)) {
            const auto* c = ir::get<ir::ClassDecl>(n);
            if (c == nullptr || !c->qname) continue;
            program_.insert(*c->qname);
            if (const std::string* b = class_of(c->extends)) base_of_[*c->qname] = *b;
            for (const Node* m : c->members)
                if (const auto* d = ir::get<ir::MethodDecl>(m); d != nullptr) {
                    if (d->name == "ToString" && d->params.empty()) with_to_string_.insert(*c->qname);
                    if (d->sym && (d->kind == "method" || d->kind == "ctor")) declared_[*c->qname + "." + (d->kind == "ctor" ? std::string("<init>") : d->sym->name)].push_back(d->sym);
                }
        }
        for (const auto& [name, base] : base_of_) {
            std::string at = name;
            for (int guard = 0; guard < 64 && at != "System.Exception" && base_of_.count(at); ++guard) at = base_of_[at];
            if (at == "System.Exception" || at == "System.SystemException" || at == "System.ArgumentException" || at == "System.InvalidOperationException")
                exceptions_.insert(name);
        }
    }

    bool is_program(const std::string& q) const { return program_.count(q) != 0; }
    bool prints_itself(const std::string& q) const {
        std::string at = q;
        for (int guard = 0; guard < 64 && !at.empty(); ++guard) {
            if (with_to_string_.count(at)) return true;
            const auto it = base_of_.find(at);
            if (it == base_of_.end()) return false;
            at = it->second;
        }
        return false;
    }

    void note(const std::string& why) { declined_.push_back(where_ + ": " + why); }

    // ---- types
    TypeP mt(const TypeP& t, bool boxed = false) {
        if (!t) return t;
        const ir::Type::Body& body = t->body;
        if (const auto* p = std::get_if<ir::PrimType>(&body)) {
            switch (p->prim) {
                case ir::Prim::Bool:
                case ir::Prim::I8:
                case ir::Prim::I16:
                case ir::Prim::I32:
                case ir::Prim::I64:
                case ir::Prim::F32:
                case ir::Prim::F64: break;
                case ir::Prim::U16:
                    if (!p->encoding) decline("ushort has no Java form (Java has no unsigned integers)");
                    break;
                default: decline("the type " + ir::to_text(*t) + " has no Java form (Java has no unsigned integers)");
            }
            if (boxed) return ir::class_type(std::string(box_name(p->prim)));
            return t->is_prim() && p->prim == ir::Prim::U16 ? char_type() : t;
        }
        if (std::holds_alternative<ir::VoidType>(body) || std::holds_alternative<ir::NullType>(body)) return t;
        if (const auto* c = std::get_if<ir::ClassType>(&body)) {
            std::vector<TypeP> args;
            for (const TypeP& a : c->args) args.push_back(mt(a, true));
            if (is_program(c->name) || c->name.starts_with("java.")) return ir::class_type(c->name, std::move(args));   // (a type already Java's: a parameter the rule set made)
            const auto it = class_table().find(c->name);
            if (it == class_table().end()) {
                if (c->name == "System.Collections.Generic.Dictionary" || c->name == "System.Collections.Generic.HashSet")
                    decline("the library type " + c->name + " (its iteration order is not Java's)");
                decline("the library type " + c->name + " has no Java counterpart in the rule set");
            }
            if (c->name == "System.Object" && boxed) return ir::class_type("java.lang.Object");
            return ir::class_type(std::string(it->second), std::move(args));
        }
        if (std::holds_alternative<ir::TypeVarType>(body)) return t;
        if (const auto* a = std::get_if<ir::ArrayType>(&body)) {
            if (a->rank != 1) decline("a rectangular array has no Java form");
            return ir::array_of(mt(a->elem));
        }
        decline("the type " + ir::to_text(*t) + " has no Java form");
    }

    SymP ms(const SymP& s) {
        if (!s) return s;
        const auto it = symbols_.find(s.get());
        if (it != symbols_.end()) return it->second;
        SymP copy = std::make_shared<ir::Sym>(*s);
        symbols_[s.get()] = copy;
        // a call of a generic program class's member reads its parameters substituted (Box<string>.Set(string)): the declaration's are what the Java
        // front end gives the call, and what the C back end matches the declaration by
        if ((s->kind == ir::SymKind::Method || s->kind == ir::SymKind::Ctor) && s->owner && is_program(*s->owner)) {
            const auto decl_it = declared_.find(*s->owner + "." + (s->kind == ir::SymKind::Ctor ? std::string("<init>") : s->name));
            if (decl_it != declared_.end()) {
                const ir::Sym* pick = nullptr;
                std::size_t same_count = 0;
                for (const SymP& d : decl_it->second) {
                    if (d->params.size() != s->params.size()) continue;
                    ++same_count;
                    bool equal = true;
                    for (std::size_t i = 0; i < d->params.size() && equal; ++i) equal = *d->params[i] == *s->params[i];
                    if (equal) { pick = d.get(); same_count = 1; break; }
                    if (pick == nullptr) pick = d.get();
                }
                if (pick != nullptr && same_count == 1) {
                    copy->params = pick->params;
                    copy->ret = pick->ret;
                }
            }
        }
        if (copy->type) copy->type = mt(copy->type);
        for (TypeP& p : copy->params) p = mt(p);
        if (copy->ret) copy->ret = mt(copy->ret);
        if (copy->name == ".ctor") copy->name = "<init>";
        if (copy->kind == ir::SymKind::Method && copy->owner && is_program(*copy->owner)) {
            if (copy->name == "ToString" && copy->params.empty()) copy->name = "toString";
            else if (copy->name == "Main" && copy->is_static) copy->name = "main";
        }
        if (copy->owner) {
            const auto c = class_table().find(*copy->owner);
            if (c != class_table().end() && !is_program(*copy->owner)) copy->owner = std::string(c->second);
        }
        return copy;
    }

    // ---- node makers
    Node* node(ir::Node* like, const TypeP& type, auto kind) { return ir::make(arena_, std::move(kind), std::move(type), like != nullptr ? like->line : 0, like != nullptr ? like->col : 0); }

    Node* str_lit(Node* like, const std::string& s) { return node(like, string_type(), ir::Lit{.value = s}); }

    Node* type_name(Node* like, const std::string& q) { return node(like, ir::class_type(q), ir::TypeName{}); }

    SymP msym(ir::SymKind kind, const std::string& name, const std::string& owner, bool is_static, std::vector<TypeP> params, TypeP ret) {
        SymP s = ir::make_sym(kind, name, owner, is_static);
        s->params = std::move(params);
        s->ret = std::move(ret);
        return s;
    }

    Node* jcall(Node* like, Node* target, const std::string& owner, const std::string& name, bool is_static, std::vector<Node*> args, TypeP ret,
                std::vector<TypeP> params = {}) {
        if (params.empty())
            for (const Node* a : args) params.push_back(a->type ? a->type : ir::any_type());
        ir::Call call;
        call.target = is_static ? type_name(like, owner) : target;
        call.sym = msym(ir::SymKind::Method, name, owner, is_static, std::move(params), ret);
        call.args = std::move(args);
        return node(like, std::move(ret), std::move(call));
    }

    Node* system_out(Node* like) {
        ir::Select sel;
        sel.obj = type_name(like, "java.lang.System");
        sel.sym = ir::make_sym(ir::SymKind::Field, "out", "java.lang.System", true, ir::class_type("java.io.PrintStream"));
        return node(like, ir::class_type("java.io.PrintStream"), std::move(sel));
    }

    // ---- text: what C# writes of a value in a string
    Node* text_of(Node* part) {
        const TypeP& t = part->type;
        if (!t) decline("a value of no type in a string");
        if (const auto* p = std::get_if<ir::PrimType>(&t->body)) {
            switch (p->prim) {
                case ir::Prim::I8:
                case ir::Prim::I16:
                case ir::Prim::I32:
                case ir::Prim::I64:
                case ir::Prim::U16: return part;
                case ir::Prim::Bool: {
                    Node* cond = node(part, string_type(), ir::Cond{.cond = part, .then = str_lit(part, "True"), .orelse = str_lit(part, "False")});
                    return cond;
                }
                default: decline("a floating-point number in a string (.NET and Java write them differently)");
            }
        }
        if (is_string_type(t)) {
            if (null_lit(part)) decline("null in a string (C# writes nothing, Java writes null)");
            return part;
        }
        if (const std::string* q = class_of(t)) {
            if (is_program(*q) && prints_itself(*q)) return part;
            // a box a generic read gave (List<int>[i]): the number it holds
            if (*q == "java.lang.Integer" || *q == "java.lang.Long" || *q == "java.lang.Short" || *q == "java.lang.Byte" || *q == "java.lang.Character") return part;
        }
        decline("an object of type " + ir::to_text(*t) + " in a string (its text is the runtime's own)");
    }

    // ---- the whole unit
    void lower_unit(Node* unit_node) {
        auto* unit = ir::get<ir::Unit>(unit_node);
        unit->lang = "java";
        unit_package_ = unit->package.value_or("");
        unit->imports.clear();
        std::vector<Node*> types;
        for (Node* t : unit->types) lower_class(t, true, types);
        unit->types = std::move(types);
    }

    // Lowers one class (and, through its members, the classes it holds); the result goes to `out`.
    void lower_class(Node* node, bool top, std::vector<Node*>& out) {
        auto* c = ir::get<ir::ClassDecl>(node);
        if (c == nullptr) {
            where_ = "(unit)";
            note("a top-level member that is not a type");
            return;
        }
        where_ = c->qname.value_or(c->name.value_or("?"));
        const std::string kind = c->kind.value_or("class");
        try {
            if (kind != "class" && kind != "interface") decline("a " + kind + " (value types and enums have no Java counterpart in the rule set)");
            if (!c->tparams.empty())
                for (const Node* tp : c->tparams) {
                    const auto* p = ir::get<ir::TypeParam>(tp);
                    if (p != nullptr && (!p->bounds.empty() || !p->flags.empty() || p->variance)) decline("a type parameter with a constraint");
                }
            c->mods = class_mods(c->mods, top);
            if (const std::string* q = class_of(c->extends); q != nullptr && *q == "System.Object") c->extends = TypeP();
            if (c->extends) c->extends = mt(c->extends);
            for (TypeP& i : c->implements) i = mt(i);
        } catch (const Declined& d) {
            note(d.why);
            out.push_back(node);
            return;
        }
        std::vector<Node*> members;
        for (Node* m : c->members) lower_member(m, c, kind, members);
        c->members = std::move(members);
        out.push_back(node);
    }

    std::vector<std::string> class_mods(const std::vector<std::string>& mods, bool top) {
        std::vector<std::string> out;
        bool is_static = false;
        for (const std::string& m : mods) {
            if (m == "public" || m == "private" || m == "protected" || m == "abstract") out.push_back(m);
            else if (m == "internal" || m == "new" || m == "partial") continue;
            else if (m == "sealed") out.push_back("final");
            else if (m == "static") is_static = true;
            else decline("the class modifier " + m);
        }
        if (!top) out.push_back("static");
        else if (is_static) out.push_back("final");
        return out;
    }

    std::vector<std::string> member_mods(const std::vector<std::string>& mods, bool in_interface, bool* is_static = nullptr) {
        std::vector<std::string> out;
        for (const std::string& m : mods) {
            if (m == "public" || m == "private" || m == "protected" || m == "abstract") {
                if (!in_interface || m == "private") out.push_back(m);
            } else if (m == "static") {
                out.push_back(m);
                if (is_static != nullptr) *is_static = true;
            } else if (m == "internal" || m == "virtual" || m == "override" || m == "new" || m == "readonly" || m == "IMPLICIT" || m == "GENERATED") {
                continue;   // (the last two: a member the compiler made)
            } else if (m == "sealed") {
                out.push_back("final");
            } else if (m == "const") {
                out.push_back("static");
                out.push_back("final");
                if (is_static != nullptr) *is_static = true;
            } else if (m == "volatile") {
                out.push_back(m);
            } else {
                decline("the modifier " + m);
            }
        }
        return out;
    }

    void lower_member(Node* m, ir::ClassDecl* owner, const std::string& class_kind, std::vector<Node*>& out) {
        const std::string owner_name = owner->qname.value_or(owner->name.value_or("?"));
        const bool in_interface = class_kind == "interface";
        try {
            if (auto* f = ir::get<ir::FieldDecl>(m)) {
                where_ = owner_name + "." + (f->sym ? f->sym->name : "?");
                f->mods = member_mods(f->mods, in_interface);
                f->type = mt(f->type);
                f->sym = ms(f->sym);
                if (f->init != nullptr) f->init = rx(f->init);
                out.push_back(m);
            } else if (auto* d = ir::get<ir::MethodDecl>(m)) {
                where_ = owner_name + "." + d->name.value_or("?");
                lower_method(m, *d, owner, in_interface);
                out.push_back(m);
            } else if (auto* p = ir::get<ir::Property>(m)) {
                where_ = owner_name + "." + (p->sym ? p->sym->name : "?");
                lower_property(m, *p, owner, in_interface, out);
            } else if (ir::is<ir::ClassDecl>(m)) {
                lower_class(m, false, out);
            } else {
                where_ = owner_name;
                decline(std::string("a member of kind ") + std::string(ir::kind_name(*m)));
            }
        } catch (const Declined& d) {
            note(d.why);
            out.push_back(m);
        }
    }

    void lower_method(Node*, ir::MethodDecl& d, ir::ClassDecl* owner, bool in_interface) {
        const std::string kind = d.kind.value_or("method");
        if (has(d.mods, "async")) decline("an async method");
        if (has(d.mods, "iterator")) decline("an iterator method (yield)");
        bool is_static = false;
        if (kind == "method" && !has(d.mods, "override") && !has(d.mods, "static") && d.sym) {   // a method that hides a base method: Java would override it
            const std::string own = owner->qname.value_or("");
            std::string up = own;
            for (int guard = 0; guard < 64; ++guard) {
                const auto b = base_of_.find(up);
                if (b == base_of_.end()) break;
                up = b->second;
                const auto it = declared_.find(up + "." + d.sym->name);
                if (it == declared_.end()) continue;
                for (const SymP& base : it->second)
                    if (base->params.size() == d.sym->params.size() && !base->is_static) decline("a method that hides " + up + "." + d.sym->name + " without overriding it (Java would override it)");
            }
        }
        d.mods = member_mods(d.mods, in_interface, &is_static);
        if (kind == "static_ctor" || kind == "static_init") {
            d.kind = "static_init";
            d.mods.clear();
        } else if (kind == "ctor") {
            d.name = "<init>";
        } else if (kind == "method") {
            const std::string name = d.name.value_or("");
            const bool has_body = ir::present(d.body);
            if (name == "Main" && is_static) {
                if (d.ret && !std::holds_alternative<ir::VoidType>(d.ret->body)) decline("a Main that returns a value (the exit code)");
                d.name = "main";
                if (d.params.size() > 1) decline("a Main with more than one parameter");
                if (d.params.empty()) {
                    SymP arg = ir::make_sym(ir::SymKind::Param, "args", owner->qname.value_or("") + ".main", false, ir::array_of(string_type()));
                    d.params.push_back(node(nullptr, TypeP(), ir::Param{.sym = arg, .type = ir::array_of(string_type())}));
                }
                if (!has(d.mods, "public")) d.mods.insert(d.mods.begin(), "public");
            } else if (name == "ToString" && d.params.empty()) {
                d.name = "toString";
                if (!has(d.mods, "public")) d.mods.insert(d.mods.begin(), "public");
            } else if (name == "Equals" || name == "GetHashCode" || name == "CompareTo" || name == "Dispose" || name == "GetEnumerator") {
                decline("the member " + name + " (its Java counterpart's contract differs)");
            }
            if (in_interface && has_body && !is_static) d.mods.push_back("default");
            if (in_interface && !has_body) d.mods.clear();
        } else {
            decline("a " + kind + " member");
        }
        if (d.sym) d.sym = ms(d.sym);
        if (d.name && d.sym && kind == "method") d.sym->name = *d.name;
        if (d.ret) d.ret = mt(d.ret);
        for (const Node* tp : d.tparams) {
            const auto* p = ir::get<ir::TypeParam>(tp);
            if (p != nullptr && (!p->bounds.empty() || !p->flags.empty())) decline("a type parameter with a constraint");
        }
        for (Node*& p : d.params) p = rx(p);
        if (ir::present(d.body)) d.body = rx_suite(d.body);
    }

    // A property is a getter and a setter (a method each) over a field when it is automatic.
    void lower_property(Node* m, ir::Property& p, ir::ClassDecl* owner, bool in_interface, std::vector<Node*>& out) {
        if (!p.params.empty()) decline("an indexer");
        const std::string owner_name = owner->qname.value_or("?");
        const std::string name = p.sym->name;
        const bool is_abstract = in_interface || has(p.mods, "abstract");
        bool is_static = false;
        const std::vector<std::string> mods = member_mods(p.mods, in_interface, &is_static);
        const TypeP type = mt(p.type);
        bool automatic = false;
        for (const Node* a : p.accessors) {
            const auto* ad = ir::get<ir::MethodDecl>(a);
            if (ad != nullptr && !ir::present(ad->body) && !is_abstract) automatic = true;
        }
        const std::string field = "_" + name;
        SymP field_sym = ir::make_sym(ir::SymKind::Field, field, owner_name, is_static, type);
        if (automatic) {
            std::vector<std::string> fmods = {"private"};
            if (is_static) fmods.push_back("static");
            Node* init = p.init != nullptr ? rx(p.init) : nullptr;
            out.push_back(node(m, TypeP(), ir::FieldDecl{.sym = field_sym, .type = type, .init = init, .mods = fmods}));
        }
        const auto accessor_mods = [&](const ir::MethodDecl& ad) {
            if (ad.mods.empty()) return mods;
            std::vector<std::string> own = member_mods(ad.mods, in_interface);
            if (is_static) own.push_back("static");
            return own;
        };
        for (Node* a : p.accessors) {
            auto* ad = ir::get<ir::MethodDecl>(a);
            const std::string kind = ad->kind.value_or("get");
            if (kind != "get" && kind != "set") decline("a property accessor " + kind);
            const bool getter = kind == "get";
            const std::string jname = (getter ? "get" : "set") + name;
            std::vector<Node*> params;
            SymP value_sym;
            if (!getter) {
                value_sym = ir::make_sym(ir::SymKind::Param, "value", owner_name + "." + jname, false, type);
                params.push_back(node(m, TypeP(), ir::Param{.sym = value_sym, .type = type}));
            }
            SymP sym = msym(ir::SymKind::Method, jname, owner_name, is_static, getter ? std::vector<TypeP>{} : std::vector<TypeP>{type}, getter ? type : ir::void_type());
            ir::Suite body;
            if (ir::present(ad->body)) {
                body = rx_suite(ad->body);
                if (!getter) rename_value(body, value_sym);
            } else if (!is_abstract) {
                Node* self = is_static ? type_name(m, owner_name) : node(m, ir::class_type(owner_name), ir::This{});
                Node* target = node(m, type, ir::Select{.obj = self, .sym = field_sym});
                if (getter) {
                    body = node(m, TypeP(), ir::Block{.stmts = {node(m, TypeP(), ir::Return{.expr = target})}});
                } else {
                    Node* value = node(m, type, ir::Name{.sym = value_sym});
                    Node* assign = node(m, type, ir::Assign{.target = target, .value = value});
                    body = node(m, TypeP(), ir::Block{.stmts = {node(m, TypeP(), ir::ExprStmt{.expr = assign})}});
                }
            }
            std::vector<std::string> jmods = accessor_mods(*ad);
            if (in_interface) jmods.clear();
            if (in_interface && ir::present(body) && !is_static) jmods.push_back("default");
            Node* method = node(a, TypeP(),
                                ir::MethodDecl{.sym = sym, .name = jname, .kind = "method", .params = std::move(params), .ret = getter ? type : ir::void_type(),
                                               .body = body, .mods = std::move(jmods)});
            out.push_back(method);
        }
        (void)field;
    }

    // `value` in a setter's body is the parameter
    void rename_value(const ir::Suite& body, const SymP& value_sym) {
        for (Node* n : ir::statements(body))
            for (Node* x : ir::walk(n))
                if (auto* nm = ir::get<ir::Name>(x); nm != nullptr && nm->sym && nm->sym->name == "value") nm->sym = value_sym;
    }

    // ---- statements and expressions
    ir::Suite rx_suite(const ir::Suite& s) {
        if (const auto* one = std::get_if<Node*>(&s)) return rx(*one);
        std::vector<Node*> list = std::get<std::vector<Node*>>(s);
        for (Node*& n : list) n = rx(n);
        return list;
    }

    // The property a node reads or writes, when it is one of the program's.
    static const ir::Select* property_select(Node* n) {
        const auto* s = ir::get<ir::Select>(n);
        return s != nullptr && s->sym && s->sym->kind == ir::SymKind::Property ? s : nullptr;
    }

    bool library_owner(const SymP& s) const { return s && s->owner && !is_program(*s->owner); }

    Node* getter_call(Node* like, Node* obj, const SymP& prop) {
        const TypeP type = mt(prop->type);
        return jcall(like, obj, prop->owner.value_or(""), "get" + prop->name, prop->is_static, {}, type, {});
    }

    // An expression statement: an assignment to a property is its setter.
    Node* rx_stmt_expr(Node* e) {
        Node* bare = strip(e);
        if (auto* a = ir::get<ir::Assign>(bare)) {
            if (const ir::Select* ps = property_select(a->target); ps != nullptr && !library_owner(ps->sym)) {
                if (a->sym || a->via || a->lift != ir::Lift::None) decline("an assignment through an accessor with a user operator");
                Node* obj = ps->obj != nullptr ? rx(ps->obj) : nullptr;
                if (a->op && obj != nullptr && !pure(obj)) decline("a compound assignment to a property of an expression with effects");
                Node* value = rx(a->value);
                if (a->op) {
                    Node* current = getter_call(e, obj, ps->sym);
                    value = node(e, mt(ps->sym->type), ir::Binary{.op = *a->op, .left = current, .right = value});
                }
                const TypeP type = mt(ps->sym->type);
                return jcall(e, obj, ps->sym->owner.value_or(""), "set" + ps->sym->name, ps->sym->is_static, {value}, ir::void_type(), {type});
            }
            if (const auto* ix = ir::get<ir::Index>(a->target); ix != nullptr && ix->sym && ix->sym->kind == ir::SymKind::Property) {
                if (a->op) decline("a compound assignment to an indexer");
                const std::string* owner = ix->sym->owner ? &*ix->sym->owner : nullptr;
                if (owner == nullptr || *owner != "System.Collections.Generic.List") decline("an indexer of " + (owner ? *owner : std::string("a program type")));
                const std::vector<Node*> idx = ir::statements(ix->index);
                if (idx.size() != 1) decline("an indexer of several arguments");
                Node* list = rx(ix->arr);
                Node* value = rx(a->value);
                return jcall(e, list, "java.util.List", "set", false, {rx(idx[0]), value}, mt(a->target->type, true), {ir::i32_type(), ir::class_type("java.lang.Object")});
            }
        }
        if (auto* u = ir::get<ir::Unary>(bare); u != nullptr && (u->op == "++" || u->op == "--")) {
            if (const ir::Select* ps = property_select(u->x); ps != nullptr && !library_owner(ps->sym)) {
                Node* obj = ps->obj != nullptr ? rx(ps->obj) : nullptr;
                if (obj != nullptr && !pure(obj)) decline("an increment of a property of an expression with effects");
                const TypeP type = mt(ps->sym->type);
                Node* one = node(e, ir::i32_type(), ir::Lit{.value = std::int64_t{1}});
                Node* value = node(e, type, ir::Binary{.op = u->op == "++" ? "+" : "-", .left = getter_call(e, obj, ps->sym), .right = one});
                return jcall(e, obj, ps->sym->owner.value_or(""), "set" + ps->sym->name, ps->sym->is_static, {value}, ir::void_type(), {type});
            }
        }
        return rx(e);
    }

    Node* rx(Node* n) {
        if (n == nullptr) return n;
        if (auto* es = ir::get<ir::ExprStmt>(n)) {
            es->expr = rx_stmt_expr(es->expr);
            return n;
        }
        if (auto* call = ir::get<ir::Call>(n)) {
            if (call->sym && (library_owner(call->sym) || !call->sym->owner)) return library_call(n, *call);
            if (call->sym && call->sym->owner == "System.Object") return library_call(n, *call);
        }
        if (auto* sel = ir::get<ir::Select>(n)) {
            if (sel->sym && sel->sym->kind == ir::SymKind::Property && !library_owner(sel->sym)) {
                Node* obj = sel->obj != nullptr ? rx(sel->obj) : nullptr;
                return getter_call(n, obj, sel->sym);
            }
            if (library_owner(sel->sym)) return library_select(n, *sel);
        }
        if (auto* nw = ir::get<ir::New>(n)) {
            const std::string* q = class_of(n->type);
            if (q != nullptr && !is_program(*q)) return library_new(n, *nw);
        }
        if (auto* ix = ir::get<ir::Index>(n)) {
            if (ix->sym && ix->sym->kind == ir::SymKind::Property) return index_read(n, *ix);
            if (is_string_type(ix->arr ? ix->arr->type : TypeP())) {
                const std::vector<Node*> idx = ir::statements(ix->index);
                if (idx.size() != 1) decline("a string index of several arguments");
                return jcall(n, rx(ix->arr), "java.lang.String", "charAt", false, {rx(idx[0])}, char_type(), {ir::i32_type()});
            }
        }
        // the children first
        ir::visit(*n, [this](auto& k) { k.each_child([this](Node*& child) { child = rx(child); }); });
        if (n->type) n->type = mt(n->type);
        return rewrite(n);
    }

    Node* rewrite(Node* n) {
        return ir::visit(*n, [&](auto& k) -> Node* { return rewrite_kind(n, k); });
    }

    template <class K> Node* rewrite_kind(Node* n, K&) {
        using T = std::remove_cv_t<K>;
        // the kinds the rule set passes through: every statement and expression Java has in the same form
        if constexpr (kOneOf<T, ir::Block, ir::ExprStmt, ir::If, ir::While, ir::DoWhile, ir::For, ir::ForEach, ir::Case, ir::Break, ir::Continue, ir::Return, ir::Empty,
                                ir::Comment, ir::Lit, ir::TypeName, ir::This, ir::Super, ir::Length, ir::Paren, ir::Cond, ir::Sync>) {
            return n;
        } else {
            decline(std::string("a ") + std::string(T::kName) + " node");
        }
    }

    template <class T, class... Ts> static constexpr bool kOneOf = (std::is_same_v<T, Ts> || ...);

    Node* rewrite_kind(Node* n, ir::Name& k) {
        k.sym = ms(k.sym);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Local& k) {
        k.type = mt(k.type);
        k.sym = ms(k.sym);
        k.mods = local_mods(k.mods);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Param& k) {
        k.type = mt(k.type);
        k.sym = ms(k.sym);
        k.mods.clear();
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Select& k) {
        k.sym = ms(k.sym);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Switch& k) {
        if (k.lifted) decline("a switch over a nullable");
        k.of = mt(k.of);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::ForEach& k) {
        if (is_string_type(k.iterable->type)) k.iterable = jcall(n, k.iterable, "java.lang.String", "toCharArray", false, {}, ir::array_of(char_type()));
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Throw& k) {
        if (k.expr == nullptr) decline("a rethrow (throw;)");
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Try& k) {
        if (!k.resources.empty()) decline("a using statement (IDisposable)");
        if (k.fault_body != nullptr) decline("a fault block");
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Catch& k) {
        if (k.filter != nullptr) decline("a catch with a filter (when)");
        if (k.types.empty()) decline("a catch of every exception with no type");
        for (TypeP& t : k.types) t = mt(t);
        if (k.sym) k.sym = ms(k.sym);
        else k.sym = ir::make_sym(ir::SymKind::Local, "ignored" + std::to_string(++catches_), where_, false, k.types[0]);   // Java names the caught exception
        return n;
    }
    Node* rewrite_kind(Node* n, ir::CtorCall& k) {
        k.sym = ms(k.sym);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::NewArray& k) {
        k.elem = mt(k.elem);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Index& k) {
        k.elem = mt(k.elem);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::InstanceOf& k) {
        k.test = mt(k.test);
        if (k.binding != nullptr) k.binding = rx(k.binding);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Cast& k) {
        if (k.overflow && *k.overflow == ir::Overflow::Trap) decline("a checked conversion (OverflowException)");
        if (k.conv && (*k.conv == ir::ConvKind::TryCast)) decline("an `as` conversion");
        if (k.conv && (*k.conv == ir::ConvKind::Box)) k.implicit = true;
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Unary& k) {
        if (k.overflow && *k.overflow == ir::Overflow::Trap) decline("checked arithmetic (OverflowException)");
        if (k.lift != ir::Lift::None) decline("a lifted operator on a nullable");
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Assign& k) {
        if (k.sym || k.via || k.lift != ir::Lift::None) decline("an assignment through an accessor or a user operator");
        if (k.overflow && *k.overflow == ir::Overflow::Trap) decline("checked arithmetic (OverflowException)");
        if (const ir::Select* ps = property_select(k.target)) {
            (void)ps;
            decline("an assignment to a property used as a value");
        }
        if (k.op && *k.op == "+" && is_string_type(k.target->type)) k.value = text_of(k.value);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Binary& k) {
        if (k.overflow && *k.overflow == ir::Overflow::Trap) decline("checked arithmetic (OverflowException)");
        if (k.lift != ir::Lift::None || k.sym || k.op == "??") decline("the operator " + k.op + " as C# meant it (lifted, user-defined or null-coalescing)");
        if ((k.op == "==" || k.op == "!=") && is_string_type(k.left->type) && is_string_type(k.right->type) && !null_lit(k.left) && !null_lit(k.right)) {
            Node* eq = jcall(n, nullptr, "java.util.Objects", "equals", true, {k.left, k.right}, ir::bool_type(),
                             {ir::class_type("java.lang.Object"), ir::class_type("java.lang.Object")});
            if (k.op == "==") return eq;
            return node(n, ir::bool_type(), ir::Unary{.op = "!", .x = eq});
        }
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Concat& k) {
        for (Node*& p : k.parts) p = text_of(p);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::Call& k) {
        if (k.form == ir::CallForm::Indirect || !k.sym) decline("a call through a delegate or a function pointer");
        k.sym = ms(k.sym);
        return n;
    }
    Node* rewrite_kind(Node* n, ir::New& k) {
        if (k.body != nullptr) decline("an anonymous class");
        k.sym = ms(k.sym);
        return n;
    }
    Node* rewrite_kind(Node*, ir::Unsupported& k) { decline(k.raw.value_or("a construct the front end does not read")); }

    std::vector<std::string> local_mods(const std::vector<std::string>& mods) {
        std::vector<std::string> out;
        for (const std::string& m : mods) {
            if (m == "const" || m == "readonly") continue;
            decline("the local modifier " + m);
        }
        return out;
    }

    // ---- the library
    // The parameter type javac resolves println(x), append(x) and insert(i, x) to for an argument of this type: a byte or a short is an int, any object but a string
    // is Object.
    static TypeP overload_param(const TypeP& t) {
        if (const auto* p = t ? std::get_if<ir::PrimType>(&t->body) : nullptr; p != nullptr && (p->prim == ir::Prim::I8 || p->prim == ir::Prim::I16)) return ir::i32_type();
        if (const std::string* q = class_of(t); q != nullptr && *q != "java.lang.String") return ir::class_type("java.lang.Object");
        return t;
    }

    Node* index_read(Node* n, ir::Index& ix) {
        const std::string owner = ix.sym->owner.value_or("");
        if (owner != "System.Collections.Generic.List" && owner != "System.String") decline("an indexer of " + owner);
        const std::vector<Node*> idx = ir::statements(ix.index);
        if (idx.size() != 1) decline("an indexer of several arguments");
        if (owner == "System.String") return jcall(n, rx(ix.arr), "java.lang.String", "charAt", false, {rx(idx[0])}, char_type(), {ir::i32_type()});
        // the library's `get` gives an Object (the element type is erased): the node is typed as the element, the method as Java declares it, so a back end that has no generics
        // (Go's `any`) casts the result to the element's type
        const bool element_is_reference = n->type && class_of(n->type) != nullptr && *class_of(n->type) != "java.lang.String";
        Node* got = jcall(n, rx(ix.arr), "java.util.List", "get", false, {rx(idx[0])}, element_is_reference ? ir::class_type("java.lang.Object") : mt(n->type, true), {ir::i32_type()});
        got->type = mt(n->type, true);
        return got;
    }

    Node* library_select(Node* n, ir::Select& s) {
        const std::string owner = s.sym->owner.value_or("");
        const std::string name = s.sym->name;
        if (owner == "System.String" && name == "Length") return jcall(n, rx(s.obj), "java.lang.String", "length", false, {}, ir::i32_type());
        if (owner == "System.String" && name == "Empty") return str_lit(n, "");
        if (owner == "System.Text.StringBuilder" && name == "Length") return jcall(n, rx(s.obj), "java.lang.StringBuilder", "length", false, {}, ir::i32_type());
        if (owner == "System.Collections.Generic.List" && name == "Count") return jcall(n, rx(s.obj), "java.util.List", "size", false, {}, ir::i32_type());
        if (owner == "System.Exception" && name == "Message") {
            const std::string* q = s.obj != nullptr ? class_of(s.obj->type) : nullptr;
            if (q == nullptr || !is_program(*q) || exceptions_.count(*q) == 0)
                decline("the Message of a library exception (the text is the runtime's own)");
            return jcall(n, rx(s.obj), "java.lang.Throwable", "getMessage", false, {}, string_type());
        }
        if (owner == "System.Math" && name == "PI") {
            ir::Select sel;
            sel.obj = type_name(n, "java.lang.Math");
            sel.sym = ir::make_sym(ir::SymKind::Field, "PI", "java.lang.Math", true, ir::prim_type(ir::Prim::F64));
            return node(n, ir::prim_type(ir::Prim::F64), std::move(sel));
        }
        decline("the library member " + owner + "." + name);
    }

    Node* library_new(Node* n, ir::New& nw) {
        const std::string* q = class_of(n->type);
        const std::string owner = *q;
        if (nw.body != nullptr) decline("an anonymous class");
        const TypeP type = mt(n->type);
        if (owner == "System.Collections.Generic.List") {
            if (!nw.args.empty()) decline("a List built from a collection or a capacity");
            const auto* c = std::get_if<ir::ClassType>(&type->body);
            const TypeP made = ir::class_type("java.util.ArrayList", c->args);
            ir::New out;
            out.sym = msym(ir::SymKind::Ctor, "<init>", "java.util.ArrayList", false, {}, ir::void_type());
            out.memory = nw.memory;
            return node(n, made, std::move(out));
        }
        if (owner == "System.Text.StringBuilder") {
            if (nw.args.size() > 1) decline("a StringBuilder built with a capacity and text");
            std::vector<Node*> args;
            std::vector<TypeP> params;
            for (Node* a : nw.args) {
                Node* arg = rx(a);
                const TypeP at = arg->type;
                if (!is_string_type(at)) decline("a StringBuilder built from a number (its capacity)");
                args.push_back(arg);
                params.push_back(string_type());
            }
            ir::New out;
            out.sym = msym(ir::SymKind::Ctor, "<init>", "java.lang.StringBuilder", false, params, ir::void_type());
            out.args = std::move(args);
            out.memory = nw.memory;
            return node(n, type, std::move(out));
        }
        const auto it = class_table().find(owner);
        if (it != class_table().end() && (library_exception(it->second) || owner == "System.Object")) {
            std::vector<Node*> args;
            std::vector<TypeP> params;
            for (Node* a : nw.args) {
                Node* arg = rx(a);
                if (!is_string_type(arg->type)) decline("an exception built from something other than its message");
                args.push_back(arg);
                params.push_back(string_type());
            }
            ir::New out;
            out.sym = msym(ir::SymKind::Ctor, "<init>", std::string(it->second), false, params, ir::void_type());
            out.args = std::move(args);
            out.memory = nw.memory;
            return node(n, type, std::move(out));
        }
        decline("the library class " + owner + " built with new");
    }

    // A library call: restated from the table, its target and arguments rewritten.
    Node* library_call(Node* n, ir::Call& c) {
        const std::string owner = c.sym && c.sym->owner ? *c.sym->owner : std::string();
        const std::string name = c.sym ? c.sym->name : std::string();
        const std::size_t argc = c.args.size();
        const auto arg = [&](std::size_t i) { return rx(c.args[i]); };
        const auto target = [&]() { return c.target != nullptr ? rx(c.target) : nullptr; };
        const TypeP ret = mt(n->type);

        if (owner == "System.Console" && (name == "WriteLine" || name == "Write")) {
            if (argc > 1) decline("Console." + name + " with a format string");
            std::vector<Node*> args;
            std::vector<TypeP> params;
            if (argc == 1) {
                Node* a = text_of(arg(0));
                args.push_back(a);
                params.push_back(overload_param(a->type));
            } else if (name == "Write") {
                decline("Console.Write with no argument");
            }
            return jcall(n, system_out(n), "java.io.PrintStream", name == "WriteLine" ? "println" : "print", false, std::move(args), ir::void_type(), std::move(params));
        }
        if (owner == "System.String") {
            static const std::map<std::string, std::string> same = {{"ToUpper", "toUpperCase"}, {"ToLower", "toLowerCase"}, {"Trim", "trim"}, {"Contains", "contains"},
                                                                     {"StartsWith", "startsWith"}, {"EndsWith", "endsWith"}, {"IndexOf", "indexOf"}, {"Replace", "replace"}};
            if (name == "ToString" && argc == 0) return target();
            if (name == "Substring" && argc == 1)
                return jcall(n, target(), "java.lang.String", "substring", false, {arg(0)}, string_type(), {ir::i32_type()});
            if (name == "Substring" && argc == 2) {
                if (!pure(c.args[0])) decline("Substring with a start that has effects (Java takes the end, C# the length)");
                Node* start = arg(0);
                Node* start2 = arg(0);
                Node* end = node(n, ir::i32_type(), ir::Binary{.op = "+", .left = start2, .right = arg(1)});
                return jcall(n, target(), "java.lang.String", "substring", false, {start, end}, string_type(), {ir::i32_type(), ir::i32_type()});
            }
            if (name == "Equals" && argc == 1 && c.target != nullptr)
                return jcall(n, target(), "java.lang.String", "equals", false, {arg(0)}, ir::bool_type(), {ir::class_type("java.lang.Object")});
            if (name == "Length") return jcall(n, target(), "java.lang.String", "length", false, {}, ir::i32_type());
            const auto it = same.find(name);
            if (it != same.end() && c.target != nullptr) {
                std::vector<Node*> args;
                std::vector<TypeP> params;
                for (std::size_t i = 0; i < argc; ++i) {
                    Node* a = arg(i);
                    if (const auto* cl = class_of(a->type); cl != nullptr && *cl != "java.lang.String") decline("String." + name + " with a non-string argument");
                    if (c.sym->params.size() > i && !is_string_type(c.sym->params[i]) && !(c.sym->params[i] && c.sym->params[i]->kind() == "u16"))
                        decline("String." + name + " with an overload Java does not have (comparison type, count)");
                    args.push_back(a);
                    // the parameter types javac resolves the call to (the runtime names them)
                    TypeP want = a->type;
                    if (name == "Contains" || (name == "Replace" && is_string_type(a->type))) want = ir::class_type("java.lang.CharSequence");
                    else if (name == "IndexOf" && !is_string_type(a->type)) want = ir::i32_type();
                    params.push_back(want);
                }
                const bool boolean = name == "Contains" || name == "StartsWith" || name == "EndsWith";
                TypeP r = boolean ? ir::bool_type() : name == "IndexOf" ? ir::i32_type() : string_type();
                if (name == "Replace" || name == "Trim" || name == "ToUpper" || name == "ToLower") r = string_type();
                return jcall(n, target(), "java.lang.String", it->second, false, std::move(args), r, std::move(params));
            }
            if (name == "IsNullOrEmpty" && argc == 1 && c.target != nullptr && ir::is<ir::TypeName>(c.target)) {
                if (!pure(c.args[0])) decline("IsNullOrEmpty of an expression with effects");
                Node* a1 = arg(0);
                Node* a2 = arg(0);
                Node* is_null = node(n, ir::bool_type(), ir::Binary{.op = "==", .left = a1, .right = node(n, ir::null_type(), ir::Lit{})});
                Node* empty = jcall(n, a2, "java.lang.String", "isEmpty", false, {}, ir::bool_type());
                return node(n, ir::bool_type(), ir::Binary{.op = "||", .left = is_null, .right = empty});
            }
        }
        if (owner == "System.Char" && c.target != nullptr && ir::is<ir::TypeName>(c.target) && argc == 1) {
            static const std::map<std::string, std::string> chars = {{"IsLetter", "isLetter"}, {"IsDigit", "isDigit"}, {"IsUpper", "isUpperCase"}, {"IsLower", "isLowerCase"},
                                                                      {"IsWhiteSpace", "isWhitespace"}, {"ToUpper", "toUpperCase"}, {"ToLower", "toLowerCase"}};
            const auto it = chars.find(name);
            if (it != chars.end()) return jcall(n, nullptr, "java.lang.Character", it->second, true, {arg(0)}, ret, {char_type()});
        }
        if (owner == "System.Text.StringBuilder") {
            if (name == "Append" && argc == 1) {
                Node* a = text_of(arg(0));
                return jcall(n, target(), "java.lang.StringBuilder", "append", false, {a}, ir::class_type("java.lang.StringBuilder"), {overload_param(a->type)});
            }
            if (name == "ToString" && argc == 0) return jcall(n, target(), "java.lang.StringBuilder", "toString", false, {}, string_type());
            if (name == "Insert" && argc == 2) {
                Node* idx = arg(0);
                Node* a = text_of(arg(1));
                return jcall(n, target(), "java.lang.StringBuilder", "insert", false, {idx, a}, ir::class_type("java.lang.StringBuilder"), {ir::i32_type(), overload_param(a->type)});
            }
        }
        if (owner == "System.Collections.Generic.List") {
            const TypeP object = ir::class_type("java.lang.Object");
            if (name == "Add" && argc == 1) {
                Node* a = arg(0);
                return jcall(n, target(), "java.util.List", "add", false, {a}, ir::bool_type(), {object});
            }
            if (name == "Contains" && argc == 1) return jcall(n, target(), "java.util.List", "contains", false, {arg(0)}, ir::bool_type(), {object});
            if (name == "IndexOf" && argc == 1) return jcall(n, target(), "java.util.List", "indexOf", false, {arg(0)}, ir::i32_type(), {object});
            if (name == "Clear" && argc == 0) return jcall(n, target(), "java.util.List", "clear", false, {}, ir::void_type());
            if (name == "RemoveAt" && argc == 1) return jcall(n, target(), "java.util.List", "remove", false, {arg(0)}, mt(c.target->type) ? ir::void_type() : ir::void_type(), {ir::i32_type()});
            if (name == "Insert" && argc == 2) return jcall(n, target(), "java.util.List", "add", false, {arg(0), arg(1)}, ir::void_type(), {ir::i32_type(), object});
        }
        if (owner == "System.Math" && c.target != nullptr && ir::is<ir::TypeName>(c.target)) {
            static const std::map<std::string, std::string> maths = {{"Abs", "abs"},   {"Max", "max"},   {"Min", "min"},  {"Sqrt", "sqrt"},
                                                                      {"Pow", "pow"},   {"Floor", "floor"}, {"Ceiling", "ceil"}};
            const auto it = maths.find(name);
            if (it != maths.end()) {
                std::vector<Node*> args;
                std::vector<TypeP> params;
                for (std::size_t i = 0; i < argc; ++i) {
                    Node* a = arg(i);
                    args.push_back(a);
                    params.push_back(a->type);
                }
                return jcall(n, nullptr, "java.lang.Math", it->second, true, std::move(args), ret, std::move(params));
            }
        }
        if (name == "ToString" && argc == 0 && c.target != nullptr) {
            Node* t = target();
            if (t->type && t->type->is_prim()) {
                Node* s = text_of(t);
                if (is_string_type(s->type)) return s;
                return jcall(n, nullptr, "java.lang.String", "valueOf", true, {s}, string_type(), {s->type});
            }
            if (const std::string* q = class_of(t->type); q != nullptr && is_program(*q) && prints_itself(*q))
                return jcall(n, t, "java.lang.Object", "toString", false, {}, string_type());
            decline("ToString of " + (t->type ? ir::to_text(*t->type) : std::string("a value")) + " (its text is the runtime's own)");
        }
        decline("the library member " + owner + "." + name + " with " + std::to_string(argc) + " argument(s)");
    }
};

}  // namespace

Result lower(Arena& arena, std::span<ir::Node* const> units) { return Pass(arena, units).run(); }

}  // namespace cb::translate::rules::csharp_java
