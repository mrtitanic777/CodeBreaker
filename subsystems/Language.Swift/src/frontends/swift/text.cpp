// cb-unity: alone
// translate/frontends/swift/text.cpp -- the syntax tree as text (syntax.hpp).
#include <format>

#include "translate/frontends/swift/syntax.hpp"

namespace cb::translate::frontends::swift {

namespace {

// `(head part part)`, the empty parts left out
class Form {
public:
    explicit Form(std::string head) : text_("(" + std::move(head)) {}
    Form& add(const std::string& part) {
        if (!part.empty()) text_ += " " + part;
        return *this;
    }
    Form& add(const char* part) { return add(std::string(part)); }
    template <class T> Form& add(const T* node) { return node != nullptr ? add(to_text(*node)) : *this; }
    std::string done() const { return text_ + ")"; }

private:
    std::string text_;
};

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) out += std::format("\\x{:02x}", static_cast<unsigned>(c));
        else out += c;
    }
    return out + "\"";
}
std::string types(const std::vector<const Type*>& args) {
    std::string out;
    for (const Type* a : args) out += (out.empty() ? "" : ", ") + to_text(*a);
    return args.empty() ? "" : "<" + out + ">";
}
std::string labelled(const std::optional<std::string>& label, const std::string& text) { return label ? *label + ": " + text : text; }
std::string elements(const std::vector<TupleTypeElement>& list) {
    std::string out;
    for (const TupleTypeElement& e : list) out += (out.empty() ? "" : ", ") + labelled(e.label, to_text(*e.type));
    return "(" + out + ")";
}
std::string body(const Body& b) {
    std::string out;
    for (const Stmt* s : b) out += (out.empty() ? "" : " ") + to_text(*s);
    return "{" + out + "}";
}
std::string conditions(const std::vector<Condition>& list) {
    std::string out;
    for (const Condition& c : list) {
        std::string one = c.value != nullptr ? to_text(*c.value) : "";
        if (c.pattern != nullptr) one = Form(c.unwraps ? "unwrap" : "matches").add(c.pattern).add(c.type).add(one).done();
        out += (out.empty() ? "" : " ") + one;
    }
    return out;
}
std::string params(const std::vector<Param>& list) {
    std::string out;
    for (const Param& p : list) {
        out += out.empty() ? "" : ", ";
        out += (p.label.empty() || p.label == p.name ? p.name : p.label + " " + p.name) + (p.name.empty() ? "" : ": ") + to_text(*p.type) + (p.variadic ? "..." : "");
        if (p.initial != nullptr) out += " = " + to_text(*p.initial);
    }
    return "(" + out + ")";
}
std::string generics(const Generics& g) {
    std::string out;
    for (const GenericParam& p : g.params) out += (out.empty() ? "" : ", ") + p.name + (p.bound != nullptr ? ": " + to_text(*p.bound) : "");
    if (!g.params.empty()) out = "<" + out + ">";
    for (const Requirement& r : g.where) out += " where " + to_text(*r.left) + (r.same ? " == " : ": ") + to_text(*r.right);
    return out;
}
std::string accessors(const std::vector<Accessor>& list) {
    std::string out;
    for (const Accessor& a : list) out += (out.empty() ? "" : " ") + Form(a.kind).add(a.param.value_or("")).add(a.body ? body(*a.body) : "").done();
    return out;
}
std::string items(const std::vector<CaseItem>& list) {
    std::string out;
    for (const CaseItem& i : list) {
        out += (out.empty() ? "" : ", ") + to_text(*i.pattern);
        if (i.where != nullptr) out += " where " + to_text(*i.where);
    }
    return out;
}
std::string values(const TuplePattern& t) {
    std::string out;
    for (const auto& [label, p] : t.elements) out += (out.empty() ? "" : ", ") + labelled(label, to_text(*p));
    return "(" + out + ")";
}

struct TypeText {
    std::string operator()(const NamedType& t) const { return (t.outer != nullptr ? to_text(*t.outer) + "." : "") + t.name + types(t.args); }
    std::string operator()(const OptionalType& t) const { return to_text(*t.of) + (t.implicit ? "!" : "?"); }
    std::string operator()(const ArrayTypeForm& t) const { return "[" + to_text(*t.element) + "]"; }
    std::string operator()(const DictionaryType& t) const { return "[" + to_text(*t.key) + ": " + to_text(*t.value) + "]"; }
    std::string operator()(const TupleTypeForm& t) const { return elements(t.elements); }
    std::string operator()(const FunctionType& t) const { return "(" + elements(t.params) + (t.async ? " async" : "") + (t.throws ? " throws" : "") + " -> " + to_text(*t.result) + ")"; }
    std::string operator()(const CompositionType& t) const {
        std::string out;
        for (const Type* p : t.parts) out += (out.empty() ? "" : " & ") + to_text(*p);
        return out;
    }
    std::string operator()(const QualifiedType& t) const { return t.word + " " + to_text(*t.of); }
};

struct ExprText {
    std::string operator()(const IntegerLiteral& e) const { return std::to_string(e.value); }
    std::string operator()(const FloatLiteral& e) const { return std::format("{:#}", e.value); }
    std::string operator()(const BooleanLiteral& e) const { return e.value ? "true" : "false"; }
    std::string operator()(const NilLiteral&) const { return "nil"; }
    std::string operator()(const StringLiteral& e) const {
        if (e.parts.empty()) return "\"\"";
        if (e.parts.size() == 1 && std::holds_alternative<std::string>(e.parts[0])) return quoted(std::get<std::string>(e.parts[0]));
        Form f("text");
        for (const auto& p : e.parts) f.add(std::holds_alternative<std::string>(p) ? quoted(std::get<std::string>(p)) : to_text(*std::get<const Expr*>(p)));
        return f.done();
    }
    std::string operator()(const NameExpr& e) const { return e.name + types(e.args); }
    std::string operator()(const ImplicitMember& e) const { return "." + e.name; }
    std::string operator()(const MemberExpr& e) const { return to_text(*e.object) + "." + e.name + types(e.args); }
    static std::string args(const std::vector<Argument>& list) {
        std::string out;
        for (const Argument& a : list) out += (out.empty() ? "" : " ") + labelled(a.label, to_text(*a.value));
        return out;
    }
    std::string operator()(const CallExpr& e) const { return Form("call").add(e.callee).add(args(e.args)).done(); }
    std::string operator()(const SubscriptExpr& e) const { return Form("at").add(e.object).add(args(e.args)).done(); }
    std::string operator()(const ForceUnwrap& e) const { return to_text(*e.of) + "!"; }
    std::string operator()(const OptionalChain& e) const { return to_text(*e.of) + "?"; }
    std::string operator()(const PrefixExpr& e) const { return Form("prefix " + e.op).add(e.of).done(); }
    std::string operator()(const PostfixExpr& e) const { return Form("postfix " + e.op).add(e.of).done(); }
    std::string operator()(const InOutExpr& e) const { return Form("inout").add(e.of).done(); }
    std::string operator()(const BinaryExpr& e) const { return Form(e.op).add(e.left).add(e.right).done(); }
    std::string operator()(const AssignExpr& e) const { return Form(e.op).add(e.target).add(e.value).done(); }
    std::string operator()(const TernaryExpr& e) const { return Form("?:").add(e.condition).add(e.then).add(e.otherwise).done(); }
    std::string operator()(const CastExpr& e) const {
        static constexpr const char* kWords[] = {"is", "as", "as?", "as!"};
        return Form(kWords[static_cast<std::size_t>(e.kind)]).add(e.of).add(e.to).done();
    }
    std::string operator()(const TryExpr& e) const { return Form(e.kind == TryKind::Plain ? "try" : e.kind == TryKind::Optional ? "try?" : "try!").add(e.of).done(); }
    std::string operator()(const AwaitExpr& e) const { return Form("await").add(e.of).done(); }
    std::string operator()(const ClosureExpr& e) const {
        Form f("closure");
        for (const Capture& c : e.captures) f.add("[" + (c.ownership.empty() ? "" : c.ownership + " ") + c.name + (c.value != nullptr ? " = " + to_text(*c.value) : "") + "]");
        if (e.has_signature) {
            std::string list;
            for (const ClosureParam& p : e.params) list += (list.empty() ? "" : ", ") + p.name + (p.type != nullptr ? ": " + to_text(*p.type) : "");
            f.add("(" + list + ")");
        }
        if (e.result != nullptr) f.add("->").add(e.result);
        return f.add(body(e.body)).done();
    }
    std::string operator()(const BranchExpr& e) const { return to_text(*e.of); }
    std::string operator()(const ArrayLiteral& e) const {
        std::string out;
        for (const Expr* x : e.elements) out += (out.empty() ? "" : ", ") + to_text(*x);
        return "[" + out + "]";
    }
    std::string operator()(const DictionaryLiteral& e) const {
        std::string out;
        for (const auto& [k, v] : e.entries) out += (out.empty() ? "" : ", ") + to_text(*k) + ": " + to_text(*v);
        return "[" + (out.empty() ? ":" : out) + "]";
    }
    std::string operator()(const TupleExpr& e) const { return Form("tuple").add(args(e.elements)).done(); }
};

struct PatternText {
    std::string operator()(const AnyPattern&) const { return "_"; }
    std::string operator()(const BindPattern& p) const { return (p.variable ? "var " : "let ") + p.name; }
    std::string operator()(const TuplePattern& p) const { return values(p); }
    std::string operator()(const CasePattern& p) const { return (p.of != nullptr ? to_text(*p.of) : "") + "." + p.name + (p.values ? values(*p.values) : ""); }
    std::string operator()(const OptionalPattern& p) const { return to_text(*p.of) + "?"; }
    std::string operator()(const IsPattern& p) const { return "is " + to_text(*p.type); }
    std::string operator()(const AsPattern& p) const { return to_text(*p.of) + " as " + to_text(*p.type); }
    std::string operator()(const ValuePattern& p) const { return to_text(*p.value); }
};

struct StmtText {
    std::string operator()(const ExprStmt& s) const { return to_text(*s.value); }
    std::string operator()(const DeclStmt& s) const { return to_text(*s.decl); }
    std::string operator()(const IfStmt& s) const { return Form("if").add(conditions(s.conditions)).add(body(s.then)).add(s.otherwise ? body(*s.otherwise) : "").done(); }
    std::string operator()(const GuardStmt& s) const { return Form("guard").add(conditions(s.conditions)).add(body(s.otherwise)).done(); }
    std::string operator()(const WhileStmt& s) const { return Form("while").add(conditions(s.conditions)).add(body(s.body)).done(); }
    std::string operator()(const RepeatStmt& s) const { return Form("repeat").add(body(s.body)).add(s.condition).done(); }
    std::string operator()(const ForStmt& s) const {
        Form f("for");
        f.add(s.pattern).add(s.type).add(s.sequence);
        if (s.where != nullptr) f.add("where").add(s.where);
        return f.add(body(s.body)).done();
    }
    std::string operator()(const SwitchStmt& s) const {
        Form f("switch");
        f.add(s.subject);
        for (const SwitchCase& c : s.cases) f.add(c.is_default ? "(default " + body(c.body) + ")" : "(case " + items(c.items) + " " + body(c.body) + ")");
        return f.done();
    }
    std::string operator()(const DoStmt& s) const {
        Form f("do");
        f.add(body(s.body));
        for (const CatchClause& c : s.catches) f.add(Form("catch").add(items(c.items)).add(body(c.body)).done());
        return f.done();
    }
    std::string operator()(const DeferStmt& s) const { return Form("defer").add(body(s.body)).done(); }
    std::string operator()(const ReturnStmt& s) const { return Form("return").add(s.value).done(); }
    std::string operator()(const ThrowStmt& s) const { return Form("throw").add(s.value).done(); }
    std::string operator()(const BreakStmt& s) const { return Form("break").add(s.label.value_or("")).done(); }
    std::string operator()(const ContinueStmt& s) const { return Form("continue").add(s.label.value_or("")).done(); }
    std::string operator()(const FallthroughStmt&) const { return "(fallthrough)"; }
};

struct DeclText {
    std::string operator()(const OperatorDecl& d) const { return Form("operator").add(d.text).done(); }
    std::string operator()(const ImportDecl& d) const { return Form("import").add(d.module).done(); }
    std::string operator()(const VariableDecl& d) const {
        Form f(d.constant ? "let" : "var");
        for (const VariableBinding& b : d.bindings) {
            // (the word is said once: a name alone here)
            const auto* name = std::get_if<BindPattern>(&b.pattern->form);
            f.add((name != nullptr ? name->name : to_text(*b.pattern)) + (b.type != nullptr ? ": " + to_text(*b.type) : ""));
            if (b.initial != nullptr) f.add("=").add(b.initial);
            f.add(accessors(b.accessors));
        }
        return f.done();
    }
    std::string operator()(const FunctionDecl& d) const {
        static constexpr const char* kWords[] = {"func", "init", "init?", "deinit", "subscript"};
        Form f(kWords[static_cast<std::size_t>(d.kind)]);
        f.add(d.name + generics(d.generics)).add(params(d.params));
        if (d.async) f.add("async");
        if (d.throws) f.add("throws");
        if (d.result != nullptr) f.add("->").add(d.result);
        return f.add(d.body ? body(*d.body) : "").add(accessors(d.accessors)).done();
    }
    std::string operator()(const TypeDecl& d) const {
        static constexpr const char* kWords[] = {"class", "struct", "enum", "protocol", "extension", "actor"};
        Form f(kWords[static_cast<std::size_t>(d.kind)]);
        f.add(to_text(*d.name) + generics(d.generics));
        for (const Type* t : d.inherits) f.add(":" + to_text(*t));
        for (const Decl* m : d.members) f.add(m);
        return f.done();
    }
    std::string operator()(const EnumCaseDecl& d) const {
        Form f("case");
        for (const EnumElement& e : d.elements) f.add(e.name + (e.values.empty() ? "" : params(e.values)) + (e.raw != nullptr ? "=" + to_text(*e.raw) : ""));
        return f.done();
    }
    std::string operator()(const AliasDecl& d) const {
        Form f(d.associated ? "associatedtype" : "typealias");
        f.add(d.name + generics(d.generics) + (d.bound != nullptr ? ": " + to_text(*d.bound) : ""));
        if (d.type != nullptr) f.add("=").add(d.type);
        return f.done();
    }
};

}  // namespace

std::string to_text(const Type& type) { return std::visit(TypeText{}, type.form); }
std::string to_text(const Expr& expr) { return std::visit(ExprText{}, expr.form); }
std::string to_text(const Pattern& pattern) { return std::visit(PatternText{}, pattern.form); }
std::string to_text(const Stmt& stmt) { return (stmt.label ? *stmt.label + ": " : "") + std::visit(StmtText{}, stmt.form); }
std::string to_text(const Decl& decl) {
    std::string out;
    for (const std::string& m : decl.modifiers) out += m + " ";
    return out + std::visit(DeclText{}, decl.form);
}

}  // namespace cb::translate::frontends::swift
